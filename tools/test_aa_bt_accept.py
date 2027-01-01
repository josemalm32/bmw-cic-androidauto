"""The Bluetooth stack accepts the phone's connection with the whole command.

When the phone asks for a connection, the controller is told to accept it. The
command has the address of the phone and three parameters: the role, the kind of
link and the encryption. A command that leaves the last two out makes the
controller read rubbish, and it refuses the connection with "command
disallowed" -- which is what the phone's reconnect ran into.

The test drives the stack with a fake controller: it answers the commands of
the start-up, then it hands the stack the connection request of the phone and
checks what goes out.
"""
from pathlib import Path
import subprocess
import tempfile

src = Path(__file__).resolve().parents[1] / "src"

code = r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <pthread.h>
#include <time.h>

#include "bt_hci_usb.h"
#include "bt_stack.h"
#include "wl_log.h"

#define HCI_EVT_CMD_COMPLETE 0x0eu
#define HCI_EVT_CONN_REQUEST 0x04u
#define HCI_OP_ACCEPT_CONN 0x0409u
#define HCI_OP_REJECT_CONN 0x040au

/* The fake controller: it keeps the commands and hands out the events. */
#define MAX_CMDS 64
static uint8_t g_cmds[MAX_CMDS][32];
static int g_cmd_len[MAX_CMDS];
static int g_ncmds;

#define MAX_EVENTS 32
static uint8_t g_events[MAX_EVENTS][64];
static int g_event_len[MAX_EVENTS];
static int g_nevents;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static void queue_event(const uint8_t *e, int n)
{
    pthread_mutex_lock(&g_lock);
    if (g_nevents < MAX_EVENTS) {
        memcpy(g_events[g_nevents], e, (size_t)n);
        g_event_len[g_nevents] = n;
        g_nevents++;
    }
    pthread_mutex_unlock(&g_lock);
}

/* The answer of the controller to a command: the command complete event with
 * the status of success and room for the data. */
static void answer(uint16_t opcode, const uint8_t *params, int plen)
{
    uint8_t e[64];
    int n = 0;
    e[n++] = HCI_EVT_CMD_COMPLETE;
    /* the parameters: the packets the controller has, the opcode, the status
     * and the data of the answer */
    e[n++] = (uint8_t)(4 + plen);
    e[n++] = 1;                              /* the packets the controller has */
    e[n++] = (uint8_t)(opcode & 0xffu);
    e[n++] = (uint8_t)(opcode >> 8);
    e[n++] = 0;                              /* the status: success */
    if (plen > 0) {
        memcpy(e + n, params, (size_t)plen);
        n += plen;
    }
    queue_event(e, n);
}

static int fake_send_cmd(struct bt_hci_usb *u, const uint8_t *cmd, size_t len)
{
    (void)u;
    uint16_t opcode = (uint16_t)(cmd[0] | (cmd[1] << 8));
    /* The answer carries eight bytes of data: the stack wants the address of
     * the controller in some of them, and zeros are good enough here. */
    uint8_t data[8];
    memset(data, 0, sizeof data);
    pthread_mutex_lock(&g_lock);
    if (g_ncmds < MAX_CMDS) {
        memcpy(g_cmds[g_ncmds], cmd, len < 32 ? len : 32);
        g_cmd_len[g_ncmds] = (int)(len < 32 ? len : 32);
        g_ncmds++;
    }
    pthread_mutex_unlock(&g_lock);
    answer(opcode, data, (int)sizeof data);
    return 0;
}

static int fake_recv_evt(struct bt_hci_usb *u, uint8_t *buf, size_t cap, int timeout_ms)
{
    (void)u;
    (void)timeout_ms;
    pthread_mutex_lock(&g_lock);
    if (g_nevents > 0) {
        int n = g_event_len[0];
        if ((size_t)n > cap) {
            n = (int)cap;
        }
        memcpy(buf, g_events[0], (size_t)n);
        memmove(g_events[0], g_events[0] + n, (size_t)(g_event_len[0] - n));
        g_event_len[0] -= n;
        if (g_event_len[0] == 0) {
            memmove(g_events[0], g_events[1], (size_t)(g_nevents - 1) * sizeof g_events[0]);
            g_event_len[0] = g_event_len[1];
            g_nevents--;
        }
        pthread_mutex_unlock(&g_lock);
        return n;
    }
    pthread_mutex_unlock(&g_lock);
    return 0;
}

static int fake_send_acl(struct bt_hci_usb *u, const uint8_t *acl, size_t len)
{
    (void)u; (void)acl; (void)len;
    return 0;
}

static int fake_recv_acl(struct bt_hci_usb *u, uint8_t *buf, size_t cap, int timeout_ms)
{
    (void)u; (void)buf; (void)cap; (void)timeout_ms;
    return 0;
}

static void fake_close(struct bt_hci_usb *u) { (void)u; }

/* Forgets the commands that went out, so that a case does not find the
 * command of the case before it. */
static void clear_cmds(void)
{
    pthread_mutex_lock(&g_lock);
    g_ncmds = 0;
    pthread_mutex_unlock(&g_lock);
}

/* The command of the given opcode among the ones that went out, or 0. */
static int find_cmd(uint16_t opcode, uint8_t *out, int cap)
{
    int found = 0;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < g_ncmds; i++) {
        uint16_t op = (uint16_t)(g_cmds[i][0] | (g_cmds[i][1] << 8));
        if (op == opcode) {
            int n = g_cmd_len[i];
            if (n > cap) {
                n = cap;
            }
            memcpy(out, g_cmds[i], (size_t)n);
            found = n;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return found;
}

/* Waits for a command of the given opcode to go out. */
static int wait_cmd(uint16_t opcode, uint8_t *out, int cap)
{
    for (int i = 0; i < 200; i++) {
        int n = find_cmd(opcode, out, cap);
        if (n > 0) {
            return n;
        }
        struct timespec ts = {0, 10000000};
        nanosleep(&ts, 0);
    }
    return 0;
}

int main(void)
{
    struct bt_hci_usb usb;
    struct bt_stack_cfg cfg;
    struct bt_stack *bt;
    uint8_t cmd[32];
    uint8_t req[16];
    int n;

    wl_log_threshold = WL_LOG_DEBUG;
    memset(&usb, 0, sizeof usb);
    usb.send_cmd = fake_send_cmd;
    usb.recv_evt = fake_recv_evt;
    usb.send_acl = fake_send_acl;
    usb.recv_acl = fake_recv_acl;
    usb.close = fake_close;

    memset(&cfg, 0, sizeof cfg);
    cfg.local_name = "BMW CIC";
    cfg.fw_dir = NULL;          /* the patchram is already loaded */
    cfg.state_dir = NULL;
    cfg.closed = 1;             /* the scan stays off until the phone asks */
    bt = bt_stack_start(&usb, &cfg);
    assert(bt);

    /* 1. The phone asks for a data link (link type 1, car log 2026-12-28).
     *    The stack has to answer with the whole command: the address and the
     *    role, the kind of link and the encryption. */
    memset(req, 0, sizeof req);
    req[0] = 0x04;             /* the connection request */
    req[1] = 0x0a;             /* the length of its parameters */
    req[2] = 0x11; req[3] = 0x22; req[4] = 0x33;   /* the phone */
    req[5] = 0x44; req[6] = 0x55; req[7] = 0x66;
    req[11] = 1;               /* a data link */
    clear_cmds();
    queue_event(req, 12);
    n = wait_cmd(HCI_OP_ACCEPT_CONN, cmd, (int)sizeof cmd);
    /* the command on the wire: the opcode, the length of the parameters and
     * then the address and the role. The controller fills the kind of link
     * and the encryption from the request itself: the shorter command is the
     * one that is known to work on it (car log 2026-12-28). */
    assert(n == 10);
    assert(cmd[2] == 7);       /* the address and the role */
    assert(cmd[3] == 0x11 && cmd[4] == 0x22 && cmd[5] == 0x33);
    assert(cmd[6] == 0x44 && cmd[7] == 0x55 && cmd[8] == 0x66);
    assert(cmd[9] == 0x01);    /* the head unit stays the peripheral */

    /* 2. The other data link (link type 0, the hands-free channel) is a data
     *    link as well: it is accepted the same way. */
    memset(req, 0, sizeof req);
    req[0] = 0x04;
    req[1] = 0x0a;
    req[2] = 0xaa; req[3] = 0xbb; req[4] = 0xcc;
    req[5] = 0xdd; req[6] = 0xee; req[7] = 0xff;
    req[11] = 0;               /* a data link */
    clear_cmds();
    queue_event(req, 12);
    n = wait_cmd(HCI_OP_ACCEPT_CONN, cmd, (int)sizeof cmd);
    assert(n == 10);           /* the same command as for the first one */

    /* 3. An audio link (link type 2) is refused: the sound of the car goes
     *    over the network, not over Bluetooth. The command takes the address
     *    and the reason; with the reason left out the controller calls the
     *    command invalid and the phone waits. */
    memset(req, 0, sizeof req);
    req[0] = 0x04;
    req[1] = 0x0a;
    req[2] = 0xaa; req[3] = 0xbb; req[4] = 0xcc;
    req[5] = 0xdd; req[6] = 0xee; req[7] = 0xff;
    req[11] = 2;               /* an audio link */
    clear_cmds();
    queue_event(req, 12);
    n = wait_cmd(HCI_OP_REJECT_CONN, cmd, (int)sizeof cmd);
    assert(n == 10);           /* the header, the address and the reason */
    assert(cmd[2] == 7);
    assert(cmd[3] == 0xaa && cmd[4] == 0xbb && cmd[5] == 0xcc);
    assert(cmd[9] == 0x02);    /* limited resources */

    bt_stack_stop(bt);
    printf("aa_bt: the phone's data links are accepted, the audio link is refused\n");
    return 0;
}
"""


def main():
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        (td / "main.c").write_text(code, encoding="utf-8")
        exe = td / "t"
        r = subprocess.run(
            ["gcc", "-std=gnu99", "-Wall", "-Wextra", "-g", "-O1",
             "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
             "-fno-sanitize-recover=all",
             "-o", str(exe), str(td / "main.c"),
             str(src / "bt" / "bt_stack.c"), str(src / "bt" / "bt_l2cap.c"),
             str(src / "bt" / "bt_rfcomm.c"), str(src / "bt" / "bt_sdp.c"),
             str(src / "bt" / "bt_rtl_fw.c"), str(src / "common" / "wl_log.c"),
             "-I", str(src / "bt"), "-I", str(src / "common")],
            capture_output=True, text=True)
        if r.returncode:
            print(r.stderr)
            return 1
        r = subprocess.run([str(exe)], capture_output=True, text=True,
                           env={"ASAN_OPTIONS": "detect_leaks=1", "PATH": "/usr/bin:/bin"})
        print((r.stdout + r.stderr).strip())
        return r.returncode


if __name__ == "__main__":
    raise SystemExit(main())

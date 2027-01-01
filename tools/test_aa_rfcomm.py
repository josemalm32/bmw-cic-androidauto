"""The RFCOMM channel the phone opens is the one the projection uses.

The phone opens the channel of the Android Auto service, and the helper has to
know which one that is: the radio can carry more than one profile (the hands-free
one is there for the phone to connect), and the projection must not start on the
wrong channel.

The multiplexer carries the channels of the phone: it opens the hands-free one
and the projection one over the same link, in whichever order it likes it. Each
of them is a channel of its own, and the one that comes second must not take
the place of the first.

The RFCOMM frame carries the channel in the DLCI: the address of the frame holds
the DLCI in its bits 2 to 7, and the channel number is in the bits 1 to 5 of the
DLCI. The test drives the stack as the responder and checks what the phone's
frames say.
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

#include "bt_rfcomm.h"
#include "wl_log.h"

/* The frames of the RFCOMM (the phone's side). */
#define RF_SABM 0x2fu
#define RF_UIH  0xefu
#define RF_PF   0x10u
#define MCC_PN  0x80u
#define MCC_MSC 0xe0u

extern uint8_t bt_rfcomm_fcs(const uint8_t *data, size_t len);

/* The channels the phone asked for, as the helper sees them. */
#define MAX_CHANS 4
static unsigned g_channel[MAX_CHANS];
static struct wl_stream *g_stream[MAX_CHANS];
static int g_ready_count;

static void on_ready(void *user, struct wl_stream *stream, unsigned channel)
{
    (void)user;
    if (g_ready_count < MAX_CHANS) {
        g_channel[g_ready_count] = channel;
        g_stream[g_ready_count] = stream;
    }
    g_ready_count++;
}

static void on_closed(void *user) { (void)user; }

static int tx(void *user, const uint8_t *frame, size_t len)
{
    (void)user; (void)frame; (void)len;
    return 0;
}

/* One frame of the phone: the address, the control, the payload, the FCS.
 * A frame on a data channel of a link with the credit-based flow control
 * carries a credit byte. */
static size_t put_frame(uint8_t *f, uint8_t addr, uint8_t ctrl, const uint8_t *payload,
                        size_t plen, int with_credit, uint8_t credit)
{
    size_t o = 0;
    f[o++] = addr;
    f[o++] = ctrl | RF_PF;
    if (plen <= 127u) {
        f[o++] = (uint8_t)((plen << 1) | 0x01u);
    } else {
        f[o++] = (uint8_t)((plen & 0x7fu) << 1);
        f[o++] = (uint8_t)(plen >> 7);
    }
    if (with_credit)
        f[o++] = credit;
    if (plen)
        memcpy(f + o, payload, plen);
    o += plen;
    size_t cover = ((ctrl & ~RF_PF) == RF_UIH) ? 2u : 3u;
    f[o++] = bt_rfcomm_fcs(f, cover);
    return o;
}

/* The address of a channel: the DLCI in the bits 2 to 7. */
static uint8_t address_of(unsigned channel, int direction)
{
    uint8_t dlci = (uint8_t)((channel << 1) | (direction ? 0x01u : 0x00u));
    return (uint8_t)((dlci << 2) | 0x03u);
}

/* The phone asks for the parameters of the channel it is about to open. */
static void negotiate_channel(struct bt_rfcomm *rf, unsigned channel, int direction,
                              int with_pn)
{
    uint8_t frame[32];
    uint8_t addr = address_of(channel, direction);
    size_t n;

    if (with_pn) {
        uint8_t pn[10];
        pn[0] = MCC_PN | 0x02u | 0x01u;  /* the multiplexer control, a command */
        pn[1] = 0x11u;                    /* the length of the value, in bits: 8 bytes */
        pn[2] = (uint8_t)((channel << 1) | (direction ? 0x01u : 0x00u));
        pn[3] = 0xf0u;                    /* the credit flow control is asked for */
        pn[4] = 0;                        /* priority */
        pn[5] = 0;                        /* T1 */
        pn[6] = 0x00u;                    /* the frame size of the phone, low */
        pn[7] = 0x01u;                    /* the frame size of the phone, high: 256 */
        pn[8] = 0;                        /* N2 */
        pn[9] = 7;                        /* the credits the phone grants us */
        n = put_frame(frame, 0x03u, RF_UIH, pn, sizeof pn, 0, 0);
        bt_rfcomm_input(rf, frame, n);
    }

    n = put_frame(frame, addr, RF_SABM, NULL, 0, 0, 0);
    bt_rfcomm_input(rf, frame, n);

    /* And the phone answers our channel parameters with its own. The
     * multiplexer control travels on the channel zero. */
    {
        uint8_t msc[6];
        msc[0] = MCC_MSC | 0x02u | 0x01u;   /* the multiplexer control, a command */
        msc[1] = 0x09u;                       /* the length of the value, in bits */
        msc[2] = addr;                        /* the address of the data channel */
        msc[3] = 0x8du;                       /* EA=1, DV=1, RTR=1, RTC=1 */
        msc[4] = 0;
        msc[5] = 0;
        n = put_frame(frame, 0x03u, RF_UIH, msc, sizeof msc, 0, 0);
        bt_rfcomm_input(rf, frame, n);
    }
}

static void open_channel_with(struct bt_rfcomm *rf, unsigned channel, int direction)
{
    negotiate_channel(rf, channel, direction, 0);
}

static void open_channel(struct bt_rfcomm *rf, unsigned channel)
{
    open_channel_with(rf, channel, 1);
}

int main(void)
{
    struct bt_rfcomm_ops ops;
    struct bt_rfcomm *rf;
    uint8_t frame[32];
    uint8_t buf[16];

    wl_log_threshold = WL_LOG_DEBUG;
    memset(&ops, 0, sizeof ops);
    ops.tx = tx;
    ops.on_ready = on_ready;
    ops.on_closed = on_closed;

    /* The projection channel of the Android Auto service. */
    rf = bt_rfcomm_create(0, &ops);
    assert(rf);
    g_ready_count = 0;
    open_channel(rf, 20);
    assert(g_ready_count == 1);
    assert(g_channel[0] == 20);
    bt_rfcomm_destroy(rf);

    /* Another profile of the phone: the channel is reported as it is, so that
     * the helper can tell the projection from the hands-free one. */
    rf = bt_rfcomm_create(0, &ops);
    assert(rf);
    g_ready_count = 0;
    open_channel(rf, 21);
    assert(g_ready_count == 1);
    assert(g_channel[0] == 21);
    bt_rfcomm_destroy(rf);

    /* The direction bit of the DLCI does not change the channel: the number is
     * in the bits 1 to 5 of the DLCI, whichever way the frame goes. */
    rf = bt_rfcomm_create(0, &ops);
    assert(rf);
    g_ready_count = 0;
    open_channel_with(rf, 20, 0);
    assert(g_ready_count == 1);
    assert(g_channel[0] == 20);
    bt_rfcomm_destroy(rf);

    /* The phone opens two channels over the same multiplexer: the hands-free
     * one first, then the projection one. Both must be announced, and the
     * second one must not take the place of the first. */
    rf = bt_rfcomm_create(0, &ops);
    assert(rf);
    g_ready_count = 0;
    open_channel(rf, 21);
    assert(g_ready_count == 1);
    assert(g_channel[0] == 21);
    open_channel(rf, 20);
    assert(g_ready_count == 2);
    assert(g_channel[1] == 20);
    bt_rfcomm_destroy(rf);

    /* And the other way round: the projection first, the hands-free one after.
     * The projection must be announced, and it must be announced only once. */
    rf = bt_rfcomm_create(0, &ops);
    assert(rf);
    g_ready_count = 0;
    open_channel(rf, 20);
    assert(g_ready_count == 1);
    assert(g_channel[0] == 20);
    open_channel(rf, 21);
    assert(g_ready_count == 2);
    assert(g_channel[1] == 21);
    bt_rfcomm_destroy(rf);

    /* The data of a channel stays in that channel. */
    rf = bt_rfcomm_create(0, &ops);
    assert(rf);
    g_ready_count = 0;
    negotiate_channel(rf, 21, 1, 1);
    negotiate_channel(rf, 20, 1, 1);
    assert(g_ready_count == 2);
    {
        size_t n = put_frame(frame, address_of(20, 1), RF_UIH, (const uint8_t *)"hi", 2, 1, 3);
        bt_rfcomm_input(rf, frame, n);
    }
    assert(g_stream[1]->read(g_stream[1], buf, sizeof buf, 100) == 2);
    assert(memcmp(buf, "hi", 2) == 0);
    assert(g_stream[0]->read(g_stream[0], buf, sizeof buf, 50) == 0);
    bt_rfcomm_destroy(rf);

    printf("aa_rfcomm: the channel of the phone is the one the projection uses\n");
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
             str(src / "bt" / "bt_rfcomm.c"), str(src / "common" / "wl_log.c"),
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

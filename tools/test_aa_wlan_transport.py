"""The session's transport over the shared link.

The session reads and writes the bytes of the AA session through the link. The
test drives the transport the way the protocol core does: a frame goes out, an
answer comes in. It also checks the case that matters in the car: the phone
reads slower than the session writes, so the ring fills up and the send has to
wait for room instead of failing.
"""
from pathlib import Path
import subprocess
import tempfile

src = Path(__file__).resolve().parents[1] / "src"

code = r"""
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <pthread.h>
#include <time.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include "aa_core.h"
#include "aa_wlan.h"
#include "aa_wlan_link.h"

/* The helper's side of the link: it reads what the session wrote and it writes
 * what the session shall read. */
static aa_wlan_hdr *g_h;

static int64_t now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* Drains the ring the session writes to, as the helper does when it sends the
 * bytes to the phone. */
static void *drain(void *arg)
{
    int64_t until = *(int64_t *)arg;
    uint8_t buf[4096];
    (void)until;
    while (now_ms() < until) {
        uint32_t pending = aa_wlan_pending(&g_h->tx);
        if (pending) {
            aa_wlan_ring_read(&g_h->tx, aa_wlan_tx_data(g_h), buf, pending > sizeof buf ? sizeof buf : pending);
            continue;
        }
        { struct timespec t = { 0, 1000000 }; nanosleep(&t, 0); }
    }
    return 0;
}

/* The helper writes the link a moment after the plugin puts the flag file
 * there: the session must wait for it. */
static void *make_link(void *arg)
{
    (void)arg;
    { struct timespec s = { 0, 300000000 }; nanosleep(&s, 0); }   /* 300 ms */
    {
        int fd = shm_open(AA_WLAN_LINK_NAME, O_RDWR | O_CREAT, AA_WLAN_LINK_MODE);
        assert(fd >= 0);
        assert(ftruncate(fd, AA_WLAN_BYTES) == 0);
        void *p = mmap(0, AA_WLAN_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        assert(p != MAP_FAILED);
        aa_wlan_hdr *h = (aa_wlan_hdr *)p;
        memset(h, 0, sizeof *h);
        h->magic = AA_WLAN_LINK_MAGIC;
        h->size = AA_WLAN_BYTES;
        h->state = AA_WLAN_PHONE_IN;
        close(fd);
    }
    return 0;
}

int main(void)
{
    aa_transport_t t;
    uint8_t out[4096], in[4096];
    int64_t until;

    /* The link, as the helper would leave it: the phone is on the line. */
    {
        int fd = shm_open(AA_WLAN_LINK_NAME, O_RDWR | O_CREAT, 0666);
        assert(fd >= 0);
        assert(ftruncate(fd, AA_WLAN_BYTES) == 0);
        void *p = mmap(0, AA_WLAN_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        assert(p != MAP_FAILED);
        g_h = (aa_wlan_hdr *)p;
        memset(g_h, 0, sizeof *g_h);
        g_h->magic = AA_WLAN_LINK_MAGIC;
        g_h->size = AA_WLAN_BYTES;
        g_h->state = AA_WLAN_PHONE_IN;
    }

    assert(aa_wlan_open(0, 5, &t) == 0);

    /* 1. The session writes: the bytes are in the ring for the helper. */
    {
        uint32_t i;
        for (i = 0; i < 1000; i++)
            out[i] = (uint8_t)(i & 0xff);
        assert(t.send(t.ctx, out, 1000) == 1000);
        assert(aa_wlan_pending(&g_h->tx) == 1000);
        {
            uint32_t got = aa_wlan_ring_read(&g_h->tx, aa_wlan_tx_data(g_h), in, sizeof in);
            assert(got == 1000);
            for (i = 0; i < 1000; i++)
                assert(in[i] == (uint8_t)(i & 0xff));
        }
    }

    /* 2. The session reads: the bytes the helper wrote are there. */
    {
        int n;
        uint32_t i;
        for (i = 0; i < 500; i++)
            in[i] = (uint8_t)(0xff - (i & 0xff));
        aa_wlan_ring_write(&g_h->rx, aa_wlan_rx_data(g_h), in, 500);
        n = t.recv(t.ctx, out, sizeof out, 100);
        assert(n == 500);
        for (i = 0; i < 500; i++)
            assert(out[i] == (uint8_t)(0xff - (i & 0xff)));
    }

    /* 3. Nothing to read: the read gives up after its time and says so. */
    {
        int64_t start = now_ms();
        int n = t.recv(t.ctx, out, sizeof out, 200);
        assert(n == 0);                       /* a timeout, not an error */
        assert(now_ms() - start >= 180);
    }

    /* 4. The ring is full: the send waits for room instead of failing. The
     *    helper drains it after a moment, as a phone that reads slowly does. */
    {
        pthread_t th;
        uint8_t big[8192];
        memset(big, 0x5a, sizeof big);
        /* fill the ring */
        while (aa_wlan_room(&g_h->tx) > 0) {
            uint32_t room = aa_wlan_room(&g_h->tx);
            aa_wlan_ring_write(&g_h->tx, aa_wlan_tx_data(g_h), big, room > 4096 ? 4096 : room);
        }
        assert(aa_wlan_room(&g_h->tx) == 0);
        until = now_ms() + 3000;
        assert(pthread_create(&th, NULL, drain, &until) == 0);
        /* the send must now go through: the room comes back */
        assert(t.send(t.ctx, big, 4096) == 4096);
        pthread_join(th, 0);
    }

    /* 5. The phone is gone: the transport says so instead of waiting. */
    {
        g_h->state = AA_WLAN_PHONE_OUT;
        assert(t.recv(t.ctx, out, sizeof out, 100) < 0);
        assert(t.send(t.ctx, out, 16) < 0);
    }

    /* 6. The session closes: it says that it is done, but the state is the
     *    helper's: only the helper knows whether the phone is still there. */
    {
        g_h->state = AA_WLAN_PHONE_IN;
        aa_wlan_close(&t);
        assert(g_h->state == AA_WLAN_PHONE_IN);
    }
    /* 7. The helper has not written the link yet: the session waits for it
     *    instead of saying that the phone is not there. */
    {
        pthread_t th;
        aa_transport_t t2;
        assert(shm_unlink(AA_WLAN_LINK_NAME) == 0);
        assert(pthread_create(&th, NULL, make_link, NULL) == 0);
        assert(aa_wlan_open(0, 5, &t2) == 0);
        aa_wlan_close(&t2);
        pthread_join(th, 0);
    }

    shm_unlink(AA_WLAN_LINK_NAME);

    printf("aa_wlan: the transport carries the bytes and waits for room\n");
    return 0;
}
"""


def main():
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        (td / "main.c").write_text(code, encoding="utf-8")
        exe = td / "t"
        flags = ["-std=gnu99", "-Wall", "-Wextra", "-g", "-O1",
                 "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
                 "-fno-sanitize-recover=all"]
        r = subprocess.run(
            ["gcc"] + flags + ["-o", str(exe), str(td / "main.c"),
                               str(src / "libcicaa" / "aa_wlan.c"),
                               "-I", str(src / "libcicaa"), "-I", str(src / "common")],
            capture_output=True, text=True)
        if r.returncode:
            print(r.stderr[-3000:])
            return 1
        if r.stderr.strip():
            print(r.stderr.strip()[:2000])
        r = subprocess.run([str(exe)], capture_output=True, text=True,
                           env={"ASAN_OPTIONS": "detect_leaks=1", "PATH": "/usr/bin:/bin"})
        print((r.stdout + r.stderr).strip()[-3000:])
        return r.returncode


if __name__ == "__main__":
    raise SystemExit(main())

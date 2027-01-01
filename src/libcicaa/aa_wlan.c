/* The POSIX interfaces of the shared memory, the clock and the threads. On the
 * car the build defines _QNX_SOURCE, which exposes them; on a host the strict
 * -std=c99 does not, and the functions would be used without a declaration. */
#if !defined(__QNX__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

/* The wireless transport for the Android Auto session.
 *
 * The radio and the session live in two processes: the helper (aawireless) owns
 * the dongle, the access point and the Bluetooth link, and it holds the TCP
 * connection to the phone. The bytes of the session travel through the shared
 * link (src/common/aa_wlan_link.h).
 *
 * This file is the session's end of that link. It gives the session the same
 * transport interface as the USB one, so that the protocol core does not know
 * which one it is on.
 */
#include "aa_core.h"
#include "aa_wlan.h"
#include "aa_wlan_link.h"
#include "aap_paths.h"

#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    aa_wlan_hdr *h;
    int fd;
} wl_ctx;

static int64_t now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return ((int64_t)t.tv_sec * 1000) + (t.tv_nsec / 1000000);
}

static void nap_ms(int ms)
{
    struct timespec t;
    t.tv_sec = ms / 1000;
    {
        long rest = (long)ms % 1000;
        t.tv_nsec = rest * 1000000L;
    }
    nanosleep(&t, 0);
}

/* The bytes go to the phone.
 *
 * The ring is full when the phone reads slower than the session writes. That
 * is normal back pressure, not an error: wait for room, the way the USB
 * transport waits for the phone to read. The wait is bounded, so a phone that
 * has gone away does not hold the session for ever. */
#define AA_WLAN_SEND_TIMEOUT_MS 5000

/* How long the session waits for the link of the helper. The helper writes it
 * when it starts, which is a moment after the plugin puts the flag file there.
 * A helper that is not running must be reported, not waited for. */
#define AA_WLAN_LINK_WAIT_MS 2000

static int t_send(void *ctx, const unsigned char *b, int n)
{
    wl_ctx *c = ctx;
    int off = 0;
    int64_t deadline;
    if ((c == NULL) || (c->h == NULL) || (n < 0)) {
        return -1;
    }
    /* The phone is gone: do not put bytes in the ring that nobody will read. */
    if ((c->h->state == AA_WLAN_PHONE_OUT) || (c->h->state == AA_WLAN_FAILED)) {
        return -1;
    }
    deadline = now_ms() + AA_WLAN_SEND_TIMEOUT_MS;
    while (off < n) {
        uint32_t room, chunk;
        room = aa_wlan_room(&c->h->tx);
        while (room == 0) {
            if ((c->h->state == AA_WLAN_PHONE_OUT) || (c->h->state == AA_WLAN_FAILED)) {
                return -1;
            }
            if (now_ms() >= deadline) {
                return -1;
            }
            nap_ms(2);
            room = aa_wlan_room(&c->h->tx);
        }
        {
            uint32_t want = (uint32_t)n - (uint32_t)off;
            chunk = (room < want) ? room : want;
        }
        aa_wlan_ring_write(&c->h->tx, aa_wlan_tx_data(c->h), b + off, chunk);
        off += (int)chunk;
    }
    return n;
}

/* The bytes come from the phone. */
static int t_recv(void *ctx, unsigned char *b, int n, int timeout_ms)
{
    wl_ctx *c = ctx;
    int64_t end;
    if ((c == NULL) || (c->h == NULL) || (n <= 0)) {
        return -1;
    }
    end = now_ms() + ((timeout_ms > 0) ? timeout_ms : 0);
    for (;;) {
        uint32_t pending = aa_wlan_pending(&c->h->rx);
        if (pending != 0) {
            uint32_t got = aa_wlan_ring_read(&c->h->rx, aa_wlan_rx_data(c->h), b, (uint32_t)n);
            return (int)got;
        }
        if ((c->h->state == AA_WLAN_PHONE_OUT) || (c->h->state == AA_WLAN_FAILED)) {
            return -1;
        }
        if (now_ms() >= end) {
            return 0; /* nothing came in time */
        }
        nap_ms(2);
    }
}

/* Opens the link and waits for the phone to be on the line.
 *
 * The helper writes the state into the link: it is AA_WLAN_PHONE_IN when the
 * phone has joined the access point and opened the TCP connection. Until then
 * there is nothing to talk to.
 */
int aa_wlan_open(aa_log_fn lg, int wait_s, aa_transport_t *t)
{
    wl_ctx *c;
    int fd;
    void *p;
    aa_wlan_hdr *h;
    int64_t end;

    /* The helper creates the link when it starts, which can be a moment after
     * the plugin puts the flag file there. Wait for it, but not for ever: a
     * helper that is not running must be reported, not waited for. The link is
     * also written after it is created, so the magic is waited for as well. */
    end = now_ms() + AA_WLAN_LINK_WAIT_MS;
    for (;;) {
        fd = shm_open(AA_WLAN_LINK_NAME, O_RDWR, AA_WLAN_LINK_MODE);
        if (fd >= 0) {
            p = mmap(0, AA_WLAN_BYTES, (PROT_READ | PROT_WRITE), MAP_SHARED, fd, 0);
            if (p == MAP_FAILED) {
                close(fd);
                return -1;
            }
            h = (aa_wlan_hdr *)p;
            if (aa_wlan_link_is(p)) {
                break;
            }
            /* The helper has the file but has not written it yet. */
            munmap(p, AA_WLAN_BYTES);
            close(fd);
        }
        if (now_ms() >= end) {
            if (lg != NULL) {
                lg("wlan: no link (%s): the wireless helper is not running", AA_WLAN_LINK_NAME);
            }
            return -1;
        }
        nap_ms(50);
    }
    if (h->state == AA_WLAN_FAILED) {
        if (lg != NULL) {
            lg("wlan: the helper gave up (reason %u)", (unsigned)h->reason);
        }
        munmap(p, AA_WLAN_BYTES);
        close(fd);
        return -1;
    }

    c = calloc(1, sizeof(*c));
    if (!c) {
        munmap(p, AA_WLAN_BYTES);
        close(fd);
        return -1;
    }
    c->h = h;
    c->fd = fd;

    end = now_ms() + ((int64_t)wait_s * 1000);
    for (;;) {
        if (h->state == AA_WLAN_PHONE_IN) {
            break;
        }
        if (h->state == AA_WLAN_FAILED) {
            if (lg != NULL) {
                lg("wlan: the helper gave up (reason %u)", (unsigned)h->reason);
            }
            free(c);
            munmap(p, AA_WLAN_BYTES);
            close(fd);
            return -1;
        }
        if (h->state == AA_WLAN_PHONE_OUT) {
            /* The phone was on the line and left: it does not come back on its
             * own, and waiting for it would only hide what happened. */
            if (lg != NULL) {
                lg("wlan: the phone has gone");
            }
            free(c);
            munmap(p, AA_WLAN_BYTES);
            close(fd);
            return -1;
        }
        if (now_ms() >= end) {
            if (lg != NULL) {
                lg("wlan: no phone on the wireless link");
            }
            free(c);
            munmap(p, AA_WLAN_BYTES);
            close(fd);
            return -1;
        }
        nap_ms(50);
    }

    if (lg != NULL) {
        lg("wlan: the phone is on the line");
    }
    t->ctx = c;
    t->send = t_send;
    t->recv = t_recv;
    return 0;
}

void aa_wlan_close(aa_transport_t *t)
{
    wl_ctx *c;
    if ((t == NULL) || (t->ctx == NULL)) {
        return;
    }
    c = t->ctx;
    t->ctx = NULL;
    if (c->h != NULL) {
        /* The state belongs to the helper: only it knows whether the phone is
         * still on the line. The session says that it is done, nothing more. */
        munmap(c->h, AA_WLAN_BYTES);
    }
    if (c->fd >= 0) {
        close(c->fd);
    }
    free(c);
}

/* The link between the wireless helper and the Android Auto session.
 *
 * The helper (aawireless) owns the dongle, the access point and the Bluetooth
 * link, and it holds the TCP connection to the phone. The session runs in the
 * plugin's process, so the bytes of the session travel through shared memory:
 * two rings, one each way.
 *
 * The rings hold bytes of the AA session, encrypted or not: the helper does
 * not look inside them. The session reads and writes them as a stream.
 *
 * This header is the interface between the two processes. It has no code of
 * its own beyond the small helpers for the rings.
 */
#ifndef AA_WLAN_LINK_H
#define AA_WLAN_LINK_H

#include <stdint.h>
#include <string.h>

/* The shared file. It sits in the shm filesystem of the CIC, next to the video
 * and the audio rings. */
#define AA_WLAN_LINK_NAME "/cicaa_wlan"
#define AA_WLAN_LINK_MAGIC 0x57524c31u /* 'WRL1' */

/* The size of each ring. The session moves a few hundred kilobytes a second. */
#define AA_WLAN_RING_SIZE (256u * 1024u)

/* The mode of the shared file. Both processes must reach it, so every user may
 * read and write it: 0666 (S_IRUSR|S_IWUSR|S_IRGRP|S_IWGRP|S_IROTH|S_IWOTH, written
 * out so that the plugin, which does not use <sys/stat.h>, can read this header). */
#define AA_WLAN_LINK_MODE 0666

/* What the helper is doing. The plugin reads it to show the state and to know
 * when the phone is on the line. */
enum {
    AA_WLAN_NONE = 0,       /* no helper: the plugin has not seen one yet */
    AA_WLAN_STARTING = 1,   /* the dongle is coming up */
    AA_WLAN_RADIO_UP = 2,   /* the access point is up: the phone may join it */
    AA_WLAN_PHONE_IN = 3,   /* the phone is on the TCP line: the session may start */
    AA_WLAN_PHONE_OUT = 4,  /* the phone is gone */
    AA_WLAN_FAILED = 5,     /* the helper gave up: the reason is in reason */
};

/* Why the helper gave up. The plugin shows it on the screen, so it is a
 * number: an English string written by the helper would cross the process
 * boundary into a user interface that is translated. The detail stays in the
 * log of the helper. */
enum {
    AA_WLAN_FAIL_NONE = 0,
    AA_WLAN_FAIL_NO_DONGLE = 1,   /* no dongle in the port */
    AA_WLAN_FAIL_RADIO = 2,       /* the radio did not come up */
    AA_WLAN_FAIL_PORT = 3,        /* the projection endpoint could not listen */
    AA_WLAN_FAIL_REFUSED = 4,     /* the phone refused the projection */
    AA_WLAN_FAIL_THREADS = 5,     /* the threads of the connection did not start */
    AA_WLAN_FAIL_NO_USB = 6,      /* the USB stack did not answer: the dongle was not searched for */
    AA_WLAN_FAIL_BT = 7,          /* the dongle's Bluetooth did not open: no session is possible */
};

/* The exit code of the helper. The plugin reads it to know how long to wait
 * before it starts another one.
 *
 * The setup is broken when the helper could not get the radio up for a reason
 * that does not get better by itself: the link, the radio or the port. Every
 * try then waits longer than the last.
 *
 * The dongle is not one of them, in either direction: it is not in the port,
 * or it went away while the helper ran. The user puts it back, and the helper
 * waits fifteen seconds for it on its own, so the wait stays short.
 *
 * These codes are not the reasons above. The reason says why the helper gave
 * up and is shown on the screen; the code says how it ended and decides the
 * wait. The two families have numbers of their own, and they do not mean the
 * same thing: the code 2 is a missing dongle, and the reason 2 is a radio
 * that did not come up. */
enum {
    AA_WLAN_EXIT_STOPPED = 0,      /* the plugin stopped it */
    AA_WLAN_EXIT_LINK = 1,         /* the shared link could not be opened */
    AA_WLAN_EXIT_NO_DONGLE = 2,    /* no dongle in the port */
    AA_WLAN_EXIT_RADIO = 3,        /* the radio did not come up */
    AA_WLAN_EXIT_PORT = 4,         /* the projection port could not be opened */
    AA_WLAN_EXIT_DONGLE_GONE = 5   /* the dongle went away while it ran */
};

/* One direction: the producer writes at wpos, the consumer reads at rpos. The
 * producer waits when the ring is full: the bytes of a session cannot be
 * dropped. */
typedef struct {
    volatile uint32_t wpos;
    volatile uint32_t rpos;
} aa_wlan_ring;

typedef struct {
    uint32_t magic;
    uint32_t size; /* the size of the whole file, the header and the two rings */
    volatile uint32_t state;
    volatile uint32_t reason; /* why the helper gave up: AA_WLAN_FAIL_* */
    aa_wlan_ring rx;          /* the helper writes, the session reads */
    aa_wlan_ring tx;          /* the session writes, the helper reads */
    uint32_t pad[6];
} aa_wlan_hdr;

#define AA_WLAN_BYTES (sizeof(aa_wlan_hdr) + (2u * AA_WLAN_RING_SIZE))

/* The values the plugin has to write by hand: the QNX 6.3 libc of the target
 * has no C++ headers, so the plugin cannot include <sys/mman.h> and declares
 * the calls itself. These are the QNX values: PROT_READ is 0x100 and
 * MAP_SHARED is 1. */
#define AA_WLAN_PROT_READ 0x100
#define AA_WLAN_MAP_SHARED 1

/* Is this mapping the link? A file that is not the link, or one that the
 * helper has not written yet, is not one. */
static inline int aa_wlan_link_is(const void *p)
{
    const aa_wlan_hdr *h = (const aa_wlan_hdr *)p;
    return (h != NULL) && (h->magic == AA_WLAN_LINK_MAGIC) && (h->size == AA_WLAN_BYTES);
}

/* The ring of one direction. The data of the rx ring comes first, then the tx. */
static inline uint8_t *aa_wlan_rx_data(aa_wlan_hdr *h)
{
    return (uint8_t *)h + sizeof(aa_wlan_hdr);
}

static inline uint8_t *aa_wlan_tx_data(aa_wlan_hdr *h)
{
    return (uint8_t *)h + sizeof(aa_wlan_hdr) + AA_WLAN_RING_SIZE;
}

/* The compiler must not move the bytes of a ring past the position that
 * publishes them. The C standard leaves that open: a volatile access is
 * ordered against the other volatile accesses, not against the ordinary ones.
 * The barrier says that the memory is as it is. */
static inline void aa_wlan_barrier(void)
{
    __asm__ __volatile__("" ::: "memory");
}

/* How much room is left in a ring. */
static inline uint32_t aa_wlan_room(const aa_wlan_ring *r)
{
    uint32_t used = r->wpos - r->rpos;
    if (used > AA_WLAN_RING_SIZE) {
        return 0;
    }
    return AA_WLAN_RING_SIZE - used;
}

/* How much is waiting in a ring. */
static inline uint32_t aa_wlan_pending(const aa_wlan_ring *r)
{
    uint32_t used = r->wpos - r->rpos;
    return used > AA_WLAN_RING_SIZE ? AA_WLAN_RING_SIZE : used;
}

/* Writes n bytes into a ring. The caller must have checked the room. The bytes
 * may wrap around the end, so they are written in two parts. */
static inline void aa_wlan_ring_write(aa_wlan_ring *r, uint8_t *data, const uint8_t *b, uint32_t n)
{
    uint32_t off = r->wpos % AA_WLAN_RING_SIZE;
    uint32_t first = AA_WLAN_RING_SIZE - off;
    if (first > n) {
        first = n;
    }
    memcpy(data + off, b, first);
    if (n > first) {
        memcpy(data, b + first, n - first);
    }
    /* The bytes are in place before the position that publishes them. */
    aa_wlan_barrier();
    r->wpos += n;
}

/* Reads up to n bytes out of a ring. Returns how many were read. */
static inline uint32_t aa_wlan_ring_read(aa_wlan_ring *r, uint8_t *data, uint8_t *b, uint32_t n)
{
    uint32_t have = aa_wlan_pending(r);
    uint32_t off = r->rpos % AA_WLAN_RING_SIZE;
    uint32_t first;
    if (have == 0) {
        return 0;
    }
    if (n < have) {
        have = n;
    }
    first = AA_WLAN_RING_SIZE - off;
    if (first > have) {
        first = have;
    }
    memcpy(b, data + off, first);
    if (have > first) {
        memcpy(b + first, data, have - first);
    }
    /* The bytes are read before the position that frees them. */
    aa_wlan_barrier();
    r->rpos += have;
    return have;
}

#endif

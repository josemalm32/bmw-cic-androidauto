/* The POSIX interfaces of the shared memory, the clock and the threads. On the
 * car the build defines _QNX_SOURCE, which exposes them; on a host the strict
 * -std=c99 does not, and the functions would be used without a declaration. */
#if !defined(__QNX__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

/*
 * aawireless: the helper that owns the wireless side of Android Auto.
 *
 * The plugin (AAPlugin) starts this program and then runs the Android Auto
 * session in its own process. The two talk through shared memory, because the
 * session and the radio cannot live in the same binary: the session is under
 * the license of the plugin, the radio is under the license of the stack it
 * comes from.
 *
 * What this program does, in order:
 *
 *   1. It opens the shared link and says it is starting.
 *   2. It opens the dongle (the RTL8821CU) and brings up the 5 GHz access
 *      point, the address service and the Bluetooth stack.
 *   3. It says the radio is up. The phone finds the car over Bluetooth, opens
 *      the RFCOMM channel and gets the credentials of the access point and the
 *      address of the projection endpoint (aa_wpp.c).
 *   4. The phone joins the access point and opens the TCP connection. This
 *      program takes it and says the phone is on the line.
 *   5. From then on the bytes of the session travel through the shared link.
 *
 * The program ends when the plugin stops it (SIGTERM). The radio stays up
 * between the connections: the phone may come back, and a second session may
 * follow the first one.
 */
#include "aa_hfp.h"
#include "aa_wlan_link.h"
#include "aap_paths.h"
#include "aa_wpp.h"
#include "bt_sdp.h"
#include "bt_stack.h"
#include "usb_rtl8821cu_qnx.h"
#include "wl_log.h"
#include "wl_sock.h"
#include "wl_wireless.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stddef.h>
#include <sys/stat.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define TAG "aawl"

/* Where the dongle's firmware and the state (the passphrase, the paired
 * phones) live. Same directory as the rest of the plugin. */
#define FW_DIR "/mnt/hbdebug/aap/fw"
#define STATE_DIR "/mnt/hbdebug/aap/state"

/* The name of the access point. The phone is told it in the setup message. */
#define AP_SSID "BMW CIC"

/* How long to wait for the dongle, in milliseconds. */
#define DONGLE_WAIT_MS 15000

static aa_wlan_hdr *g_link;
static int g_link_fd = -1;
static struct wl_wireless *g_wl;
static uint16_t g_bound_port;      /* the port the projection endpoint listens on */
static int g_sock = -1;
static volatile int g_stop;
/* The connection to the phone is over. The two proxy threads watch it: they must
 * end before the next connection starts, or the bytes of two phones would end up
 * in the same ring. */
static volatile int g_conn_end;

/* The projection protocol of the channel that is open. The reader thread owns
 * it: the Bluetooth thread only starts a new one, and the reader of the old
 * channel ends with the protocol of that channel. Two threads must never touch
 * one instance: the Bluetooth thread used to free the instance while the reader
 * of the old channel was still reading from it. */
struct wpp_channel {
    struct wl_stream *stream;
    struct aa_wpp *wpp;
};
static pthread_mutex_t g_channel_lock = PTHREAD_MUTEX_INITIALIZER;
static struct wpp_channel *g_channel;   /* the channel that is open */

/* The readers of the Bluetooth channels that are still running.
 *
 * A reader is detached: it ends when its channel does, and it frees what
 * belongs to it. Its channel lives inside the Bluetooth stack, though, and
 * the stack may not be torn down while a reader is still inside it. This
 * counts the readers, and the shutdown waits for the count to reach zero
 * before the stack goes.
 *
 * The count reaches zero on its own, and soon: a read gives up after half a
 * second and a send after a second and a half (the USB write to the dongle
 * has its own timeout), so a reader that is told to stop is gone within two
 * seconds. */
static pthread_mutex_t g_readers_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_readers;

/* The nap of the helper, below. */
static void wl_nap_ms(int ms);

static void reader_done(void)
{
    pthread_mutex_lock(&g_readers_lock);
    --g_readers;
    pthread_mutex_unlock(&g_readers_lock);
}

static int readers_left(void)
{
    int left;
    pthread_mutex_lock(&g_readers_lock);
    left = g_readers;
    pthread_mutex_unlock(&g_readers_lock);
    return left;
}

/* Waits for the readers to end, so that the stack they are inside may go.
 *
 * The wait is three seconds and no longer: a reader that is told to stop is
 * gone within two (a read gives up after half a second, a send after a second
 * and a half). If it ever runs out, the log says so, because that means a
 * reader is stuck where this code believes none can be.
 *
 * The wait asks again every little while instead of sleeping on a condition:
 * a condition variable of POSIX counts its time on the wall clock unless it
 * is told otherwise, and the wall clock of a car can be set under it. */
static void readers_wait(void)
{
    struct timespec t;
    int left;
    clock_gettime(CLOCK_MONOTONIC, &t);
    t.tv_sec += 3;
    for (;;) {
        left = readers_left();
        if (left == 0) {
            return;
        }
        {
            struct timespec now;
            clock_gettime(CLOCK_MONOTONIC, &now);
            if ((now.tv_sec > t.tv_sec) ||
                ((now.tv_sec == t.tv_sec) && (now.tv_nsec >= t.tv_nsec))) {
                break;
            }
        }
        wl_nap_ms(5);
    }
    LOGE(TAG, "a reader of a Bluetooth channel did not end: %d left", left);
}

static int64_t wl_now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return ((int64_t)t.tv_sec * 1000) + (t.tv_nsec / 1000000);
}

static void wl_nap_ms(int ms)
{
    struct timespec t;
    t.tv_sec = ms / 1000;
    {
        long rest = (long)ms % 1000;
        t.tv_nsec = rest * 1000000L;
    }
    nanosleep(&t, 0);
}

/* ---- the shared link ---- */

/* One helper owns the dongle and the link. A second one — a helper left behind
 * by a plugin that died, or two starts too close together — would reset the
 * rings under the first and drive the dongle at the same time.
 *
 * The claim is a write lock on the link's own file. The kernel gives it back
 * when the process ends, however it ends, so a helper killed by a signal
 * cannot leave the link claimed. Where the file system has no locks the helper
 * goes on without one and says so: the claim is an addition, not a
 * dependency. */
static int link_claim(int fd)
{
    struct flock fl = { .l_type = F_WRLCK, .l_whence = SEEK_SET, .l_start = 0, .l_len = 0 };
    if (fcntl(fd, F_SETLK, &fl) == 0) {   /* the whole file */
        return 0;
    }
    if ((errno == EACCES) || (errno == EAGAIN)) {
        return -1;  /* another helper holds it */
    }
    LOGW(TAG, "the link cannot be locked (errno %d): going on without the claim", errno);
    return 0;
}

static int link_open(void)
{
    int fd;
    void *p;
    aa_wlan_hdr *h;
    fd = shm_open(AA_WLAN_LINK_NAME, O_RDWR | O_CREAT, AA_WLAN_LINK_MODE);
    if (fd < 0) {
        LOGE(TAG, "cannot open the link %s", AA_WLAN_LINK_NAME);
        return -1;
    }
    if (link_claim(fd) != 0) {
        LOGE(TAG, "another helper holds the link: this one ends");
        close(fd);
        return -1;
    }
    if (ftruncate(fd, AA_WLAN_BYTES) < 0) {
        LOGE(TAG, "cannot size the link");
        close(fd);
        return -1;
    }
    p = mmap(0, AA_WLAN_BYTES, (PROT_READ | PROT_WRITE), MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) {
        LOGE(TAG, "cannot map the link");
        close(fd);
        return -1;
    }
    h = (aa_wlan_hdr *)p;
    if (h->magic != AA_WLAN_LINK_MAGIC) {
        memset(h, 0, sizeof *h);
        h->magic = AA_WLAN_LINK_MAGIC;
        h->size = AA_WLAN_BYTES;
    } else {
        /* A run before this one left bytes in the rings. */
        h->rx.wpos = 0;
        h->rx.rpos = 0;
        h->tx.wpos = 0;
        h->tx.rpos = 0;
    }
    h->reason = AA_WLAN_FAIL_NONE;
    g_link = h;
    g_link_fd = fd;
    return 0;
}

static void link_state(uint32_t state)
{
    if (g_link != NULL) {
        /* A failure is the last word of the helper: the threads that end with
         * the connection write PHONE_OUT after it, and that would take the
         * reason off the page. A new connection (PHONE_IN) starts over. */
        if ((g_link->state == AA_WLAN_FAILED) && (state == AA_WLAN_PHONE_OUT)) {
            return;
        }
        g_link->state = state;
    }
}

/* The rings belong to one connection: what is left of the last one is not part
 * of the next session. The helper resets them before it says the phone is in,
 * so the session, which only reads the state, never sees a half written ring. */
static void link_reset(void)
{
    if (g_link == NULL) {
        return;
    }
    g_link->rx.wpos = 0;
    g_link->rx.rpos = 0;
    g_link->tx.wpos = 0;
    g_link->tx.rpos = 0;
}

/* The plugin stops the helper with a signal. The handler only sets the flag:
 * everything else happens in the main loop, where it is safe. */
static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

/* ---- the Bluetooth side: the wireless projection protocol ---- */

static int wl_wpp_send(void *user, const uint8_t *b, size_t n)
{
    struct wl_stream *s = user;
    if (!s) {
        return -1;
    }
    return (s->write(s, b, n) == 0) ? (int)n : -1;
}

static void wpp_ready(void *user)
{
    (void)user;
    LOGI(TAG, "the phone has the access point and the address: waiting for the TCP connection");
}

static void wpp_rejected(void *user, int reason)
{
    (void)user;
    LOGW(TAG, "the phone refused the projection: reason %d", reason);
    /* The session waits for the phone: it must be told that the phone will
     * not come, and why. */
    if (g_link != NULL) {
        g_link->reason = AA_WLAN_FAIL_REFUSED;
        link_state(AA_WLAN_FAILED);
    }
}

/* Reads the RFCOMM channel and feeds the protocol.
 *
 * The channel of the projection lives as long as the phone keeps it open, not
 * as long as the TCP connection of the projection lives: the phone talks to it
 * over Bluetooth while the projection runs over the network, and the two end
 * at different times. The reader therefore stops only when the channel itself
 * ends, so that the phone stays reachable and can be invited again. */
static void *rfcomm_reader(void *arg)
{
    struct wpp_channel *ch = arg;
    struct wl_stream *s = ch->stream;
    uint8_t buf[512];
    int current;
    for (;;) {
        int n = s->read(s, buf, sizeof buf, 500);
        if ((g_stop != 0) || (n < 0)) {
            break;
        }
        if ((n > 0) && (ch->wpp != NULL)) {
            if (aa_wpp_feed(ch->wpp, buf, (size_t)n) < 0) {
                /* The stream is out of step: there is no way to find the next
                 * frame in it. The link is over. */
                LOGW(TAG, "the phone sent something the protocol does not understand");
                break;
            }
        }
        if (ch->wpp != NULL) {
            /* The protocol waits for the phone: the read times out every now
             * and then, and the wait has to end some way. */
            aa_wpp_tick(ch->wpp);
        }
    }
    LOGI(TAG, "the Bluetooth link with the phone is gone");
    /* A phone that comes back opens a new channel: the reader of the old one
     * must not say that the phone is gone. It is the current channel only if
     * no other one has taken its place. */
    pthread_mutex_lock(&g_channel_lock);
    current = (g_channel == ch);
    if (current) {
        g_channel = NULL;
    }
    pthread_mutex_unlock(&g_channel_lock);
    /* The protocol of this channel goes with the channel: nobody else holds
     * it, and the Bluetooth thread never touches it. */
    if (ch->wpp != NULL) {
        aa_wpp_destroy(ch->wpp);
        ch->wpp = NULL;
    }
    free(ch);
    if (current) {
        link_state(AA_WLAN_PHONE_OUT);
    }
    /* Last: the shutdown may free the stack as soon as this is seen. */
    reader_done();
    return 0;
}

/* The phone joined the access point: when, and whether the wait for the
 * projection was already written in the log. A phone can pass the WPA2
 * handshake and never open the projection, and then the page says "waiting
 * for the phone" with the phone already on the network: this says which of
 * the two halves is missing, without reading the counters. */
/* A long, and not an int64_t: the callback runs on the thread of the radio,
 * the report on the one of the connection, and a 32-bit read is one read.
 * The stamp is truncated, as the supervisor's clock is, and the difference
 * survives the wrap. */
static volatile unsigned long g_sta_up_at;   /* 0: the phone is not on the access point */
static volatile int g_sta_wait_logged;

static void on_phone_on_ap(void *user, const uint8_t sta_mac[6])
{
    (void)user;
    (void)sta_mac;
    g_sta_up_at = (unsigned long)wl_now_ms();
    if (g_sta_up_at == 0) {
        g_sta_up_at = 1;   /* 0 is "not on the access point" */
    }
    g_sta_wait_logged = 0;
}

static void on_phone_left_ap(void *user, const uint8_t sta_mac[6], int why)
{
    (void)user;
    (void)sta_mac;
    (void)why;
    g_sta_up_at = 0;
    g_sta_wait_logged = 0;
}

static void phone_wait_report(void)
{
    unsigned long waited;
    if ((g_sta_up_at == 0) || (g_sta_wait_logged != 0)) {
        return;
    }
    waited = ((unsigned long)wl_now_ms() - g_sta_up_at) & 0xffffffffUL;
    if (waited >= 10000UL) {
        unsigned long secs = waited / 1000UL;
        LOGE(TAG, "the phone has been on the access point for %d s and has not opened the projection",
             (int)secs);
        g_sta_wait_logged = 1;
    }
}

static void on_rfcomm_ready(void *user, struct wl_stream *stream, const char *peer_mac,
                           unsigned channel)
{
    struct aa_wpp_cfg cfg;
    struct aa_wpp *wpp;
    struct wpp_channel *ch;
    pthread_t reader;
    char bssid[18];
    const uint8_t *raw;

    (void)user;
    if (channel == BT_SDP_HFP_SERVER_CH) {
        /* The hands-free profile: the phone asks who the car is, and the
         * answers tell it. A phone that gets none shows the connection as
         * failed, and its Android Auto app wants a hands-free connection. */
        (void)aa_hfp_start(stream);
        return;
    }
    if (channel != BT_SDP_AA_SERVER_CH) {
        /* Another profile of the phone opened a channel. The projection has its
         * own: the phone opens it when it is ready. */
        LOGI(TAG, "the phone opened the Bluetooth channel %u: not the projection", channel);
        return;
    }
    LOGI(TAG, "the phone opened the projection channel");
    /* A phone that comes back opens a new channel: the protocol of the old one
     * goes with its reader, and the old reader must not say that the phone is
     * gone. This thread never touches the old channel again. */

    memset(&cfg, 0, sizeof cfg);
    cfg.ssid = wl_wireless_ssid(g_wl);
    raw = wl_wireless_bssid(g_wl);
    if (raw != NULL) {
        snprintf(bssid, sizeof bssid, "%02x:%02x:%02x:%02x:%02x:%02x", raw[0], raw[1], raw[2],
                 raw[3], raw[4], raw[5]);
        cfg.bssid = bssid;
    }
    cfg.passphrase = wl_wireless_passphrase(g_wl);
    cfg.channel = (uint8_t)wl_wireless_channel(g_wl);
    cfg.ip_address = wl_wireless_ipv4(g_wl);
    cfg.port = g_bound_port ? g_bound_port : WPP_PROJECTION_PORT;
    cfg.send = wl_wpp_send;
    cfg.user = stream;
    cfg.on_ready = wpp_ready;
    cfg.on_rejected = wpp_rejected;

    wpp = aa_wpp_create(&cfg);
    if (!wpp) {
        LOGE(TAG, "no room for the protocol state");
        return;
    }
    if (aa_wpp_start(wpp) != 0) {
        LOGE(TAG, "cannot ask the phone for its version");
        aa_wpp_destroy(wpp);
        return;
    }
    ch = calloc(1, sizeof *ch);
    if (!ch) {
        LOGE(TAG, "no room for the channel");
        aa_wpp_destroy(wpp);
        return;
    }
    ch->stream = stream;
    ch->wpp = wpp;
    /* The channel is the current one before the reader starts: a reader that
     * ends at once has to find it there. */
    pthread_mutex_lock(&g_channel_lock);
    g_channel = ch;
    pthread_mutex_unlock(&g_channel_lock);
    pthread_mutex_lock(&g_readers_lock);
    ++g_readers;
    pthread_mutex_unlock(&g_readers_lock);
    if (pthread_create(&reader, NULL, rfcomm_reader, ch) == 0) {
        pthread_detach(reader);
    } else {
        LOGE(TAG, "cannot read the projection channel");
        reader_done();     /* the reader that was counted never started */
        pthread_mutex_lock(&g_channel_lock);
        if (g_channel == ch) {
            g_channel = NULL;
        }
        pthread_mutex_unlock(&g_channel_lock);
        aa_wpp_destroy(wpp);
        free(ch);
    }
}

/* ---- the TCP side ---- */

/* The phone to the session. */
static void *sock_to_session(void *arg)
{
    uint8_t buf[8192];
    (void)arg;
    for (;;) {
        int n = wl_sock_recv(g_sock, buf, sizeof buf, 500);
        uint32_t off = 0;
        if (n == WL_SOCK_CLOSED) {
            break;
        }
        if (n > 0) {
            /* What came in is given to the session first: the end of the
             * connection must not throw away the last bytes of the phone. */
            while (off < (uint32_t)n) {
                uint32_t room, chunk, want;
                want = (uint32_t)n - (uint32_t)off;
                room = aa_wlan_room(&g_link->rx);
                while (room == 0) {
                    if ((g_stop != 0) || (g_conn_end != 0)) {
                        return 0;
                    }
                    wl_nap_ms(2);
                    room = aa_wlan_room(&g_link->rx);
                }
                chunk = (room < want) ? room : want;
                aa_wlan_ring_write(&g_link->rx, aa_wlan_rx_data(g_link), buf + off, chunk);
                off += chunk;
            }
        }
        if ((g_stop != 0) || (g_conn_end != 0)) {
            /* The connection is over: this thread leaves the socket before it
             * is closed, so that the socket table of lwIP does not keep a
             * thread waiting on a socket that is handed to the next
             * connection. */
            break;
        }
    }
    LOGI(TAG, "the phone closed the projection connection");
    link_state(AA_WLAN_PHONE_OUT);
    return 0;
}

/* The session to the phone. */
static void *session_to_sock(void *arg)
{
    uint8_t buf[8192];
    (void)arg;
    for (;;) {
        uint32_t pending = aa_wlan_pending(&g_link->tx);
        uint32_t n;
        if ((g_stop != 0) || (g_conn_end != 0)) {
            break;
        }
        if (pending == 0) {
            wl_nap_ms(2);
            continue;
        }
        n = pending < sizeof buf ? pending : (uint32_t)sizeof buf;
        {
            uint32_t got = aa_wlan_ring_read(&g_link->tx, aa_wlan_tx_data(g_link), buf, n);
            if (got == 0) {
                continue;
            }
            n = got;
        }
        if (wl_sock_send_all(g_sock, buf, n) < 0) {
            break;
        }
    }
    return 0;
}

/* ---- the end of a session ---- */

/* Why a wait ends.
 *
 * Three things can end a wait: the phone goes, the dongle goes, or the
 * plugin stops the helper. The radio is asked as well: the dongle can be
 * unplugged under a session, and then the phone is out of reach, but the
 * connection stays up until the keep-alive of the socket gives up, a minute
 * and a half later. The radio knows at once, so the helper must not wait for
 * the phone.
 *
 * There is one place that decides this, and both waits ask it: the wait for
 * the phone to come and the wait for it to go. When the rule was written
 * twice, the copy that answered the phone to come was the one that was
 * forgotten when the dongle was unplugged under a session, and the helper
 * sat there for ninety seconds until the socket gave up. */
enum {
    WAIT_RUNNING = 0,
    WAIT_PHONE_GONE,
    WAIT_DONGLE_GONE,
    WAIT_STOPPED
};

/* Why the wait ends.
 *
 * The state of the link says whether the phone is on the line: the reader of
 * the socket writes AA_WLAN_PHONE_OUT when the connection ends. That is a
 * reason to end a session, but not a reason to end the wait for a phone that
 * has not come yet, so the caller says which wait it is.
 *
 * The dongle and the stop flag end any wait, and the dongle ends it before
 * the socket can: the radio hears the dongle leave, and the socket only
 * finds out when its keep-alive gives up. */
static int wait_end(uint32_t state, int dongle_gone, int stopped, int waiting_for_phone)
{
    if (stopped != 0) {
        return WAIT_STOPPED;
    }
    if (dongle_gone != 0) {
        return WAIT_DONGLE_GONE;
    }
    if ((!waiting_for_phone) && (state != AA_WLAN_PHONE_IN)) {
        return WAIT_PHONE_GONE;
    }
    return WAIT_RUNNING;
}

/* The dongle is gone: the radio cannot come back and the phone is out of
 * reach. The helper ends; the plugin starts another one, which waits for the
 * dongle the same way and gives up after fifteen seconds. */
static void end_for_the_dongle(int *exit_code)
{
    LOGE(TAG, "the dongle is gone: the helper ends");
    if (g_link != NULL) {
        g_link->reason = AA_WLAN_FAIL_NO_DONGLE;
    }
    link_state(AA_WLAN_FAILED);
    *exit_code = AA_WLAN_EXIT_DONGLE_GONE;
}

/* ---- the main ---- */

/* The log goes to a file when the plugin names one, the way cicaalive does. */
static FILE *g_logf;

static void log_to_file(const char *line)
{
    if (g_logf != NULL) {
        /* A log that cannot be written must not take the program down, but the
         * failure is worth knowing: the disk may be full. */
        if ((fputs(line, g_logf) == EOF) || (fputc('\n', g_logf) == EOF) || (fflush(g_logf) != 0)) {
            fclose(g_logf);
            g_logf = NULL;
        }
    }
}

/* The sessions, one after the other, until the plugin stops the helper or the
 * radio dies.
 *
 * It is a function of its own because it is the whole life of the helper: the
 * test drives it against a radio that dies under a session, which is what the
 * log of the car showed.
 *
 * Returns the reason the helper ends: the plugin reads it and decides how long
 * to wait before it starts another one. */
static int helper_serve(int listen_fd)
{
    pthread_t t1, t2;
    bool have_t1 = false, have_t2 = false;
    int exit_code = AA_WLAN_EXIT_STOPPED;

    for (;;) {
        struct wl_addr peer;
        int end = WAIT_RUNNING;
        int fd = wl_sock_accept(listen_fd, 1000, &peer);
        if (fd < 0) {
            /* No connection this time: the wait timed out, or the accept
             * failed. Either way the same question is asked, and the radio
             * knows at once whether the dongle has gone: nothing can come back
             * over a dongle that is not there. */
            end = wait_end(g_link->state, wl_wireless_dongle_gone(g_wl), g_stop, 1);
            if (end == WAIT_STOPPED) {
                break;
            }
            if (end == WAIT_DONGLE_GONE) {
                end_for_the_dongle(&exit_code);
                break;
            }
            if (fd != WL_SOCK_ACCEPT_TIMEOUT) {
                LOGW(TAG, "cannot take the phone's connection: %d", errno);
                wl_nap_ms(200);
            }
            phone_wait_report();
            continue;
        }
        g_sock = fd;
        /* The phone is on the line: the wait on the access point is over. */
        g_sta_up_at = 0;
        g_sta_wait_logged = 0;
        link_reset();
        /* The connection has ten seconds to live: the frames of the session are
         * small and often, and Nagle would hold them back. */
        wl_sock_tcp_tune(fd);
        LOGI(TAG, "the phone is on the line");
        g_conn_end = 0;
        have_t1 = (pthread_create(&t1, NULL, sock_to_session, 0) == 0);
        have_t2 = (pthread_create(&t2, NULL, session_to_sock, 0) == 0);
        if (!have_t1 || !have_t2) {
            LOGE(TAG, "cannot start the threads of the connection");
            g_conn_end = 1;
            if (g_link != NULL) {
                g_link->reason = AA_WLAN_FAIL_THREADS;
            }
            link_state(AA_WLAN_FAILED);
            if (g_sock >= 0) {
                wl_sock_shutdown(g_sock);
            }
            if (have_t1) {
                pthread_join(t1, NULL);
            }
            if (have_t2) {
                pthread_join(t2, NULL);
            }
            if (g_sock >= 0) {
                wl_sock_close(g_sock);
                g_sock = -1;
            }
            continue;
        }
        /* The state comes after the threads: a session that finds the phone on
         * the line must find the posts that carry its bytes. */
        link_state(AA_WLAN_PHONE_IN);
        /* Wait for the phone to go. Only the helper writes the state: the session
         * does not know whether the phone is still on the line.
         *
         * The radio is asked as well: the dongle can go away under a session,
         * and then the phone is out of reach, but the connection stays up until
         * the keep-alive of the socket gives up, a minute and a half later. The
         * radio knows at once, so the helper must not wait for the phone. */
        for (;;) {
            end = wait_end(g_link->state, wl_wireless_dongle_gone(g_wl), g_stop, 0);
            if (end != WAIT_RUNNING) {
                break;
            }
            wl_nap_ms(200);
        }
        if (end == WAIT_DONGLE_GONE) {
            end_for_the_dongle(&exit_code);
        }
        else if (end == WAIT_PHONE_GONE) {
            /* The phone is gone: close the connection and wait for the next one. */
            LOGI(TAG, "the phone is gone: waiting for the next one");
            link_state(AA_WLAN_PHONE_OUT);
        }
        /* The teardown, in every case: the plugin stopping the helper ends the
         * session as well, and the socket may not be closed while a thread
         * waits on it. */
        g_conn_end = 1;
        if (g_sock >= 0) {
            /* The shutdown wakes the thread that waits in select() on the
             * socket; the socket itself is closed after the threads are gone,
             * because a socket that is closed while a thread waits on it
             * stays marked in the socket table of lwIP, and the next
             * connection then finds the mark there. */
            wl_sock_shutdown(g_sock);
        }
        if (have_t1) {
            pthread_join(t1, NULL);
        }
        if (have_t2) {
            pthread_join(t2, NULL);
        }
        if (g_sock >= 0) {
            wl_sock_close(g_sock);
            g_sock = -1;
        }
        if (end != WAIT_PHONE_GONE) {
            /* The plugin stopped the helper, or the radio is gone: there is
             * nothing left to wait for. */
            break;
        }
    }
    return exit_code;
}

int main(int argc, char **argv)
{
    struct rtl_usb *wlan = NULL;
    struct bt_hci_usb *bt = NULL;
    struct wl_rtl_qnx *qnx;
    struct wl_wireless_cfg cfg;
    int64_t deadline;
    int bound_port = 0;
    int listen_fd = -1;
    /* Why the helper ends. The plugin reads it: it decides how long to wait
     * before it starts another one. */
    int exit_code = AA_WLAN_EXIT_STOPPED;

    wl_log_threshold = WL_LOG_INFO;

    /* The plugin stops the helper with SIGTERM: the radio must go down in an
     * orderly way, not with the process in the middle of a transfer. */
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);

    /* The plugin starts the helpers the same way: argv[1] is the command,
     * argv[2] the log file (it gives it when logging is on). Without one the
     * helper writes beside the other logs, so that a test in a car leaves a
     * trace even when the logging of the plugin is off. */
    {
        const char *logp = (argc > 2) ? argv[2] : 0;
        if (logp == 0 || logp[0] == '\0') {
            logp = AAP_LOGDIR "/aawireless.log";
        }
        mkdir(AAP_LOGDIR, 0755);
        g_logf = fopen(logp, "a");
        if (g_logf != NULL) {
            wl_log_sink = log_to_file;
        }
        else {
            LOGW(TAG, "cannot open the log file %s", logp);
        }
    }

    if (link_open() != 0) {
        return AA_WLAN_EXIT_LINK;
    }
    link_state(AA_WLAN_STARTING);
    LOGI(TAG, "the wireless helper starts");

    /* The dongle. */
    deadline = wl_now_ms() + DONGLE_WAIT_MS;
    qnx = wl_rtl_qnx_open(deadline, 0, &wlan, &bt);
    if (!qnx) {
        /* Three failures, three words: the USB stack that did not answer, a
         * Bluetooth that did not open, and a dongle missing from the port.
         * The first two are not a broken setup — the stack of a CIC that has
         * just booted comes up by itself (about 45 s, AALOGS/client), and a
         * busy interface is free a moment later — except Bluetooth, which
         * leaves the helper with nothing it can do: it ends, and the plugin
         * starts another one five seconds later. */
        if (wl_rtl_qnx_fail_bt() != 0) {
            LOGE(TAG, "the dongle's Bluetooth did not open: ending");
            g_link->reason = AA_WLAN_FAIL_BT;
            link_state(AA_WLAN_FAILED);
            return AA_WLAN_EXIT_RADIO;
        }
        if (wl_rtl_qnx_fail_no_usb() != 0) {
            LOGE(TAG, "the USB stack is not up: the dongle was not searched for");
            g_link->reason = AA_WLAN_FAIL_NO_USB;
        } else {
            LOGE(TAG, "no Wi-Fi dongle");
            g_link->reason = AA_WLAN_FAIL_NO_DONGLE;
        }
        link_state(AA_WLAN_FAILED);
        return AA_WLAN_EXIT_NO_DONGLE;
    }

    /* The access point, the address service and the Bluetooth stack. */
    memset(&cfg, 0, sizeof cfg);
    cfg.name = AP_SSID;
    cfg.fw_dir = FW_DIR;
    cfg.state_dir = STATE_DIR;
    cfg.on_rfcomm_ready = on_rfcomm_ready;
    cfg.on_rfcomm_closed = NULL;
    cfg.on_sta_authorized = on_phone_on_ap;
    cfg.on_sta_disconnected = on_phone_left_ap;
    g_wl = wl_wireless_start(wlan, bt, &cfg);
    if (!g_wl) {
        const char *step = wl_wireless_failed_step();
        LOGE(TAG, "the radio did not come up: %s", step ? step : "unknown");
        g_link->reason = AA_WLAN_FAIL_RADIO;
        link_state(AA_WLAN_FAILED);
        wl_rtl_qnx_close(qnx);
        return AA_WLAN_EXIT_RADIO;
    }
    LOGI(TAG, "the access point is up: %s, channel %d", wl_wireless_ssid(g_wl),
         wl_wireless_channel(g_wl));
    link_state(AA_WLAN_RADIO_UP);

    /* The projection endpoint. The phone connects here after it joined the
     * access point. */
    listen_fd = wl_sock_tcp_listen(0, WPP_PROJECTION_PORT, &bound_port);
    g_bound_port = (uint16_t)bound_port;
    if (listen_fd < 0) {
        LOGE(TAG, "cannot listen on the port %d", WPP_PROJECTION_PORT);
        g_link->reason = AA_WLAN_FAIL_PORT;
        link_state(AA_WLAN_FAILED);
        wl_wireless_stop(g_wl);
        wl_rtl_qnx_close(qnx);
        return AA_WLAN_EXIT_PORT;
    }
    /* One line with everything the helper needs to serve a phone: a
     * capability it lacks is named here, so that it cannot hide inside a
     * successful start (run 21 came up with BT=none and looked healthy). */
    LOGI(TAG, "the radio is ready: WLAN ok, Bluetooth %s, access point %s ch %u, waiting for the phone on the port %d",
         (bt != NULL) ? "ok" : "MISSING", wl_wireless_ssid(g_wl),
         (unsigned)wl_wireless_channel(g_wl), bound_port);

    /* The radio stays up until the plugin stops the helper: the phone may join
     * the access point again, and a second session may follow the first one. */
    exit_code = helper_serve(listen_fd);

    g_stop = 1;
    g_conn_end = 1;
    if (g_sock >= 0) {
        wl_sock_shutdown(g_sock);
        wl_sock_close(g_sock);
    }
    /* The protocol of the projection belongs to the reader of its channel:
     * that reader ends it when the channel does. This thread must not free it
     * under the reader's feet. */
    /* The answering of the hands-free profile reads from a channel of the
     * Bluetooth stack: it has to stop before the stack goes. */
    aa_hfp_stop();
    /* The readers of the Bluetooth channels are detached, and their channels
     * live inside the stack: it may not be torn down under them. */
    readers_wait();
    wl_wireless_stop(g_wl);
    wl_rtl_qnx_close(qnx);
    LOGI(TAG, "the wireless helper ends");
    return exit_code;
}

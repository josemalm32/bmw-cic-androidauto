/* USB side of the head unit on QNX 6.3 io-usb (libusbdi.so.2):
 *   1. connect to io-usb as a client driver, log every device/interface,
 *   2. pick an Android phone, ask AOA protocol (vendor req 51),
 *   3. send identity strings (52) and START (53) -> phone re-enumerates as accessory,
 *   4. attach to 18d1:2d00/2d01, open bulk IN/OUT pipes -> aa_transport_t.
 * The CIC itself has no AOA support: this file IS the AOA host implementation. */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <sys/syspage.h>
#include <sys/usbdi.h>
#include "aa_core.h"
#include "aa_usb.h"
#include "aa_usb_recover.h"
#include "cond_mono.h"

#define GOOGLE_VID 0x18d1
#define AOA_PID_ACC 0x2d00
#define AOA_PID_ACC_ADB 0x2d01
#define APPLE_VID 0x05ac

#define MAXDEV 32
static usbd_device_instance_t g_inst[MAXDEV];
static int g_ninst;
static int g_gen;  /* bumps on every insertion/removal */
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static aa_log_fn LG;
/* Dead link (from the CarPlay port's usb_qnx.c): a bulk OUT that timed out while nothing came IN either, and
 * io-usb did not report the phone removed. io-usb or the controller may be wedged: nothing of this connection
 * is touched again (usbd_detach/usbd_disconnect would wait for io-usb forever), and the next open restarts
 * io-usb if the phone is still listed in the configuration it hung in. A REMOVE of it clears the state. */
#define DEAD_MS 4500u
static volatile int g_dead;
static usbd_device_instance_t g_dead_inst, g_acc_inst;
static volatile unsigned g_last_in;
static int g_acc_gen;                /* g_gen when the accessory was attached */
static struct usbd_device *g_acc;
static volatile int g_gone;         /* the attached accessory was reported removed: no transfer waits for it */
extern int g_aa_unclean;             /* aa_core.c: the last session ended without a goodbye */
static unsigned mono_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (unsigned)(t.tv_sec * 1000u + t.tv_nsec / 1000000u);
}

static void ins(struct usbd_connection *c, usbd_device_instance_t *in)
{
    (void)c;
    pthread_mutex_lock(&g_mx);
    if (g_ninst < MAXDEV) g_inst[g_ninst++] = *in;
    ++g_gen;
    pthread_mutex_unlock(&g_mx);
    if (LG) LG("USB INSERT path=%d devno=%d vid=%04x pid=%04x class=%02x/%02x/%02x cfg=%d if=%d",
               in->path, in->devno, (unsigned)in->ident.vendor, (unsigned)in->ident.device,
               (unsigned)in->ident.dclass, (unsigned)in->ident.subclass, (unsigned)in->ident.protocol,
               (int)in->config, (int)in->iface);
}
static void wake_removed(void);
static void rem(struct usbd_connection *c, usbd_device_instance_t *in)
{
    int i, gone;
    (void)c;
    pthread_mutex_lock(&g_mx);
    for (i = 0; i < g_ninst; ++i)
        if (g_inst[i].path == in->path && g_inst[i].devno == in->devno) {
            g_inst[i] = g_inst[--g_ninst];
            --i;
        }
    if (g_dead && g_dead_inst.path == in->path && g_dead_inst.devno == in->devno)
        g_dead = 0;              /* io-usb still reports: it is alive, no restart needed */
    ++g_gen;
    gone = g_acc && !g_gone && g_acc_inst.path == in->path && g_acc_inst.devno == in->devno;
    if (gone) g_gone = 1;
    pthread_mutex_unlock(&g_mx);
    if (LG) LG("USB REMOVE path=%d devno=%d%s", in->path, in->devno, gone ? " (the AA accessory)" : "");
    if (gone) wake_removed();
}

static struct usbd_connection *g_conn;
static struct usbd_device *g_acc;
static struct usbd_pipe *g_pin, *g_pout;
static struct usbd_urb *g_urb_in, *g_urb_out;
static unsigned char *g_bin, *g_bout;
/* libusbdi's memory is mapped PROT_NOCACHE: every load of a received byte goes to the bus. The bytes are read through
 * a second, cached mapping of the same physical pages (idea and cache rules from the CarPlay port's usb_qnx.c): what
 * arrived is ocbi'd before its first load, and nothing is ever written through the view, so no dirty line can land
 * on a later transfer. g_bin starts on a cache line inside g_bin_mem (usbd_alloc returns page + 8). */
#define IN_SIZE 16384
#define OC_LINE 32u
static unsigned char *g_bin_mem;
static const unsigned char *g_view;      /* NULL: read g_bin itself */
static void *g_view_map;
static size_t g_view_len;
static int g_view_bad;                   /* the view once differed from the buffer: not used again */
static unsigned g_view_checks;           /* completions still compared with the uncached buffer */

static int g_ctl_silent;                 /* the last control transfer got no answer from the device at all */
/* A device that answered GET_PROTOCOL with nonsense: a Wi-Fi/Bluetooth dongle of the wireless projects (2357:011e said
 * 36601, issue 240). It is no phone; kept by path, number and ids, so a phone put in its place is still seen. */
static struct { int path, devno; unsigned vid, pid; int set; } g_not_phone;
static int not_phone(const usbd_device_instance_t *d)
{
    return g_not_phone.set && g_not_phone.path == d->path && g_not_phone.devno == d->devno &&
           g_not_phone.vid == d->ident.vendor && g_not_phone.pid == d->ident.device;
}

static int ctl(struct usbd_device *dev, struct usbd_pipe *p, int dir_in, int req, int val, int idx,
               void *data, int len)
{
    struct usbd_urb *u = usbd_alloc_urb(0);
    unsigned char *b = len ? usbd_alloc(len) : 0;
    _uint32 st = 0, got = 0;
    int rc;
    (void)dev;
    if (!u || (len && !b)) { if (b) usbd_free(b); if (u) usbd_free_urb(u); return -100; }
    if (!dir_in && len) memcpy(b, data, len);
    usbd_setup_vendor(u, dir_in ? URB_DIR_IN : URB_DIR_OUT, req, USB_TYPE_VENDOR | USB_RECIPIENT_DEVICE,
                      val, idx, b, len);
    rc = usbd_io(u, p, 0, 0, 2000);
    usbd_urb_status(u, &st, &got);
    g_ctl_silent = (st & USBD_USB_STATUS_MASK) == USBD_STATUS_DEV_NOANSWER;
    if (dir_in && b && rc == 0) memcpy(data, b, got < (unsigned)len ? got : (unsigned)len);
    if (LG) LG("USB ctl req=%d dir=%s rc=%d status=0x%08x len=%u", req, dir_in ? "IN" : "OUT", rc,
               (unsigned)st, (unsigned)got);
    if (b) usbd_free(b);
    usbd_free_urb(u);
    if (rc) return rc;
    if ((st & USBD_URB_STATUS_MASK) != USBD_STATUS_CMP) return -101;
    return (int)got;
}

static struct usbd_pipe *open_ctl(struct usbd_device *dev)
{
    struct usbd_desc_node *node;
    usbd_device_descriptor_t *dd = usbd_device_descriptor(dev, &node);
    struct usbd_pipe *p = 0;
    if (!dd) return 0;
    if (usbd_open_pipe(dev, (usbd_descriptors_t *)dd, &p) != 0) return 0;
    return p;
}

static int find_inst(int vid_acc_only, usbd_device_instance_t *out)
{
    int i, found = 0;
    pthread_mutex_lock(&g_mx);
    for (i = 0; i < g_ninst && !found; ++i) {
        usbd_device_instance_t *d = &g_inst[i];
        unsigned v = d->ident.vendor, p = d->ident.device, c = d->ident.dclass;
        if (vid_acc_only) {
            if (v == GOOGLE_VID && (p == AOA_PID_ACC || p == AOA_PID_ACC_ADB) && d->iface == 0) { *out = *d; found = 1; }
        } else {
            /* phone candidates: not Apple, not hub/mass storage/HID/audio; MTP/PTP(6), vendor(ff), misc(0) */
            if (v != APPLE_VID && c != 0x09 && c != 0x08 && c != 0x03 && c != 0x01 &&
                (c == 0x06 || c == 0xff || c == 0x00 || c == 0xef) && d->iface == 0 && !not_phone(d)) { *out = *d; found = 1; }
        }
    }
    pthread_mutex_unlock(&g_mx);
    return found;
}

#include "aa_watch.inc"

#define AOA_START_FAILED (-3)
#define AOA_START_TRIES 3
#define AOA_ASKS 4             /* accepted STARTs per open: each one can bring AA up on the phone */
#define AOA_PROTO_MAX 15        /* 1 and 2 exist */
static int g_reset_tried;       /* the accessory was reset and has not answered since */
/* AOA protocol (> 0) once START was accepted, else < 0 */
static int aoa_switch(usbd_device_instance_t *in)
{
    static const char *ids[6] = {"Android", "Android Auto", "Android Auto", "2.0.1",
                                 "https://www.android.com/auto/", "HU-CIC0000001"};
    struct usbd_device *dev = 0;
    struct usbd_pipe *p;
    unsigned char ver[2] = {0, 0};
    int rc, i, proto;
    g_ctl_silent = 0;
    rc = usbd_attach(g_conn, in, 0, &dev);
    LG("AOA attach vid=%04x pid=%04x rc=%d", (unsigned)in->ident.vendor, (unsigned)in->ident.device, rc);
    if (rc) return -1;
    p = open_ctl(dev);
    if (!p) { LG("AOA no control pipe"); usbd_detach(dev); return -1; }
    rc = ctl(dev, p, 1, 51, 0, 0, ver, 2);
    proto = ver[0] | (ver[1] << 8);
    LG("AOA GET_PROTOCOL rc=%d protocol=%d", rc, proto);
    if (rc >= 2) g_reset_tried = 0;
    if (rc >= 2 && proto > AOA_PROTO_MAX) {
        LG("USB not a phone: vid=%04x pid=%04x left alone", (unsigned)in->ident.vendor, (unsigned)in->ident.device);
        g_not_phone.path = in->path; g_not_phone.devno = in->devno;
        g_not_phone.vid = in->ident.vendor; g_not_phone.pid = in->ident.device; g_not_phone.set = 1;
        proto = 0;
    }
    if (rc < 2 || proto < 1) { usbd_close_pipe(p); usbd_detach(dev); return -2; }
    for (i = 0; i < 6; ++i) {
        rc = ctl(dev, p, 0, 52, 0, i, (void *)ids[i], (int)strlen(ids[i]) + 1);
        if (rc < 0) LG("AOA SEND_STRING %d failed %d", i, rc);
    }
    rc = ctl(dev, p, 0, 53, 0, 0, 0, 0);
    LG("AOA START rc=%d (phone must re-enumerate as 18d1:2d00)", rc);
    usbd_close_pipe(p);
    usbd_detach(dev);
    return rc < 0 ? AOA_START_FAILED : proto;
}

static void line_invalidate(const unsigned char *p, unsigned n)
{
#ifdef __SH4__
    const unsigned char *end = p + n;
    for (; p < end; p += OC_LINE) __asm__ __volatile__("ocbi @%0" : : "r"(p) : "memory");
#else
    (void)p; (void)n;
#endif
}
static void view_close(void)
{
    if (g_view_map) munmap(g_view_map, g_view_len);
    g_view_map = 0; g_view = 0;
}
/* ns per 100 bytes of memcpy from src, best of 3 */
static unsigned read_cost(unsigned char *tmp, const unsigned char *src, unsigned n, int cold)
{
    unsigned long long hz = SYSPAGE_ENTRY(qtime)->cycles_per_sec, best = ~0ULL, t;
    int i;
    for (i = 0; i < 3; ++i) {
        if (cold) line_invalidate(src, n);
        t = ClockCycles(); memcpy(tmp, src, n); t = ClockCycles() - t;
        if (t < best) best = t;
    }
    return hz ? (unsigned)(best * 1000000000ULL / hz * 100u / n) : 0;
}
/* Before the first request: nothing may be arriving in g_bin yet. */
static void view_open(void)
{
    off64_t phys = 0;
    size_t contig = 0, off;
    unsigned char *tmp;
    void *m;
    if (g_view_bad) return;
    if (mem_offset64(g_bin, NOFD, IN_SIZE, &phys, &contig) != 0 || contig < IN_SIZE) {
        LG("USB in: read uncached (errno=%d contiguous=%u)", errno, (unsigned)contig);
        return;
    }
    off = (size_t)(phys & 4095);
    g_view_len = (off + IN_SIZE + 4095) & ~(size_t)4095;
    m = mmap64(0, g_view_len, PROT_READ | PROT_WRITE, MAP_PHYS | MAP_SHARED, NOFD, phys - (off64_t)off);   /* ocbi counts as a write */
    if (m == MAP_FAILED) { LG("USB in: read uncached (mmap errno=%d)", errno); return; }
    g_view_map = m; g_view = (const unsigned char *)m + off;
    g_view_checks = 64;
    if ((tmp = malloc(8192)) != 0) {
        LG("USB in: cached view, ns per 100 bytes: uncached %u, cached %u", read_cost(tmp, g_bin, 8192, 0),
           read_cost(tmp, g_view, 8192, 1));
        free(tmp);
    }
}

static void xw_init(void);
static int open_accessory(usbd_device_instance_t *in)
{
    struct usbd_desc_node *root = 0, *node;
    usbd_descriptors_t *d;
    int i, rc;
    xw_init();
    g_acc_inst = *in; g_gone = 0;    /* before the attach: a removal right after it is seen */
    rc = usbd_attach(g_conn, in, 0, &g_acc);
    LG("ACC attach rc=%d", rc);
    if (rc) return -1;
    g_acc_gen = g_gen;
    g_last_in = mono_ms();
    usbd_interface_descriptor(g_acc, (_uint8)in->config, (_uint8)in->iface, (_uint8)in->alternate, &root);
    for (i = 0; (d = usbd_parse_descriptors(g_acc, root, USB_DESC_ENDPOINT, i, &node)) != 0; ++i) {
        unsigned addr = d->endpoint.bEndpointAddress, attr = d->endpoint.bmAttributes;
        LG("ACC endpoint addr=0x%02x attr=0x%02x maxpkt=%u", addr, attr, (unsigned)d->endpoint.wMaxPacketSize);
        if ((attr & 3) != USB_ATTRIB_BULK) continue;
        if ((addr & USB_ENDPOINT_IN) && !g_pin) usbd_open_pipe(g_acc, d, &g_pin);
        else if (!(addr & USB_ENDPOINT_IN) && !g_pout) usbd_open_pipe(g_acc, d, &g_pout);
    }
    LG("ACC pipes in=%p out=%p", (void *)g_pin, (void *)g_pout);
    if (!g_pin || !g_pout) return -2;
    g_urb_in = usbd_alloc_urb(0); g_urb_out = usbd_alloc_urb(0);
    g_bin_mem = usbd_alloc(IN_SIZE + OC_LINE); g_bout = usbd_alloc(16384 + 64);
    if (!g_urb_in || !g_urb_out || !g_bin_mem || !g_bout) return -3;
    g_bin = (unsigned char *)(((unsigned long)g_bin_mem + OC_LINE - 1) & ~(unsigned long)(OC_LINE - 1));
    view_open();
    return 0;
}

/* usbd_io() is asynchronous on this io-usb (car log: bulk OUT returned rc=0 with
 * URB status 0x00000000 = in progress). Completion is signalled through the
 * callback; we wait on a condvar. IN keeps one URB outstanding across polls so
 * a timeout never aborts a transfer that may already carry data. */
typedef struct { pthread_mutex_t m; pthread_cond_t c; volatile int done; clockid_t clk; } xw_t;
static xw_t g_wout = {PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, 0, CLOCK_REALTIME};
static xw_t g_win = {PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, 0, CLOCK_REALTIME};
static int g_in_pending = 0;
static unsigned g_rem_off, g_rem_len;

/* Once, before the first transfer (nobody waits yet; aa_usb_wake_input() may signal). */
static void xw_init(void)
{
    static int done;
    if (done) return;
    done = 1;
    pthread_mutex_lock(&g_win.m); g_win.clk = cond_init_mono(&g_win.c); pthread_mutex_unlock(&g_win.m);
    pthread_mutex_lock(&g_wout.m); g_wout.clk = cond_init_mono(&g_wout.c); pthread_mutex_unlock(&g_wout.m);
}

static void xfer_cb(struct usbd_urb *u, struct usbd_pipe *p, void *h)
{
    xw_t *w = (xw_t *)h;
    (void)u; (void)p;
    pthread_mutex_lock(&w->m);
    w->done = 1;
    pthread_cond_broadcast(&w->c);
    pthread_mutex_unlock(&w->m);
}
/* Only interrupt short live IN polls. The same URB stays posted. */
static int input_wake;
void aa_usb_wake_input(void)
{
    pthread_mutex_lock(&g_win.m);
    input_wake = 1;
    pthread_cond_signal(&g_win.c);
    pthread_mutex_unlock(&g_win.m);
}
static void wake_removed(void)
{
    xw_t *w[2];
    int i;
    w[0] = &g_win; w[1] = &g_wout;
    for (i = 0; i < 2; ++i) { pthread_mutex_lock(&w[i]->m); pthread_cond_broadcast(&w[i]->c); pthread_mutex_unlock(&w[i]->m); }
}
/* 1 = completed, 0 = timeout, input or removed */
static int xw_wait(xw_t *w, int ms, int live)   /* live: also ends when the accessory is removed */
{
    struct timespec ts;
    int r = 0;
    clock_gettime(w->clk, &ts);
    ts.tv_sec += ms / 1000;
    ts.tv_nsec += (long)(ms % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
    pthread_mutex_lock(&w->m);
    if (w == &g_win && ms > 0 && ms <= 5) {
        while (!w->done && !input_wake && !(live && g_gone) && r == 0) r = pthread_cond_timedwait(&w->c, &w->m, &ts);
        input_wake = 0;
    } else {
        while (!w->done && !(live && g_gone) && r == 0) r = pthread_cond_timedwait(&w->c, &w->m, &ts);
    }
    r = w->done;
    pthread_mutex_unlock(&w->m);
    return r;
}

/* What a failed bulk transfer looked like: bytes moved of those asked for, bus events since the attach. */
static void log_xfer(const char *dir, _uint32 st, _uint32 got, int want, int urc, unsigned quiet_ms)
{
    LG("USB bulk %s st=0x%08x got=%u want=%d status_rc=%d quiet_ms=%u bus_events=%d", dir, (unsigned)st,
       (unsigned)got, want, urc, quiet_ms, g_gen - g_acc_gen);
    aa_usb_power_log(LG, "at the bulk error", 0);
    aa_ehci_log(LG, "at the bulk error");
}

static int t_send(void *ctx, const unsigned char *b, int n)
{
    _uint32 st = 0, got = 0;
    int rc;
    if (g_dead || g_gone) return -1; /* do not wait 5 s again on a dead link */
    (void)ctx;
    if (n > 16384 + 64) return -1;
    memcpy(g_bout, b, n);
    g_wout.done = 0;
    usbd_setup_bulk(g_urb_out, URB_DIR_OUT, g_bout, n);
    rc = usbd_io(g_urb_out, g_pout, xfer_cb, &g_wout, USBD_TIME_INFINITY);
    if (rc) { LG("USB bulk out submit rc=%d", rc); return -1; }
    if (!xw_wait(&g_wout, 5000, 1)) {
        if (!g_gone && mono_ms() - g_last_in >= DEAD_MS) {
            int first;
            pthread_mutex_lock(&g_mx);
            first = !g_dead; g_dead = 1; g_dead_inst = g_acc_inst;
            pthread_mutex_unlock(&g_mx);
            if (first) {
                LG("USB link dead: nothing in or out for %u ms and the phone not reported removed", mono_ms() - g_last_in);
                aa_ehci_log(LG, "at the hang");
                aa_usb_power_log(LG, "at the hang", 0);
            }
            return -1;           /* no abort: it would wait for a wedged io-usb */
        }
        LG(g_gone ? "USB bulk out: accessory removed" : "USB bulk out timeout (phone not reading)");
        usbd_abort_pipe(g_pout);
        xw_wait(&g_wout, 500, 0);
        return -1;
    }
    rc = usbd_urb_status(g_urb_out, &st, &got);
    if ((st & USBD_URB_STATUS_MASK) != USBD_STATUS_CMP) {
        log_xfer("out", st, got, n, rc, mono_ms() - g_last_in);
        return -1;
    }
    return (int)got;
}
/* Keep one IN request in flight while the session thread decrypts and
 * parses the previous completion. Never reuse g_bin while it has a tail. */
static int post_in(void)
{
    int rc;
    if (g_in_pending || g_rem_len) return 0;
    g_win.done = 0;
    usbd_setup_bulk(g_urb_in, URB_DIR_IN | URB_SHORT_XFER_OK, g_bin, 16384);
    rc = usbd_io(g_urb_in, g_pin, xfer_cb, &g_win, USBD_TIME_INFINITY);
    if (rc) { LG("USB bulk in submit rc=%d", rc); return -1; }
    g_in_pending = 1;
    return 0;
}

/* After a completion, before its first load: the stale lines go. */
static void view_arrived(unsigned got)
{
    if (!g_view || !got) return;
    line_invalidate(g_view, got);
    if (!g_view_checks) return;
    --g_view_checks;
    if (memcmp(g_view, g_bin, got)) {
        g_view = 0; g_view_bad = 1;      /* unmapped at close */
        LG("USB in: the cached view differs, reading uncached from now on");
    }
}

static int t_recv(void *ctx, unsigned char *b, int n, int timeout_ms)
{
    _uint32 st = 0, got = 0;
    int live = timeout_ms > 0 && timeout_ms <= 5, urc;
    unsigned quiet_ms;
    (void)ctx;
    if (g_rem_len) {
        int k = (int)g_rem_len < n ? (int)g_rem_len : n;
        memcpy(b, (g_view ? g_view : g_bin) + g_rem_off, k); g_rem_off += k; g_rem_len -= k;
        if (live && !g_rem_len) (void)post_in();
        return k;
    }
    if ((g_gone && !g_in_pending) || post_in()) return -1;
    if (!xw_wait(&g_win, timeout_ms, 1)) return g_gone ? -1 : 0;     /* still pending: keep it */
    g_in_pending = 0;
    quiet_ms = mono_ms() - g_last_in;
    g_last_in = mono_ms();
    {   /* power cut watch: one read of usbPowerMonitor every 10 s, logged only when it changes */
        static unsigned last_pwr;
        if (g_last_in - last_pwr >= 10000u) { last_pwr = g_last_in; aa_usb_power_log(LG, "watch", 1); }
    }
    urc = usbd_urb_status(g_urb_in, &st, &got);
    if ((st & USBD_URB_STATUS_MASK) != USBD_STATUS_CMP) { log_xfer("in", st, got, 16384, urc, quiet_ms); return -1; }
    view_arrived(got);
    if ((int)got > n) { g_rem_off = n; g_rem_len = got - n; got = n; }
    memcpy(b, g_view ? g_view : g_bin, got);
    /* A failed speculative post is retried by the next receive. Always
       deliver the bytes already copied, even across a disconnect. */
    if (live && got && !g_rem_len) (void)post_in();
    return (int)got;
}

/* Is the phone of the dead link still listed, in the configuration it hung in? A replugged one that io-usb
 * noticed is gone or back in another configuration. */
static int still_dead(void)
{
    int i, t, has = 0;
    for (t = 0; t < 10 && !has && g_dead; t++) {
        if (t) usleep(50000);
        pthread_mutex_lock(&g_mx);
        for (i = 0; i < g_ninst; i++)
            if (g_inst[i].path == g_dead_inst.path && g_inst[i].devno == g_dead_inst.devno &&
                g_inst[i].config == g_dead_inst.config)
                has = 1;
        pthread_mutex_unlock(&g_mx);
    }
    if (!has) g_dead = 0;
    return has;
}
/* The phone is listed as an accessory but answers nothing, not even a control transfer, and a USB reset did not bring it
 * back; a stick in its place is dead too until the CIC sleeps (issue 240). Taken as a dead link: the next open restarts
 * io-usb. Once per CIC start. 1 if so. */
static int ghost(const usbd_device_instance_t *in)
{
    if (g_iousb_restarts) { LG("USB the phone still does not answer: the CIC needs a restart"); return 0; }
    LG("USB the phone is listed but does not answer, also after the reset -> io-usb restart");
    pthread_mutex_lock(&g_mx);
    g_dead_inst = *in; g_dead = 1;
    pthread_mutex_unlock(&g_mx);
    return 1;
}
/* The connection kept over a dead link: io-usb restarted if the phone is still stuck, else just closed.
 * usbd_disconnect only once io-usb is gone (it waits for a stuck one, not for a dead one). 0 or -1. */
static int dead_restart(void)
{
    int rc;
    if (!g_dead || !still_dead()) {
        LG("USB link: the phone was reported removed, no io-usb restart");
        usbd_disconnect(g_conn); g_conn = 0; g_ninst = 0; g_dead = 0;
        return 0;
    }
    LG("USB hangs: restarting io-usb");
    ++g_iousb_restarts;
    aa_ehci_log(LG, "before the restart");
    if (aa_iousb_stop(LG) != 0) { LG("USB io-usb not stopped: the CIC needs a restart"); return -1; }
    usbd_disconnect(g_conn); g_conn = 0;
    pthread_mutex_lock(&g_mx); g_ninst = 0; pthread_mutex_unlock(&g_mx);
    g_dead = 0;
    rc = aa_iousb_start(LG);
    aa_ehci_log(LG, rc == 0 ? "after the restart" : "after the failed restart");
    return rc;
}

int aa_usb_open(aa_log_fn lg, aa_status_fn st, int wait_s, aa_transport_t *t)
{
    usbd_funcs_t funcs = {_USBDI_NFUNCS, ins, rem, 0};
    usbd_device_ident_t any = {USBD_CONNECT_WILDCARD, USBD_CONNECT_WILDCARD, USBD_CONNECT_WILDCARD,
                               USBD_CONNECT_WILDCARD, USBD_CONNECT_WILDCARD};
    usbd_connect_parm_t cp;
    usbd_hcd_info_t hi;
    usbd_device_instance_t in;
    int rc, s, switched = 0, start_failed = 0, asked_s = -1, asked_gen = 0, asks = 0;
    LG = lg;
    take_bus();   /* the autoconnect watcher's connection is closed here, never reused */
    if (g_conn && dead_restart() != 0) return AA_USB_NO_POWER;
    memset(&cp, 0, sizeof cp);
    cp.vusb = USB_VERSION; cp.vusbd = USBD_VERSION;
    cp.ident = &any; cp.funcs = &funcs; cp.connect_wait = USBD_CONNECT_WAIT;
    rc = usbd_connect(&cp, &g_conn);
    lg("USB usbd_connect rc=%d (%s)", rc, rc ? strerror(rc) : "ok");
    if (rc) return -1;
    memset(&hi, 0, sizeof hi);
    if (usbd_hcd_info(g_conn, &hi) == 0)
        lg("USB hcd ctrl=%.8s caps=0x%x ndev=%d", hi.controller, (unsigned)hi.capabilities, hi.ndev);
    sleep(1);   /* let existing devices be reported (1 s is enough; was 2) */
    /* Opens /proc/<pid>/as of every process, on the first session of a boot. Not earlier: the plugin starts dspload
     * in the first moments of the session, and one of those starts failed during this walk (car 2026-12-25). */
    aa_iousb_learn();
    for (s = 0; s < wait_s; ++s) {
        if (find_inst(1, &in)) {
            if (!switched && !start_failed && g_aa_unclean) {
                /* Left over from a session that ended without a goodbye: only a USB reset ends it. */
                g_aa_unclean = 0;
                lg("USB phone still in the session that broke -> USB reset");
                st("AA: resetting the phone's USB");
                rc = usbd_attach(g_conn, &in, 0, &g_acc);
                if (rc == 0) { g_reset_tried = 1; aa_usb_reset(); return AA_USB_WAS_RESET; }
                g_acc = 0;
                lg("USB attach for the reset rc=%d", rc);
            }
            if (!switched && !start_failed) {
                /* Already in accessory mode before we switched it: left over from the previous
                   session (Disconnect, or AA stopped on the phone) and the phone's AA is not
                   listening any more. Car test (Pixel 4a): AA starts again only after a new AOA
                   START and a long pause; attaching right away failed until the cable was
                   re-plugged. Once per open. */
                lg("V59 accessory already active -> AOA restart, wait 8 s");
                rc = aoa_switch(&in);
                switched = 1;
                if (rc > 0 || rc == AOA_START_FAILED) { sleep(8); continue; }
                if (g_ctl_silent) {
                    if (g_reset_tried) { if (ghost(&in)) return AA_USB_WAS_RESET; }
                    else {
                        lg("USB the phone does not answer -> USB reset");
                        st("AA: resetting the phone's USB");
                        g_reset_tried = 1;
                        rc = usbd_attach(g_conn, &in, 0, &g_acc);
                        if (rc == 0) { aa_usb_reset(); return AA_USB_WAS_RESET; }
                        g_acc = 0;
                        lg("USB attach for the reset rc=%d", rc);
                    }
                }
            }
            lg("USB accessory present vid=%04x pid=%04x", (unsigned)in.ident.vendor, (unsigned)in.ident.device);
            st("AA: AOA accessory detected");
            sleep(1);
            /* Wireless adapters leave the bus 0.4 to 1.2 s after they appeared and are back as a plain phone 4 to
               5 s later (car 2026-12-24: 3 of 9 connections ended here as "No phone"): keep waiting, and ask again. */
            if (!find_inst(1, &in)) { lg("USB accessory gone before it was opened: waiting for it"); continue; }
            rc = open_accessory(&in);
            if (rc == 0) {
                t->ctx = 0; t->send = t_send; t->recv = t_recv;
                return 0;
            }
            if (rc == -1 && s + 1 < wait_s) { g_acc = 0; lg("USB accessory not attached: waiting for it"); sleep(1); continue; }
            return -3;
        }
        /* Asked once, then back as a plain phone after a bus change (loose cable): ask again. 3 s: the
           normal way to the accessory takes 1 to 2. */
        if ((!switched || (asked_s >= 0 && asks < AOA_ASKS && g_gen != asked_gen && s - asked_s >= 3)) && find_inst(0, &in)) {
            if (switched) lg("USB the phone came back as a phone: AOA asked again");
            st("AA: phone detected, switching to AOA");
            rc = aoa_switch(&in);
            if (rc > 0) { switched = 1; ++asks; g_aa_unclean = 0; asked_s = s; asked_gen = g_gen; }   /* enumerated again: no old session */
            else if (rc == AOA_START_FAILED) {
                if (++start_failed >= AOA_START_TRIES) switched = 1;
                lg("AOA START failed, attempt %d of %d", start_failed, AOA_START_TRIES);
            }
            else if (rc == -2) { lg("USB device is not AOA capable (vid=%04x)", (unsigned)in.ident.vendor); }
        }
        if (s % 10 == 0) {
            char m[64];
            snprintf(m, sizeof m, "AA: connect the phone (%d s)", wait_s - s);
            st(m);
        }
        sleep(1);
    }
    lg("USB no accessory after %d s", wait_s);
    aa_usb_power_log(lg, "no phone", 0);
    if (aa_ehci_log(lg, "no phone")) return AA_USB_NO_POWER;
    return -2;
}

/* V61: USB reset of the attached phone (port reset, the phone enumerates again). Used
 * when the phone is stuck in an old AA session: the AOA restart alone does not end it
 * (car log issue 45: same 18d1:2d00 device, no REMOVE/INSERT, TLS never answered). */
int aa_usb_reset(void)
{
    int rc;
    if (!g_acc || g_dead) return -1;   /* a dead link: usbd_reset_device would wait for io-usb */
    if (g_in_pending && g_pin) { usbd_abort_pipe(g_pin); xw_wait(&g_win, 500, 0); g_in_pending = 0; }
    g_rem_len = 0;
    rc = usbd_reset_device(g_acc);
    if (LG) LG("V61 USB reset of the phone rc=%d", rc);
    return rc;
}

void aa_usb_close(void)
{
    g_rem_len = 0;
    view_close();       /* our own mapping, not io-usb's */
    if (g_dead) {   /* nothing of it is touched (it may wait for a wedged io-usb); the connection stays for
                       the next open, which restarts io-usb or closes it (dead_restart) */
        if (LG) LG("USB close: dead link, pipes and connection left for the io-usb restart");
        g_pin = g_pout = 0; g_acc = 0; g_urb_in = g_urb_out = 0; g_bin = g_bin_mem = g_bout = 0; g_in_pending = 0; g_rem_len = 0;
        release_bus();
        return;
    }
    if (g_in_pending && g_pin) { usbd_abort_pipe(g_pin); xw_wait(&g_win, 500, 0); g_in_pending = 0; }
    if (g_pin) usbd_close_pipe(g_pin);
    if (g_pout) usbd_close_pipe(g_pout);
    if (g_acc) usbd_detach(g_acc);
    if (g_urb_in) usbd_free_urb(g_urb_in);
    if (g_urb_out) usbd_free_urb(g_urb_out);
    if (g_bin_mem) usbd_free(g_bin_mem);
    if (g_bout) usbd_free(g_bout);
    g_pin = g_pout = 0; g_acc = 0; g_urb_in = g_urb_out = 0; g_bin = g_bin_mem = g_bout = 0;
    if (g_conn) usbd_disconnect(g_conn);
    g_conn = 0;
    forget_devices();
    release_bus();
}

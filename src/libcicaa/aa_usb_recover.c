/* Getting the CIC's USB back when it hangs: an EHCI state log, and stopping and starting io-usb.
 * Taken from the CarPlay port (bmw-cic-mmi 91ef794, cpl/src/cic/usb_recover_qnx.c; the authors agreed).
 *
 * Why restart io-usb instead of usbd_reset_device(): when io-usb or the host controller wedges, io-usb stops
 * reporting attach/detach events and usbd_reset_device() blocks waiting on io-usb. Only starting io-usb resets
 * the controller (devu-ehci.so's EHCI_GResetHC at controller init).
 *
 * Nobody restarts io-usb when it exits (starter.cfg process 36, C1A and C13 alike: MaxProcessRestarts 0,
 * OnTerminate IGNORE_ALL). Its other clients are vdev-medialaunch (USB sticks), devb-umass and
 * CicHighEceUsaSecond; whether they reconnect to a new io-usb is unknown (a USB stick may need a CIC restart).
 *
 * A killed io-usb leaves the controllers running and DMA-writing into freed memory (OHCI updates the frame number
 * every ms): bus mastering off before SIGKILL, then a reset of each controller. */
#include "aa_usb_recover.h"

#ifdef __QNXNTO__
#include <devctl.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <process.h>
#include <sched.h>
#include <signal.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/procfs.h>
#include <sys/wait.h>
#include <hw/pci.h>
#include "aap_paths.h"

#define IO_USB      "/sbin/io-usb"        /* starter.cfg of C1A and C13; other CICs keep it elsewhere (errno 2, 2026-12-23) */
#define IO_USB_NAME "/dev/io-usb/io-usb"  /* there = io-usb is up (libusbdi opens it) */
#define HC_VENDOR 0x1131u                 /* Philips ISP1561/1562: two OHCI functions and an EHCI one */
#define PCI_CMD 0x04
#define PCI_BAR0 0x10
#define PCI_CMD_MEM 2u
#define PCI_CMD_MASTER 4u

static const struct hc {
    unsigned device, index;
    const char *name;
} kHc[3] = {{0x1561, 0, "OHCI 0"}, {0x1561, 1, "OHCI 1"}, {0x1562, 0, "EHCI"}};

static void sleep_ms(int ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

/* Where the running io-usb was started from, kept in RAM for a later start (a new libcicaa, io-usb gone by then).
 * procfs gives the path without its leading '/'. */
static void remember_path(const char *p)
{
    char b[256];
    int fd, n;
    if (!p[0] || strlen(p) > sizeof(b) - 3)
        return;
    n = snprintf(b, sizeof(b), "%s%s\n", p[0] == '/' ? "" : "/", p);
    if ((fd = open(AAP_IOUSB_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0644)) >= 0) {
        write(fd, b, (size_t)n);
        close(fd);
    }
}

/* The io-usb to start: the remembered one, else the first of the usual places that exists. "" if none. */
static void io_usb_exe(char *out, size_t n)
{
    static const char *const kTry[] = {IO_USB, "/proc/boot/io-usb", "/usr/sbin/io-usb", "/bin/io-usb", "/usr/bin/io-usb"};
    FILE *f = fopen(AAP_IOUSB_PATH, "r");
    unsigned i;
    out[0] = 0;
    if (f) {
        if (fgets(out, (int)n, f))
            out[strcspn(out, "\r\n")] = 0;
        fclose(f);
        if (out[0] == '/' && access(out, X_OK) == 0)
            return;
    }
    for (i = 0; i < sizeof(kTry) / sizeof(kTry[0]); i++)
        if (access(kTry[i], X_OK) == 0) {
            snprintf(out, n, "%s", kTry[i]);
            return;
        }
    out[0] = 0;
}

/* io-usb's pid, 0 if it does not run, -1 if /proc cannot be read. Only io-usb's own /proc entry is
 * asked (DCMD_PROC_MAPDEBUG_BASE), never HmiMain's threads (pidin on HmiMain resets the CIC). */
static int io_usb_pid(void)
{
    DIR *d = opendir("/proc");
    struct dirent *e;
    int found = 0;
    if (!d)
        return -1;
    while (!found && (e = readdir(d)) != NULL) {
        int pid = atoi(e->d_name), fd;
        char path[40];
        union {
            procfs_debuginfo i;
            char room[1100];
        } u;
        if (pid <= 1)
            continue;
        snprintf(path, sizeof(path), "/proc/%d/as", pid);
        if ((fd = open(path, O_RDONLY)) < 0)
            continue;
        memset(&u, 0, sizeof(u));
        if (devctl(fd, DCMD_PROC_MAPDEBUG_BASE, &u, sizeof(u), NULL) == EOK) {
            const char *s;
            u.room[sizeof(u) - 1] = 0;
            s = strrchr(u.i.path, '/');
            if (!strcmp(s ? s + 1 : u.i.path, "io-usb")) {
                found = pid;
                remember_path(u.i.path);
            }
        }
        close(fd);
    }
    closedir(d);
    return found;
}

/* 1 once pid is gone, 0 after ms. */
static int wait_gone(int pid, int ms)
{
    for (; ms > 0; ms -= 50) {
        if (kill(pid, 0) != 0 && errno == ESRCH)
            return 1;
        sleep_ms(50);
    }
    return 0;
}

/* ---------------- the controllers ---------------- */

struct hc_at {
    unsigned bus, devfunc;
    uint32_t cmd;                        /* command (low half) and status */
    uint32_t bar;
};

static int hc_find(const struct hc *h, struct hc_at *a)
{
    memset(a, 0, sizeof(*a));
    if (pci_find_device(h->device, HC_VENDOR, h->index, &a->bus, &a->devfunc) != PCI_SUCCESS)
        return -1;
    if (pci_read_config32(a->bus, a->devfunc, PCI_CMD, 1, &a->cmd) != PCI_SUCCESS ||
        pci_read_config32(a->bus, a->devfunc, PCI_BAR0, 1, &a->bar) != PCI_SUCCESS)
        return -1;
    return 0;
}

/* Writes the command half only: the status half's bits are cleared by writing 1. */
static int hc_command(const struct hc_at *a, uint32_t cmd)
{
    uint16_t v = (uint16_t)cmd;
    return pci_write_config16(a->bus, a->devfunc, PCI_CMD, 1, &v) == PCI_SUCCESS ? 0 : -1;
}

/* Controller registers. PCI and CPU addresses are 1:1 on the CIC (CpuMemTranslation 0x0). */
static volatile uint32_t *hc_map(const struct hc_at *a)
{
    void *p;
    if (!(a->cmd & PCI_CMD_MEM) || (a->bar & 1) || !(a->bar & ~0xfu) || a->bar == 0xffffffffu)
        return NULL;
    p = mmap_device_memory(NULL, 0x100, PROT_READ | PROT_WRITE | PROT_NOCACHE, 0, a->bar & ~0xfu);
    return p == MAP_FAILED ? NULL : (volatile uint32_t *)p;
}

static void hc_unmap(volatile uint32_t *r)
{
    munmap_device_memory((void *)r, 0x100);
}

static int ohci_ports_log(aa_log_fn lg, const char *when);

int aa_ehci_log(aa_log_fn lg, const char *when)
{
    struct hc_at a;
    volatile uint32_t *r;
    char ports[80] = "";
    int h = pci_attach(0);
    unsigned i, n, op, at = 0;
    int off = 0, powered = 0;            /* EHCI ports read, and those with power */
    if (h == -1) {
        lg("EHCI %s: pci_attach errno %d", when, errno);
        return 0;
    }
    if (hc_find(&kHc[2], &a) != 0) {
        lg("EHCI %s: not found on PCI", when);
    } else if (!(r = hc_map(&a))) {
        lg("EHCI %s: PCI command/status %08x BAR0 %08x, registers not mapped", when, (unsigned)a.cmd, (unsigned)a.bar);
    } else {
        op = (r[0] & 0xff) / 4;          /* CAPLENGTH: where the operational registers start */
        n = r[1] & 0xf;                  /* HCSPARAMS: ports */
        if (op < 4 || op > 0x20 / 4) {
            lg("EHCI %s: PCI command/status %08x, capability register %08x is not an EHCI's", when,
               (unsigned)a.cmd, (unsigned)r[0]);
        } else {
            for (i = 0; i < n && i < 4 && at < sizeof(ports); i++)
                at += (unsigned)snprintf(ports + at, sizeof(ports) - at, " %08x", (unsigned)r[op + 0x11 + i]);
            /* USBSTS 0x1000 halted, 0x10 host system error; PCI status (upper half) 0x2000 master abort,
             * 0x1000 target abort, 0x8000 parity; PORTSC 1 connected, 4 enabled, 0x100 in reset. */
            lg("EHCI %s: PCI command/status %08x, USBCMD %08x USBSTS %08x%s USBINTR %08x FRINDEX %08x, ports%s",
               when, (unsigned)a.cmd, (unsigned)r[op], (unsigned)r[op + 1],
               r[op + 1] & 0x1000 ? " (HALTED)" : "", (unsigned)r[op + 2], (unsigned)r[op + 3], ports);
            for (i = 0; i < n && i < 4; i++) {          /* PORTSC 0x1000 power, 0x10 overcurrent, 0x20 its change */
                uint32_t v = r[op + 0x11 + i];
                off = 1;
                if (v & 0x1000) powered = 1;
                if (!(v & 0x1000) || (v & 0x30))
                    lg("EHCI %s: port %u%s%s%s", when, i, v & 0x1000 ? "" : " no power (or given to OHCI)",
                       v & 0x10 ? " OVERCURRENT" : "", v & 0x20 ? " overcurrent seen" : "");
            }
        }
        hc_unmap(r);
    }
    i = (unsigned)ohci_ports_log(lg, when);
    pci_detach((unsigned)h);
    return off && !powered && i;
}

/* The OHCI root hub ports: power (PPS), overcurrent now (POCI) and seen since the last clear (OCIC).
 * usbPowerMonitor clears an overcurrent and powers the port again every 10 s, so OCIC is often gone by now. */
/* 1 if both were read and no port of them has power. */
static int ohci_ports_log(aa_log_fn lg, const char *when)
{
    struct hc_at a;
    volatile uint32_t *r;
    int i, seen = 0, powered = 0;
    for (i = 0; i < 2; i++) {
        char ports[96] = "";
        unsigned p, n, at = 0;
        if (hc_find(&kHc[i], &a) != 0 || !(r = hc_map(&a)))
            continue;
        n = r[0x48 / 4] & 0xff;          /* HcRhDescriptorA: NDP */
        if (n >= 1 && n <= 15) seen++;
        for (p = 0; p < n && p < 4 && at < sizeof(ports); p++) {
            uint32_t v = r[0x54 / 4 + p];
            if (v & 0x100) powered = 1;
            at += (unsigned)snprintf(ports + at, sizeof(ports) - at, " %08x%s%s%s", (unsigned)v,
                                     v & 0x100 ? "" : "(no power)", v & 0x8 ? "(OVERCURRENT)" : "",
                                     v & 0x80000 ? "(overcurrent seen)" : "");
        }
        lg("OHCI %d %s: ports%s", i, when, ports);
        hc_unmap(r);
    }
    return seen == 2 && !powered;
}

/* Bus mastering of all three off. Then, with io-usb gone, hc_reset_all(). 0 or -1. */
static int hc_master_off(aa_log_fn lg)
{
    struct hc_at a;
    int i, rc = 0;
    for (i = 0; i < 3; i++)
        if (hc_find(&kHc[i], &a) != 0 || hc_command(&a, a.cmd & ~PCI_CMD_MASTER) != 0) {
            lg("USBREC %s: bus mastering not turned off", kHc[i].name);
            rc = -1;
        }
    return rc;
}

/* No more interrupts from the three: once io-usb is gone nobody would answer them. */
static void hc_quiet(void)
{
    struct hc_at a;
    int i;
    for (i = 0; i < 3; i++) {
        volatile uint32_t *r;
        unsigned op;
        if (hc_find(&kHc[i], &a) != 0 || !(r = hc_map(&a)))
            continue;
        if (kHc[i].device != 0x1562)
            r[0x14 / 4] = 0x80000000u;   /* HcInterruptDisable: all */
        else if ((op = (r[0] & 0xff) / 4) >= 4 && op <= 0x20 / 4)
            r[op + 2] = 0;               /* USBINTR */
        hc_unmap(r);
    }
}

/* A reset of each, with bus mastering off: it forgets the old lists. io-usb turns bus mastering on again when it
 * attaches them (PCI_MASTER_ENABLE in its pci_attach_device flags). */
static int hc_reset_all(aa_log_fn lg)
{
    struct hc_at a;
    int i, t, rc = 0;
    for (i = 0; i < 3; i++) {
        volatile uint32_t *r;
        int ok = 0;
        if (hc_find(&kHc[i], &a) == 0 && (r = hc_map(&a)) != NULL) {
            int ehci = kHc[i].device == 0x1562;
            unsigned reg = ehci ? (r[0] & 0xff) / 4 : 0x08 / 4;    /* USBCMD, HcCommandStatus */
            uint32_t bit = ehci ? 2 : 1;                           /* HCRESET, HCR */
            if (ehci)
                r[reg] = r[reg] & ~1u;                             /* Run/Stop off first */
            sleep_ms(5);
            r[reg] = bit;
            for (t = 0; t < 50 && (r[reg] & bit); t++)
                sleep_ms(5);
            ok = !(r[reg] & bit);
            hc_unmap(r);
        }
        if (!ok) {
            lg("USBREC %s: no reset", kHc[i].name);
            rc = -1;
        }
    }
    return rc;
}

/* ---------------- USB power (usbPowerMonitor) ---------------- */

/* CIC usr/bin/usbPowerMonitor, resmgr /dev/usbPowerMonitor. Only its read: POWER_ON / POWER_OFF are never sent. */
#define UPM_NAME       "/dev/usbPowerMonitor"
#define UPM_GET_STATUS 0x40040504

int aa_usb_power_log(aa_log_fn lg, const char *when, int only_change)
{
    static uint32_t last;
    static int have, gone;
    uint32_t v = 0;
    int fd = open(UPM_NAME, O_RDONLY), rc;
    if (fd < 0) {
        if (!only_change || !gone)
            lg("USBPWR %s: " UPM_NAME " errno %d", when, errno);
        gone = 1;
        return 0;
    }
    gone = 0;
    rc = devctl(fd, UPM_GET_STATUS, &v, sizeof(v), NULL);
    close(fd);
    if (rc != EOK) {
        if (!only_change)
            lg("USBPWR %s: status devctl rc %d", when, rc);
        return 0;
    }
    if (only_change && have && v == last)
        return 0;
    lg("USBPWR %s: power status 0x%08x%s", when, (unsigned)v, have && v != last ? " (changed)" : "");
    have = 1;
    last = v;
    return 1;
}

/* ---------------- io-usb ---------------- */

unsigned long long aa_iousb_cpu(int start)
{
    static int pid;
    char path[40];
    procfs_info in;
    int fd, ok;
    if (start)
        pid = io_usb_pid();
    if (pid <= 0)
        return 0;
    snprintf(path, sizeof(path), "/proc/%d/as", pid);
    if ((fd = open(path, O_RDONLY)) < 0)
        return 0;
    memset(&in, 0, sizeof(in));
    ok = devctl(fd, DCMD_PROC_INFO, &in, sizeof(in), NULL) == EOK;
    close(fd);
    return ok ? in.utime + in.stime : 0;
}

void aa_iousb_learn(void)
{
    if (access(AAP_IOUSB_PATH, F_OK) != 0)
        (void)io_usb_pid();
}

int aa_iousb_stop(aa_log_fn lg)
{
    static int killed;                   /* the io-usb that got SIGKILL and was not gone in time */
    int pid, h, rc = 0;
    /* While it is still ending, nothing is touched: no reset, and no second io-usb beside it. Asked by its pid, as
     * io_usb_pid() may no longer see a dying process. */
    if (killed && !wait_gone(killed, 50)) {
        lg("USBREC io-usb (pid %d) is still ending: restart the CIC", killed);
        return -1;
    }
    killed = 0;
    pid = io_usb_pid();
    if (pid < 0) {
        lg("USBREC cannot look for io-usb: /proc errno %d", errno);
        return -1;
    }
    if (pid == 0)
        lg("USBREC io-usb does not run: its controllers are reset");
    /* What each of its threads waits for (logs on only): pidin of io-usb alone, never of HmiMain. */
    if (pid > 0 && access(AAP_LOGS_ON, F_OK) == 0) {
        char cmd[160];
        int st, sh;
        snprintf(cmd, sizeof(cmd), "on -p 9 pidin -p %d >> " AAP_LOGDIR "/pidin_iousb.txt 2>&1", pid);
        sh = spawnl(P_NOWAIT, "/bin/ksh", "ksh", "-c", cmd, NULL);
        for (h = 0; sh > 0 && h < 40 && waitpid(sh, &st, WNOHANG) == 0; h++)
            sleep_ms(50);
    }
    if ((h = pci_attach(0)) == -1) {
        lg("USBREC pci_attach errno %d: io-usb is left as it is", errno);
        return -1;
    }
    /* No SIGTERM (CarPlay port, bmw-cic-mmi 0c9c3b1): its handler unmaps the controllers' registers while the
     * port thread goes on polling them; that thread faults and the process lingers (tester log 2026-12-23:
     * "did not end in 4 s", then not even SIGKILL). Bus mastering and interrupts off, then SIGKILL.
     * Mastering is never turned back on here: a SIGKILL that has not finished stays pending, and once the process
     * does end, its memory is freed while OHCI would still write the frame number into it. USB hung already: it
     * stays off until the CIC restarts. */
    if (hc_master_off(lg) != 0) {
        rc = -1;                         /* a controller could go on writing: leave things as they are */
    } else if (pid > 0) {
        hc_quiet();
        if (kill(pid, SIGKILL) != 0 && errno != ESRCH) {
            lg("USBREC SIGKILL to io-usb (pid %d): errno %d", pid, errno);
            rc = -1;
        } else if (!wait_gone(pid, 3000)) {
            lg("USBREC io-usb (pid %d) does not go away: its controllers stay off, restart the CIC", pid);
            killed = pid;
            rc = -1;
        }
    }
    if (rc == 0) {
        rc = hc_reset_all(lg);
        if (rc == 0)
            lg("USBREC io-usb gone, controllers reset");
    }
    pci_detach((unsigned)h);
    return rc;
}

int aa_iousb_start(aa_log_fn lg)
{
    /* starter.cfg process 36 (C1A HIGH_ECE_USA and C13 identical): Prio 10. */
    static char exe[256];
    static char *argv[] = {exe, "-dohci", "pindex=0,dis_sf,pindex=1,dis_sf", "-dehci", "pindex=0", NULL};
    static char *const envp[] = {"PATH=/proc/boot:/bin:/usr/bin:/sbin:/usr/sbin",
                                 "LD_LIBRARY_PATH=/proc/boot:/lib:/usr/lib:/lib/dll", NULL};
    struct inheritance in;
    int fds[3], null, pid, t;
    io_usb_exe(exe, sizeof(exe));
    if (!exe[0]) {
        lg("USBREC io-usb not found (" IO_USB ", /proc/boot, /usr/sbin, /bin, /usr/bin): not started");
        return -1;
    }
    for (t = 0; access(IO_USB_NAME, F_OK) == 0; t++) {     /* the old one's name: a second io-usb refuses to start */
        if (t == 20) {
            lg("USBREC " IO_USB_NAME " is still there: io-usb not started");
            return -1;
        }
        sleep_ms(100);
    }
    if ((null = open("/dev/null", O_RDWR)) < 0) {
        lg("USBREC /dev/null errno %d: io-usb not started", errno);
        return -1;
    }
    fds[0] = fds[1] = fds[2] = null;     /* none of HmiMain's files */
    memset(&in, 0, sizeof(in));
    in.flags = SPAWN_EXPLICIT_SCHED | SPAWN_SETSID | SPAWN_SETSIGMASK | SPAWN_SETSIGDEF | SPAWN_NOZOMBIE;
    in.policy = SCHED_RR;
    in.param.sched_priority = 10;
    sigemptyset(&in.sigmask);
    sigfillset(&in.sigdefault);
    pid = spawn(exe, 3, fds, &in, argv, envp);
    if (pid == -1) {
        lg("USBREC spawn %s: errno %d", exe, errno);
        close(null);
        return -1;
    }
    close(null);
    for (t = 0; t < 80; t++) {
        if (access(IO_USB_NAME, F_OK) == 0) {
            lg("USBREC io-usb started (pid %d), up after %d ms", pid, t * 100);
            return 0;
        }
        sleep_ms(100);
    }
    lg("USBREC io-usb (pid %d) did not come up in 8 s", pid);
    return -1;
}

#else /* host tests */
int aa_ehci_log(aa_log_fn lg, const char *when) { (void)lg; (void)when; return 0; }
int aa_usb_power_log(aa_log_fn lg, const char *when, int only_change) { (void)lg; (void)when; (void)only_change; return 0; }
void aa_iousb_learn(void) {}
unsigned long long aa_iousb_cpu(int start) { (void)start; return 0; }
int aa_iousb_stop(aa_log_fn lg) { lg("USBREC not the CIC: no io-usb"); return -1; }
int aa_iousb_start(aa_log_fn lg) { (void)lg; return -1; }
#endif

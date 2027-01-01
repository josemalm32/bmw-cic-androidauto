"""aa_iousb_stop with mock controllers and a mock io-usb: an io-usb that does not end after SIGKILL keeps its
controllers off and nothing is reset or started over it until it is gone."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
source = (root / "src/libcicaa/aa_usb_recover.c").read_text(encoding="utf-8")


def cut(start, end):
    a = source.index(start)
    return source[a:source.index(end, a)]


code = r"""
#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include "aap_paths.h"
typedef void (*aa_log_fn)(const char *, ...);
#define PCI_SUCCESS 0
#define PROT_NOCACHE 0
#define P_NOWAIT 1

/* the three controllers: PCI command/status and registers */
static uint32_t cfg[3], regs[3][64];
static int attaches, writes, resets[3];
/* the io-usb process: pid 77 */
static int alive, lingers, eperm, seen_pid, sigkills, logs_on, pidins;
static char logged[2048];

static void lg(const char *f, ...)
{
    va_list v;
    size_t at = strlen(logged);
    va_start(v, f);
    vsnprintf(logged + at, sizeof(logged) - at - 1, f, v);
    va_end(v);
    strcat(logged, "\n");
}
static int pci_attach(unsigned flags) { (void)flags; ++attaches; return 1; }
static int pci_detach(unsigned h) { (void)h; return PCI_SUCCESS; }
static int pci_find_device(unsigned dev, unsigned vendor, unsigned index, unsigned *bus, unsigned *devfunc)
{
    (void)vendor;
    *bus = 0;
    *devfunc = dev == 0x1562 ? 2 : index;
    return PCI_SUCCESS;
}
static int pci_read_config32(unsigned bus, unsigned devfunc, unsigned reg, unsigned n, uint32_t *v)
{
    (void)bus; (void)n;
    *v = reg == 0x04 ? cfg[devfunc] : 0x1000u * (devfunc + 1);
    return PCI_SUCCESS;
}
static int pci_write_config16(unsigned bus, unsigned devfunc, unsigned reg, unsigned n, uint16_t *v)
{
    (void)bus; (void)n;
    if (reg == 0x04)
        cfg[devfunc] = (cfg[devfunc] & 0xffff0000u) | *v;
    ++writes;
    return PCI_SUCCESS;
}
static void *mmap_device_memory(void *a, size_t len, int prot, int flags, uint64_t phys)
{
    (void)a; (void)len; (void)prot; (void)flags;
    return regs[phys / 0x1000 - 1];
}
static int munmap_device_memory(void *a, size_t len) { (void)a; (void)len; return 0; }
/* a controller reset ends by itself: HCR (OHCI, HcCommandStatus), HCRESET (EHCI, USBCMD) */
static void sleep_ms(int ms)
{
    int i;
    (void)ms;
    for (i = 0; i < 3; i++) {
        uint32_t *r = i < 2 ? &regs[i][0x08 / 4] : &regs[2][8];
        uint32_t bit = i < 2 ? 1 : 2;
        if (*r & bit) {
            ++resets[i];
            *r &= ~bit;
        }
    }
}
static int mock_kill(int pid, int sig)
{
    if (pid != 77 || !alive) { errno = ESRCH; return -1; }
    if (sig == SIGKILL) {
        ++sigkills;
        if (eperm) { errno = EPERM; return -1; }
        if (!lingers) alive = 0;
    }
    return 0;
}
static int io_usb_pid(void) { return seen_pid; }
static int mock_access(const char *p, int mode) { (void)p; (void)mode; return logs_on ? 0 : -1; }
static int mock_spawnl(void) { ++pidins; return 500; }
#define kill(p, s) mock_kill(p, s)
#define access(p, m) mock_access(p, m)
#define spawnl(...) mock_spawnl()
#define waitpid(p, s, o) (p)
""" + cut("#define IO_USB ", "static void sleep_ms(") \
    + cut("/* 1 once pid is gone, 0 after ms. */", "/* ---------------- the controllers") \
    + cut("struct hc_at {", "static int ohci_ports_log(aa_log_fn lg, const char *when);") \
    + cut("static int hc_master_off(", "/* ---------------- USB power") \
    + cut("int aa_iousb_stop(aa_log_fn lg)\n{", "int aa_iousb_start(aa_log_fn lg)\n{") + r"""
static int bad;
#define CHECK(c) do { if (!(c)) { printf("line %d: not true: %s\n", __LINE__, #c); ++bad; } } while (0)

static void counters(void)
{
    attaches = writes = sigkills = pidins = 0;
    memset(resets, 0, sizeof(resets));
    logged[0] = 0;
}
/* io-usb running, its controllers at work */
static void running(void)
{
    int i;
    memset(regs, 0, sizeof(regs));
    regs[2][0] = 0x20;                       /* CAPLENGTH: USBCMD at word 8 */
    regs[2][8] = 1;                          /* Run/Stop */
    for (i = 0; i < 3; i++)
        cfg[i] = 0x02900000u | PCI_CMD_MEM | PCI_CMD_MASTER;
    alive = 1; lingers = eperm = 0; seen_pid = 77;
    counters();
}
static int masters(void) { int i, n = 0; for (i = 0; i < 3; i++) n += !!(cfg[i] & PCI_CMD_MASTER); return n; }
static int reset_count(void) { return resets[0] + resets[1] + resets[2]; }
static int all_reset(void) { return resets[0] == 1 && resets[1] == 1 && resets[2] == 1; }

/* called again while the killed io-usb has not ended: nothing at all is touched */
static void again_while_ending(int pid_answer)
{
    uint32_t before[3][64];
    uint32_t cfg_before[3];
    memcpy(before, regs, sizeof(regs));
    memcpy(cfg_before, cfg, sizeof(cfg));
    counters();
    seen_pid = pid_answer;
    CHECK(aa_iousb_stop(lg) == -1);
    CHECK(sigkills == 0);
    CHECK(pidins == 0);
    CHECK(attaches == 0);
    CHECK(writes == 0);
    CHECK(reset_count() == 0);
    CHECK(!memcmp(before, regs, sizeof(regs)));
    CHECK(!memcmp(cfg_before, cfg, sizeof(cfg)));
    CHECK(strstr(logged, "is still ending: restart the CIC") != NULL);
}

int main(void)
{
    /* SIGKILL accepted, the process not gone in time: its DMA memory can be freed at any moment */
    running(); lingers = 1; logs_on = 1;
    CHECK(aa_iousb_stop(lg) == -1);
    CHECK(sigkills == 1);
    CHECK(pidins == 1);
    CHECK(masters() == 0);
    CHECK(reset_count() == 0);
    CHECK(strstr(logged, "its controllers stay off, restart the CIC") != NULL);

    again_while_ending(77);
    again_while_ending(0);                   /* a dying process read as "does not run" */
    logs_on = 0;

    /* gone at last: reset as for an io-usb that does not run */
    counters(); alive = 0; seen_pid = 0;
    CHECK(aa_iousb_stop(lg) == 0);
    CHECK(sigkills == 0);
    CHECK(all_reset());
    CHECK(masters() == 0);

    running(); eperm = 1;                    /* SIGKILL refused: off, no reset */
    CHECK(aa_iousb_stop(lg) == -1);
    CHECK(sigkills == 1);
    CHECK(masters() == 0);
    CHECK(reset_count() == 0);
    eperm = 0; counters();                   /* nothing was killed: tried again */
    CHECK(aa_iousb_stop(lg) == 0);
    CHECK(sigkills == 1);

    running();                               /* ends in time */
    CHECK(aa_iousb_stop(lg) == 0);
    CHECK(sigkills == 1);
    CHECK(all_reset());
    CHECK(masters() == 0);

    running(); alive = 0; seen_pid = 0;      /* does not run */
    CHECK(aa_iousb_stop(lg) == 0);
    CHECK(sigkills == 0);
    CHECK(all_reset());
    CHECK(masters() == 0);

    if (bad)
        printf("%d checks failed\n", bad);
    return bad != 0;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "recover.exe"
    subprocess.run(["gcc", "-std=gnu99", "-I", str(root / "src/common"), "-x", "c", "-", "-o", str(exe)],
                   input=code.encode(), check=True)
    subprocess.run([str(exe)], check=True)
print("PASS USB recovery: controllers stay off and untouched until a killed io-usb is gone, reset otherwise")

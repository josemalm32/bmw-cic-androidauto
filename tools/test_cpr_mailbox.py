"""cicaalive's mailbox page: a named object that outlives the process, anonymous memory only without it."""
from pathlib import Path
import subprocess
import tempfile

src = (Path(__file__).resolve().parents[1] / "src/cicaalive/cpr.inc").read_text(encoding="utf-8")
body = src[src.index("static int cpr_mailbox(void)"):src.index("/* new stream session")]
code = r"""
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef long long off64;
#define off64_t off64
#define O_RDWR 2
#define O_CREAT 0x100
#define PROT_READ 1
#define PROT_WRITE 2
#define PROT_NOCACHE 4
#define MAP_SHARED 1
#define MAP_PHYS 16
#define MAP_ANON 32
#define MAP_FAILED ((void *)-1)
#define NOFD (-1)
static struct { volatile uint32_t *mbx; uint32_t bus; } cpr;
static uint32_t page[2][1024];
static int open_ok, size_ok, map_ok, named_phys, anon_ok, opens, closes, unmaps, anon_maps, logs;
static void lg(const char *f, ...) { (void)f; ++logs; }
static int shm_open(const char *n, int f, int m) {
    assert(!strcmp(n, "/aap_mbx") && f == (O_RDWR | O_CREAT) && m == 0600); ++opens; return open_ok ? 5 : -1;
}
static int ftruncate(int fd, long n) { assert(fd == 5 && n == 4096); return size_ok ? 0 : -1; }
static int close(int fd) { assert(fd == 5); ++closes; return 0; }
static void *mmap(void *a, size_t n, int p, int f, int fd, long o) {
    assert(!a && n == 4096 && p == 7 && !o);
    if (fd == 5) { assert(f == MAP_SHARED); return map_ok ? (void *)page[0] : MAP_FAILED; }
    assert(fd == NOFD && f == (MAP_PHYS | MAP_ANON | MAP_SHARED)); ++anon_maps;
    return anon_ok ? (void *)page[1] : MAP_FAILED;
}
static int munmap(void *p, size_t n) { assert(p == page[0] && n == 4096); ++unmaps; return 0; }
static int mem_offset64(const void *p, int fd, size_t n, off64_t *o, size_t *c) {
    assert(fd == NOFD && n == 4096); *c = 4096;
    if (p == page[0]) { *o = named_phys ? 0x56f45000LL : 0x7ffff000LL; return 0; }
    *o = 0x51000000LL; return 0;
}
""" + body + r"""
static int run(int o, int s, int m, int ph, int an) {
    memset(page, 0x55, sizeof page); cpr.mbx = 0; cpr.bus = 0;
    opens = closes = unmaps = anon_maps = 0; open_ok = o; size_ok = s; map_ok = m; named_phys = ph; anon_ok = an;
    return cpr_mailbox();
}
int main(void) {
    int i;
    assert(!run(1, 1, 1, 1, 1) && cpr.bus == 0x56f45000 && (void *)cpr.mbx == page[0] && !anon_maps && closes == 1);
    for (i = 0; i < 1024; i++) assert(!page[0][i]);
    assert(!cpr_mailbox() && opens == 1);                               /* once a process */
    assert(!run(0, 1, 1, 1, 1) && (void *)cpr.mbx == page[1] && !closes);
    assert(!run(1, 0, 1, 1, 1) && (void *)cpr.mbx == page[1] && closes == 1);
    assert(!run(1, 1, 0, 1, 1) && (void *)cpr.mbx == page[1] && !unmaps);
    assert(!run(1, 1, 1, 0, 1) && (void *)cpr.mbx == page[1] && unmaps == 1 && cpr.bus == 0x51000000);
    assert(run(0, 1, 1, 1, 0) == -1 && !cpr.mbx);
    puts("PASS mailbox page: named, kept, anonymous as the way out");
    return 0;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "mailbox.exe"
    subprocess.run(["gcc", "-std=gnu99", "-Wall", "-x", "c", "-", "-o", str(exe)], input=code.encode(), check=True)
    subprocess.run([str(exe)], check=True)

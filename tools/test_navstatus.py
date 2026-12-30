"""AA Navigation Status: the production parser and setting of aa_core.c with good, partial and damaged messages."""
from pathlib import Path
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
src = (root / "src/libcicaa/aa_core.c").read_text(encoding="utf-8")
audio = (root / "src/libcicaa/aa_audio.h").read_text(encoding="utf-8")
def cut(s, a, b):
    i = s.index(a)
    return s[i:s.index(b, i)]
assert src.count("    if (ch == CH_NAV && g_nav_on) { nav_dispatch(a, id, b, n); return 0; }\n") == 1
assert re.search(r"^for N in .*\bnavstatus\b.*; do$", (root / "installer/copie_scr.plain.sh").read_text(encoding="utf-8"), re.M)
code = r"""
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
typedef struct { void (*lg)(const char*, ...); } aa_t;
static const char *file; static char line[256]; static int bad, raw;
static int read_small(const char *path, char *b, int size)
{ (void)path; if (!file) return 0; strncpy(b, file, size - 1); b[size - 1] = 0; return (int)strlen(b); }
static void lg(const char *m, ...) { va_list v; va_start(v, m); vsnprintf(line, sizeof line, m, v); va_end(v); }
static void hexline(aa_t *a, const char *t, const unsigned char *p, size_t n)
{ (void)a; (void)p; (void)n; if (strstr(t, "malformed")) ++bad; else ++raw; }
#define AAP_NAVSTATUS_TXT "navstatus.txt"
""" + cut(audio, "static int audio_var(", "/* v17 BT1") + cut(src, "#define CH_NAV 8", "/* driver.txt:") \
    + cut(src, "static int nav_road(", "static int dispatch(aa_t *a") + r"""
#define RX(id, s) nav_dispatch(&a, id, (const unsigned char*)s, sizeof s - 1)
int main(void)
{
    aa_t a = {lg}; unsigned char big[103]; size_t i;
    static const unsigned char turn[] = "\x0a\x06" "Gedi\x01o" "\x10\x02\x18\x04\x22\x03" "PNG" "\x28\x02\x30\x5a";
    assert(CH_NAV == 8 && !g_nav_on);
    file = 0; assert(!nav_wanted());
    file = "off"; assert(!nav_wanted());
    file = " \r\nON\n"; assert(nav_wanted());
    RX(0x8003, "\x08\x01"); assert(!strcmp(line, "AA nav status=1"));
    nav_dispatch(&a, 0x8004, turn, sizeof turn - 1);
    assert(!strcmp(line, "AA nav turn event=4 side=2 exit=2 road=Gedi o") && raw == 1);
    RX(0x8005, "\x08\xfa\x01\x10\x14\x18\x90\xa1\x0f\x20\x01");
    assert(!strcmp(line, "AA nav distance=250 m (20 s) display=250.000 unit=1") && !bad);
    /* missing fields are 0, nothing is left from the turn before */
    RX(0x8004, "\x18\x03"); assert(!strcmp(line, "AA nav turn event=3 side=0 exit=0 road="));
    RX(0x8004, ""); assert(!strcmp(line, "AA nav turn event=0 side=0 exit=0 road=") && !bad);
    /* a long street name is cut to the buffer */
    big[0] = 0x0a; big[1] = 100; memset(big + 2, 'x', 100);
    nav_dispatch(&a, 0x8004, big, 102); assert(strlen(strstr(line, "road=")) == 5 + 63 && !bad);
    /* every truncation of a turn and of a distance: no crash, no read past the end */
    for (i = 0; i < sizeof turn - 1; ++i) { unsigned char c[sizeof turn]; memcpy(c, turn, i); nav_dispatch(&a, 0x8004, c, i); }
    assert(bad > 0);
    bad = 0; line[0] = 0;
    RX(0x8004, "\x0a\xff\xff\xff\xff\x0f" "x"); RX(0x8005, "\x08"); RX(0x8003, "\x0a\x01x"); assert(bad == 3 && !line[0]);
    raw = 0; RX(0x8001, "\x08\x01"); assert(raw == 1 && bad == 3 && !line[0]);
    puts("PASS navigation status: setting, turn, distance, missing fields, long street, damaged messages");
    return 0;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    c = Path(tmp) / "t.c"; exe = Path(tmp) / "t"
    c.write_text(code)
    subprocess.run(["gcc", "-O1", "-g", "-Wall", "-Wextra", "-Werror", str(c), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)

"""Host tests for AA NavigationStatus (aa_nav.h / aa_hud.h) and HUD_Terminal (hud_send.h)."""
from pathlib import Path
import re
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]

C_TEST = r"""
#include <assert.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define AAP_DIR "/tmp"
#define AAP_LOGDIR "/nonexistent_logdir"
#define AAP_NAV_TXT "/tmp/test_nav_absent.txt"
#define AAP_HUD_TXT "/tmp/test_hud_absent.txt"

typedef struct { unsigned char b[2048]; size_t n; } pb_t;
static void pb_var(pb_t *p, unsigned long v) {
    do { unsigned char c = v & 0x7f; v >>= 7; p->b[p->n++] = c | (v ? 0x80 : 0); } while (v);
}
static void pb_u(pb_t *p, int f, unsigned long v) { pb_var(p, (unsigned long)f << 3); pb_var(p, v); }
static void pb_bytes(pb_t *p, int f, const void *d, size_t n) {
    pb_var(p, ((unsigned long)f << 3) | 2); pb_var(p, n);
    memcpy(p->b + p->n, d, n); p->n += n;
}
static void pb_msg(pb_t *p, int f, const pb_t *m) { pb_bytes(p, f, m->b, m->n); }

static char g_last_log[1024];
static void test_lg(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_last_log, sizeof g_last_log, fmt, ap);
    va_end(ap);
}

typedef struct { void (*lg)(const char *fmt, ...); } aa_t;
static unsigned long long g_now_us = 1000000ULL;
static unsigned long long mono_us(void) { return g_now_us; }
static volatile int g_proj = 1;
static const char *g_nav_cfg_str = "", *g_hud_cfg_str = "";
static int read_small(const char *path, char *b, int size) {
    const char *src = !strcmp(path, AAP_NAV_TXT) ? g_nav_cfg_str :
                      !strcmp(path, AAP_HUD_TXT) ? g_hud_cfg_str : "";
    int n = (int)strlen(src);
    if (n >= size) n = size - 1;
    memcpy(b, src, (size_t)n);
    b[n] = 0;
    return n;
}

#include "aa_nav.h"
#include "aa_hud.h"

int main(void) {
    aa_t aa;
    pb_t sd, msg;
    hud_frame_t f;
    int v[4];
    char dist[12], unit[4];
    aa.lg = test_lg;

    /* 1. Config parsing + Service Discovery: disabled -> 0 bytes; enabled -> channel 8 ENUM 500ms */
    g_nav_cfg_str = ""; g_hud_cfg_str = "";
    nav_cfg(&aa); hud_cfg(&aa);
    assert(g_nav_on == 0 && g_hud == HUD_OFF);
    memset(&sd, 0, sizeof sd);
    nav_discovery(&sd);
    assert(sd.n == 0);

    g_nav_cfg_str = "on img ms=750 w=128 h=128";
    nav_cfg(&aa);
    assert(g_nav_on == 1 && g_nav_img == 1 && g_nav_ms == 750 && g_nav_w == 128 && g_nav_h == 128);

    g_nav_cfg_str = ""; g_hud_cfg_str = "on send bg gap=500";
    nav_cfg(&aa); hud_cfg(&aa);
    assert(g_hud == HUD_ON && g_hud_send == 1 && g_hud_fgany == 1 && g_hud_gap == 500 && g_nav_on == 1);
    nav_discovery(&sd);
    assert(sd.n > 0);
    assert(nav_ok(sd.b, sd.b + sd.n) == 1);

    /* 2. Privacy-safe nav_dump: street names must never appear verbatim in logs */
    memset(&msg, 0, sizeof msg);
    pb_bytes(&msg, 1, "Secret Home St", 14);
    pb_u(&msg, 2, 1); /* LEFT */
    pb_u(&msg, 3, 4); /* TURN */
    nav_dispatch(&aa, 0x8004, msg.b, msg.n);
    assert(strstr(g_last_log, "Secret") == NULL);
    assert(strstr(g_last_log, "1=str[14]") != NULL);

    /* 3. Maneuver mapping */
    hud_map_turn(&f, 1, 4, 0, 0);
    assert(f.icon == HI_TURN && f.left == 1);
    hud_map_turn(&f, 2, 4, 0, 0);
    assert(f.icon == HI_TURN && f.left == 0);
    hud_map_turn(&f, 2, 11, 2, 270);
    assert(f.icon == HI_ROUND && f.left == 0 && f.exitno == 2 && f.angle == 270);
    hud_map_turn(&f, 3, 14, 0, 90); /* contradictory straight + angle 90 */
    assert(f.icon == HI_NONE);
    hud_map_turn(&f, 3, 19, 0, 0);
    assert(f.icon == HI_DEST);
    hud_map_turn(&f, 3, 1, 0, 0);
    assert(f.icon == HI_START);

    /* 4. Distance mapping (including Waze 1.9 km with unit 2) */
    hud_map_dist(&f, 250000, 1);
    assert(!strcmp(f.dist, "250") && !strcmp(f.unit, "m"));
    hud_map_dist(&f, 1900, 2);
    assert(!strcmp(f.dist, "1.9") && !strcmp(f.unit, "km"));
    hud_map_dist(&f, 12000, 2);
    assert(!strcmp(f.dist, "12") && !strcmp(f.unit, "km"));
    hud_map_dist(&f, 1500, 5);
    assert(!strcmp(f.dist, "1.5") && !strcmp(f.unit, "mi"));
    hud_map_dist(&f, 500000, 9); /* invalid unit */
    assert(f.dist[0] == 0 && f.unit[0] == 0);

    /* 5. Turn + distance pairing, staleness, status stop, foreground gating */
    g_hud = HUD_ON; g_hud_send = 1; g_hud_fgany = 0; g_hud_navst = -1; g_hf_have = 0; g_hf_visible = 0;
    g_proj = 1; g_now_us = 2000000ULL;

    /* Turn alone must NOT publish without its paired distance */
    memset(&msg, 0, sizeof msg);
    pb_u(&msg, 2, 1); pb_u(&msg, 3, 4); /* left turn */
    hud_nav(&aa, 0x8004, msg.b, msg.n);
    assert(cicaa_hud(v, dist, unit) == 0);

    /* Distance completes the pair */
    memset(&msg, 0, sizeof msg);
    pb_u(&msg, 3, 300000); pb_u(&msg, 4, 1); /* 300 m */
    hud_nav(&aa, 0x8005, msg.b, msg.n);
    assert(cicaa_hud(v, dist, unit) == 1);
    assert(v[0] == HI_TURN && v[1] == 1 && !strcmp(dist, "300") && !strcmp(unit, "m"));

    /* Staleness after 10 s */
    g_now_us += HUD_STALE_US + 1;
    assert(cicaa_hud(v, dist, unit) == 0);

    /* Fresh distance restores it; leaving foreground clears it */
    hud_nav(&aa, 0x8005, msg.b, msg.n);
    assert(cicaa_hud(v, dist, unit) == 1);
    g_proj = 0;
    hud_tick(&aa);
    assert(cicaa_hud(v, dist, unit) == 0);

    /* Back in foreground + STATUS=INACTIVE clears it */
    g_proj = 1;
    hud_nav(&aa, 0x8005, msg.b, msg.n);
    assert(cicaa_hud(v, dist, unit) == 1);
    memset(&msg, 0, sizeof msg);
    pb_u(&msg, 1, 2); /* INACTIVE */
    hud_nav(&aa, 0x8003, msg.b, msg.n);
    assert(cicaa_hud(v, dist, unit) == 0);

    hud_end(&aa);
    return 0;
}
"""

CPP_TEST = r"""
#include <cassert>
#include <cstring>
#include "hud_send.h"

static void check_all_icons(const HudAreas& ar) {
    const int icons[] = {HP_STRAIGHT, HP_SLIGHT, HP_TURN, HP_SHARP, HP_UTURN, HP_ROUND, HP_DEST, HP_START};
    const int angles[] = {0, 90, 180, 270};
    for (unsigned i = 0; i < sizeof(icons) / sizeof(icons[0]); ++i) {
        for (int left = 0; left <= 1; ++left) {
            for (unsigned a = 0; a < (icons[i] == HP_ROUND ? 4u : 1u); ++a) {
                HudQ q;
                HudState s;
                HudFrame f;
                std::memset(&s, 0, sizeof s);
                std::memset(&f, 0, sizeof f);
                f.icon = icons[i];
                f.left = left;
                f.angle = icons[i] == HP_ROUND ? angles[a] : 0;
                f.exitno = icons[i] == HP_ROUND ? 2 : 0;
                std::strcpy(f.dist, "150");
                std::strcpy(f.unit, "m");
                hud_update(&q, &s, &ar, &f);
                assert(q.bad == 0);
                assert(q.n > 0 && q.n <= HUD_QMAX);
                assert(s.shown == 1);
                for (int k = 0; k < q.n; ++k) {
                    assert(hud_ours(0x82, q.c[k].fkt, 6) == 1);
                    if (q.c[k].fkt == 0x21d) {
                        int npts = q.c[k].d[5];
                        assert(npts == 3 || npts == 4);
                        for (int p = 0; p < npts; ++p) {
                            int x = (q.c[k].d[6 + p * 4] << 8) | q.c[k].d[7 + p * 4];
                            int y = (q.c[k].d[8 + p * 4] << 8) | q.c[k].d[9 + p * 4];
                            assert(x >= HUD_MID - HUD_HALF && x <= HUD_MID + HUD_HALF);
                            assert(y >= HUD_MID - HUD_HALF && y <= HUD_MID + HUD_HALF);
                        }
                    }
                }
            }
        }
    }
}

int main() {
    /* 1. hud.txt mode & areas parser */
    assert(hud_parse_mode(0) == HM_OFF);
    assert(hud_parse_mode("off") == HM_OFF);
    assert(hud_parse_mode("on") == HM_OFF);
    assert(hud_parse_mode("test look") == HM_TEST_LOOK);
    assert(hud_parse_mode("test send") == HM_TEST_SEND);
    assert(hud_parse_mode("on send") == HM_ON_SEND);
    assert(hud_parse_mode("on send bg") == HM_ON_SEND_BG);
    assert(hud_parse_mode("on send fg=any") == HM_ON_SEND_BG);

    HudAreas parsed_ar;
    assert(hud_parse_areas("on send", &parsed_ar) == 0);
    assert(parsed_ar.frame == 1 && parsed_ar.road == 2 && parsed_ar.dist == 3 && parsed_ar.a == 4 && parsed_ar.b == 5);
    assert(hud_parse_areas("on send", &parsed_ar, &kHudProfiles[0].def_ar) == 0);
    assert(parsed_ar.frame == 1 && parsed_ar.road == 2 && parsed_ar.dist == 3 && parsed_ar.a == 5 && parsed_ar.b == 6);
    assert(hud_parse_areas("on send areas=1,6,7,8,9", &parsed_ar, &kHudProfiles[0].def_ar) == 1);
    assert(parsed_ar.frame == 1 && parsed_ar.road == 6 && parsed_ar.dist == 7 && parsed_ar.a == 8 && parsed_ar.b == 9);
    assert(hud_parse_areas("on send areas=bad", &parsed_ar) == 0);
    assert(parsed_ar.frame == 1 && parsed_ar.road == 2 && parsed_ar.dist == 3 && parsed_ar.a == 4 && parsed_ar.b == 5);
    assert(kHudProfiles[0].wait_ack == 0 && kHudProfiles[1].wait_ack == 1);
    HudBox parsed_box;
    assert(hud_parse_box("on send", &parsed_box, &kHudProfiles[0].def_box) == 0);
    assert(parsed_box.cx == 63 && parsed_box.cy == 16 && parsed_box.half == 16);
    assert(hud_parse_box("on send box=42,38,24", &parsed_box, &kHudProfiles[0].def_box) == 1);
    assert(parsed_box.cx == 42 && parsed_box.cy == 38 && parsed_box.half == 24);
    assert(hud_parse_box("on send box=bad", &parsed_box) == 0);
    assert(parsed_box.cx == 63 && parsed_box.cy == 63 && parsed_box.half == 31);

    /* 2. Gateway filter & 12-byte MTP wire header */
    assert(hud_ours(0x82, 0x204, 6) == 1);
    assert(hud_ours(0x82, 0x21d, 6) == 1);
    assert(hud_ours(0x82, 0xc01, 6) == 0);
    assert(hud_ours(0x82, 0x204, 1) == 0);
    assert(hud_ours(0x52, 0x204, 6) == 0);

    unsigned char wire[64];
    const unsigned char body[3] = {0x00, 0x01, 0x01};
    unsigned wlen = hud_wire(wire, 0x0101, 0, 0x204, body, 3);
    assert(wlen == 15);
    assert(wire[0] == 0 && wire[1] == 15);
    assert(wire[4] == 0x01 && wire[5] == 0x01);
    assert(wire[6] == 0x82 && wire[7] == 0x00);
    assert(wire[8] == 0x02 && wire[9] == 0x04);
    assert(wire[10] == 6 && wire[11] == 1);
    assert(wire[12] == 0 && wire[13] == 1 && wire[14] == 1);

    /* 3. Incremental updates: first frame -> distance-only -> icon swap -> clear */
    HudAreas ar = {1, 2, 3, 4, 5};
    HudQ q;
    HudState s;
    HudFrame f;
    std::memset(&s, 0, sizeof s);
    std::memset(&f, 0, sizeof f);
    f.icon = HP_TURN; f.left = 0; std::strcpy(f.dist, "200"); std::strcpy(f.unit, "m");
    hud_update(&q, &s, &ar, &f);
    assert(q.bad == 0 && s.shown == 1);
    assert(q.c[q.n - 1].fkt == 0x220 && q.c[q.n - 1].d[1] == ar.b); /* b empty at rest */

    /* Distance-only change should emit only 1 TextareaSetText command */
    std::strcpy(f.dist, "150");
    hud_update(&q, &s, &ar, &f);
    assert(q.bad == 0 && q.n == 1 && q.c[0].fkt == 0x210 && q.c[0].d[1] == ar.dist);

    /* Icon change must double-buffer via SwitchVisibility and leave b empty */
    f.icon = HP_ROUND; f.angle = 90; f.exitno = 1;
    hud_update(&q, &s, &ar, &f);
    assert(q.bad == 0 && q.one_n > 0);
    assert(q.c[q.n - 1].fkt == 0x220 && q.c[q.n - 1].d[1] == ar.b);

    /* Clear hides frame and resets shown */
    hud_update(&q, &s, &ar, 0);
    assert(q.bad == 0 && s.shown == 0 && q.c[q.n - 1].fkt == 0x204 && q.c[q.n - 1].d[2] == 0);

    /* 4. Exhaustive icon + canvas bounds check + FNV-1a fingerprint check */
    check_all_icons(ar);
    assert(HUD_PROFILE_COUNT >= 2);
    assert(hud_fnv(reinterpret_cast<const unsigned char*>("abc"), 3) == 0x1a47e90bu);
    return 0;
}
"""

def verify_local_hmimain():
    hmi = ROOT / "HmiMain"
    if not hmi.exists():
        return
    data = hmi.read_bytes()
    e_phoff, = struct.unpack_from("<I", data, 28)
    e_phentsize, e_phnum = struct.unpack_from("<HH", data, 42)
    loads = []
    for i in range(e_phnum):
        pt, poff, pv, _, pf, _, _, _ = struct.unpack_from("<8I", data, e_phoff + i * e_phentsize)
        if pt == 1:
            loads.append((pv, poff, pf))
    def v2f(va):
        for pv, po, pf in loads:
            if pv <= va < pv + pf:
                return po + (va - pv)
        return None
    def fnv(va, ln):
        o = v2f(va)
        assert o is not None, f"VA 0x{va:08x} not in HmiMain"
        h = 2166136261
        for b in data[o:o + ln]:
            h = ((h ^ b) * 16777619) & 0xffffffff
        return h

    hdr = (ROOT / "src/plugin/hud_send.h").read_text()
    m = re.search(r'"B1107-501-1123S",\s*\{(.*?)\},\s*(0x[0-9a-fA-F]+)UL,\s*(0x[0-9a-fA-F]+)UL,\s*(0x[0-9a-fA-F]+)UL', hdr, re.S)
    assert m, "B1107-501-1123S profile not found in hud_send.h"
    fps = re.findall(r'\{(0x[0-9a-fA-F]+)UL,\s*(0x[0-9a-fA-F]+),\s*(0x[0-9a-fA-F]+)u\}', m.group(1))
    assert len(fps) == 15, f"expected 15 fingerprints, got {len(fps)}"
    for idx, (va_s, ln_s, h_s) in enumerate(fps):
        va, ln, exp = int(va_s, 16), int(ln_s, 16), int(h_s, 16)
        got = fnv(va, ln)
        assert got == exp, f"fp[{idx}] 0x{va:08x} len=0x{ln:x}: got 0x{got:08x}, expected 0x{exp:08x}"
    slot_unk = int(m.group(3), 16)
    slot_gate = int(m.group(4), 16)
    assert struct.unpack_from("<I", data, v2f(slot_unk))[0] == int(fps[12][0], 16)
    assert struct.unpack_from("<I", data, v2f(slot_gate))[0] == int(fps[9][0], 16)
    print("PASS HmiMain B1107-501-1123S 15/15 fingerprints + both vtable slots verified")

with tempfile.TemporaryDirectory() as tmp:
    c_exe = Path(tmp) / "test_aa_nav_hud"
    cpp_exe = Path(tmp) / "test_hud_send"
    subprocess.run(
        ["gcc", "-Wall", "-Wextra", "-Werror", f"-I{ROOT / 'src/libcicaa'}", "-x", "c", "-", "-o", str(c_exe)],
        input=C_TEST, text=True, check=True,
    )
    subprocess.run([str(c_exe)], check=True)
    subprocess.run(
        ["g++", "-std=c++11", "-Wall", "-Wextra", "-Werror", f"-I{ROOT / 'src/plugin'}", "-x", "c++", "-", "-o", str(cpp_exe)],
        input=CPP_TEST, text=True, check=True,
    )
    subprocess.run([str(cpp_exe)], check=True)

verify_local_hmimain()
print("PASS AA NavigationStatus, HUD maneuver mapping, HUD_Terminal wire/polygon encoder")

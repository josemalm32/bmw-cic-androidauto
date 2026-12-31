"""Exercise 0947B key routing. Optionally pass a local 0947B HmiMain ELF."""
from pathlib import Path
import subprocess
import sys
import tempfile

src = (Path(__file__).resolve().parents[1] / "src/plugin/AAPlugin.cpp").read_text()
part = src[src.index("static int g_tk_gauge0947b"):src.index("static void tui_key_install(")]
code = r"""
#include <cassert>
#include <cstdio>
static int g_live_disp = 1, g_live_user = 1, g_cam_view, g_cam_menu, g_opt_page;
static int g_park_want, g_focus_left, queued;
enum { TASK_DISPLAY = 1 };
static int iba_queue(int job) { assert(job == TASK_DISPLAY); return ++queued; }
static long mono_ms() { return 100; }
static int stock, calls, last, edge;
static void alog(const char*) {}
static void alog_val(const char*, int) {}
static int busy() { return 1; }
static int input(int, int code, int down) { ++calls; last = code; edge = down; return 0; }
static int (*g_aa_busy)() = busy;
static int (*g_aa_input)(int, int, int) = input;
enum { CICAA_IN_KEY = 1 };
static int factory(void*, unsigned, int, int, int*) { ++stock; return 0; }
""" + part + r"""
static int key(int k, int down) { return hk_key_hook(0, k, down, 0, 0); }
int main(int argc, char** argv) {
    unsigned char code[0x23c] = {0};
    assert(!gauge0947b_matches(kGauge0947bTable, kGauge0947bHandler, code));
    if (argc == 2) {
        FILE* f = fopen(argv[1], "rb");
        assert(f && !fseek(f, kGauge0947bHandler - 0x08040000UL, SEEK_SET));
        assert(fread(code, 1, sizeof code, f) == sizeof code);
        fclose(f);
        assert(gauge0947b_matches(kGauge0947bTable, kGauge0947bHandler, code));
        assert(!gauge0947b_matches(kGauge0947bTable + 4, kGauge0947bHandler, code));
        assert(!gauge0947b_matches(kGauge0947bTable, kGauge0947bHandler + 4, code));
        code[0] ^= 1;
        assert(!gauge0947b_matches(kGauge0947bTable, kGauge0947bHandler, code));
    }
    g_tk_orig = (unsigned long)&factory;
    g_tk_appmgr_ok = g_tk_gauge0947b = 1;
    const int keys[] = {1, 7, 4, 6};
    const int aa[] = {AA_KEY_HOME, AA_KEY_NAVIGATION, AA_KEY_MEDIA, AA_KEY_CALL};
    for (int i = 0; i < 4; ++i) {
        assert(key(keys[i], 1) && last == aa[i] && edge);
        assert(key(keys[i], 1) && calls == 2*i + 1);
        assert(key(keys[i], 0) && last == aa[i] && !edge);
    }
    assert(!stock && calls == 8);
    assert(key(3, 1) && key(3, 1) && queued == 1 && g_opt_page == 3 && g_park_want);
    g_live_disp = g_opt_page = g_park_want = 0;
    assert(key(3, 0) && !stock);
    assert(!key(3, 1) && !key(3, 0));
    g_live_disp = g_live_user = 1;
    assert(!key(13, 1) && !key(14, 1) && !key(2, 1));
    g_cam_view = 1;
    assert(!key(7, 1));
    g_cam_view = g_live_disp = 0;
    assert(!key(4, 1) && stock == 7 && calls == 8);
    g_live_disp = 1;
    g_tk_gauge0947b = 0;
    assert(key(3, 1) && !g_opt_page);
    assert(key(3, 0) && g_opt_page == 1);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "keys"
    subprocess.run(["g++", "-std=c++98", "-x", "c++", "-", "-o", str(exe)],
                   input=code, text=True, check=True)
    subprocess.run([str(exe), *sys.argv[1:]], check=True)
print("0947B key routing and standard OPTION passed")

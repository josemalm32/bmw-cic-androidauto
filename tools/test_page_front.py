"""The AA page is brought to the front when Autoconnect starts from another application, and a hung HMI job is named
in the log (car 2026-12-24)."""
from pathlib import Path
import subprocess
import tempfile

src = (Path(__file__).resolve().parents[1] / "src/plugin/AAPlugin.cpp").read_text(encoding="utf-8")


def section(start, end):
    return src[src.index(start):src.index(end, src.index(start))]


code = r"""
#include <cassert>
#include <cstring>
enum { EVENT_OPEN_AA = 202 };
static long now_ms = 1000; static long mono_ms() { return now_ms; }
static int front, works, opened, switched, stuck, busy; static const char* step;
static int g_live_disp, g_live_user, g_parked, g_park_want, g_cam_view, g_opt_page, g_page_vis;
static long g_live_disp_ms;
static const char* volatile g_step = "";
static void alog(const char* s) { step = s; }
static void alog_val(const char* t, int) { if (strstr(t, "STUCK")) ++stuck; if (strstr(t, "BUSY")) ++busy; }
static int cam_app() { return front; }
namespace bmw { struct PluginApp { void triggerEvent(int e) { assert(e == EVENT_OPEN_AA); ++opened; if (front == 6 && works) g_page_vis = 1; } }; }
static unsigned long g_iba_queue_mtx[16], g_run_ms, g_queued_ms; static int g_iba_pending;
static void pthread_mutex_lock(void*) {} static void pthread_mutex_unlock(void*) {}
""" + section("static void job_watch() {", "static int g_aux_tid = 0") + section(
    "enum { CIC_APP_MULTIMEDIA", "static void auto_tick(bmw::PluginApp* app) {") + r"""
static int app_front(int app) { assert(app == 6); ++switched; if (works) front = 6; return 0; }
static bmw::PluginApp app;
static void run(int ms) { for (; ms > 0; ms -= 250) { now_ms += 250; page_front_tick(&app); } }
static void start(int f, int vis, int w) {
    g_live_disp = 0; g_live_user = 1; run(250); front = f; g_page_vis = vis; works = w; opened = switched = 0; g_live_disp = 1;
}
int main() {
    start(15, -1, 1); run(5000); assert(switched == 1 && opened == 1 && g_page_vis == 1);     /* the car's case */
    assert(now_ms - g_live_disp_ms > 2000);
    start(6, 1, 1); run(5000); assert(!switched && !opened);                                  /* page already there */
    start(6, 0, 1); run(5000); assert(!switched && opened == 1);
    start(6, -1, 1); run(5000); assert(!switched && !opened);                                 /* no visibility event */
    start(15, -1, 0); run(20000); assert(switched == 3 && opened == 3);                       /* bounded */
    start(11, -1, 1); run(5000); assert(!switched && !opened);                                /* PDC in front */
    start(-1, -1, 1); run(5000); assert(!switched && !opened);
    start(15, -1, 1); g_cam_view = 1; run(5000); assert(!switched); g_cam_view = 0;
    start(15, -1, 1); g_park_want = 1; run(5000); assert(!switched); g_park_want = 0;         /* the user left AA */
    start(15, -1, 1); g_live_user = 0; run(5000); assert(!switched);

    g_step = "show (L1)"; g_run_ms = now_ms;
    for (int i = 0; i < 200; ++i) { now_ms += 100; job_watch(); }
    assert(stuck == 4 && !busy && !strcmp(step, "show (L1)"));
    g_run_ms = 0; job_watch(); g_iba_pending = 1; g_queued_ms = now_ms;
    now_ms += 900; job_watch(); assert(!busy); now_ms += 200; job_watch(); assert(busy == 1 && stuck == 4);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "page.exe"
    subprocess.run(["g++", "-std=c++98", "-x", "c++", "-", "-o", str(exe)], input=code.encode(), check=True)
    subprocess.run([exe], check=True)
print("PASS AA page to the front, bounded; hung HMI job named")

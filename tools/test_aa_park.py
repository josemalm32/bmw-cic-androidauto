"""Fast switch: the real park_tick, auto_tick's park check, Connect and poll loop, cicaalive ending while AA is hidden."""
from pathlib import Path
import subprocess
import tempfile

source = (Path(__file__).resolve().parents[1] / "src/plugin/AAPlugin.cpp").read_text()
def part(start, end):
    return source[source.index(start):source.index(end, source.index(start))]
# Newer sources open AA's page through aa_page_open (camera guard bookkeeping around the same event).
page_open = ("static void aa_page_open(bmw::PluginApp* app) { app->triggerEvent(EVENT_OPEN_AA); }\n"
             if "static void aa_page_open(" in source else "")

code = r"""
#include <cassert>
#include <cstring>
#include <ctime>
#include <string>
#include <fcntl.h>
#define AAP_PARK_FLAG "park"
#define EVENT_MAIN 1
#define EVENT_OPEN_AA 2
static std::string ev;
namespace bmw { struct PluginApp { void triggerEvent(int e) { ev += e == EVENT_OPEN_AA ? 'O' : 'M'; } }; }
static bmw::PluginApp hmi, *g_app = &hmi;
enum AutoPhase { AUTO_IDLE, AUTO_PLAYING, AUTO_STOPPING, AUTO_BLOCKED };
struct Backend {};
static struct {
    AutoPhase phase;
    int active() const { return phase == AUTO_PLAYING || phase == AUTO_STOPPING; }
    void stop(Backend&, long) { ev += 'T'; phase = AUTO_STOPPING; }
} g_auto_player;
static int t, last, video, projecting, worker, aborted;
static void (*on_tick)(int);
static int g_dra_mode, g_cam_resume, g_l1_shown, g_cam_view, g_hmi_show_tries = -1, g_parked;
static void* g_iba_mgr = &hmi;
static volatile int g_live_disp, g_live_user, g_focus_left, g_park_want, g_park_drop, g_opt_page, g_main_pending;
static volatile int g_auto_session;
static volatile unsigned g_recover_since;
static long g_live_disp_ms, g_main_ms;
static void alog(const char*) {}
static void alog_val(const char*, int) {}
static unsigned str_eq(const char* a, const char* b) { return !strcmp(a, b); }
static const char* snap(const char*, char* b, unsigned) { b[0] = 0; return b; }
static const char* startup_step(const char*, bool, bool, bool) { return ""; }
static void show_step(bmw::PluginApp*, const char*) {}
static void status_line(bmw::PluginApp*) {}
static void keymap_load() {}
static unsigned long aal1_flips() { return 0; }
static long mono_ms() { return t * 1000L; }
static void auto_clear_marks() {}
static void auto_end(int) {}
static int dsess_want() { return 0; }
static bool media_confirmed() { return false; }
static int dsp_patch_ensure() { return 1; }
/* the worker runs while a display plays, and for its last ticks after a close (worker) */
static int auto_busy_control() { return worker || g_auto_player.active(); }
static int live_video_ready() { return video; }
static void auto_request(int c);
static void menu_restore() { ev += 'r'; }
static void menu_hide_for_video() { ev += 'h'; }
#define nanosleep(a, b) 0
#define unlink(p) ((void)0)
#define open(p, f, m) (-1)
#define close(f) ((void)0)
""" + part("typedef int (*fn_int)(void);", "static int poll_join()") + part(
    "static int g_dsp_pid = 0;", "static void live_exit_seen") + r"""
/* S: display start asked for (the player starts it), s: the same while the worker runs (auto_request drops it),
   R: refused by the player (begin: a close is still pending) */
static void auto_request(int c) {
    if (c == 1) {
        if (auto_busy_control()) ev += 's';
        else if (g_dsp_pid || g_l1_shown) ev += 'R';
        else { ev += 'S'; g_auto_player.phase = AUTO_PLAYING; }
    }
    else ev += c == 4 ? 'X' : 'P';
}
""" + page_open + part(
    "static void park_tick(bmw::PluginApp* app) {", "/* One step of the native flow") + r"""
static void auto_tick(bmw::PluginApp* app) {
    Backend b; long now = mono_ms(); int abort = aborted; (void)now; (void)abort;
    /* the player's tick: a stop ends (L1 handed back) unless a camera view holds it */
    if (g_auto_player.phase == AUTO_STOPPING && !g_cam_view) { g_l1_shown = 0; g_auto_player.phase = AUTO_IDLE; }
""" + part("    if (!g_auto_player.active()", "    pthread_mutex_lock(g_auto_mtx);") + r"""
}
/* Connect on the plugin page while the session runs (connect_aa's branch for it) */
static bool press_connect() {
    bmw::PluginApp* app = g_app; (void)app;
""" + part("    if (g_aa_polling) {             /* AA running in background", "    if (auto_busy_control() || g_l1_shown)") + r"""
    return false;
}
""" + part("static void aa_poll_body() {", "static void location_activate") + r"""
/* One poll pass per tick: the scenario's events, then the HMI tick (auto_tick), then the poll thread's pass. */
static int aa_busy() { ++t; on_tick(t); auto_tick(g_app); return t <= last; }
static int aa_proj() { return projecting; }
static const char* aa_status() { return ""; }
static void session(void (*f)(int), int ticks) {
    ev.clear(); t = 0; last = ticks; on_tick = f; video = 1; projecting = 1; worker = 0; aborted = 0; g_cam_view = 0;
    g_auto_player.phase = AUTO_IDLE; g_dsp_pid = 0;
    g_live_disp = g_park_want = g_parked = g_park_drop = g_park_lost = g_l1_shown = g_focus_left = 0;
    g_opt_page = g_main_pending = 0;
    g_aa_busy = aa_busy; g_aa_proj = aa_proj; g_aa_status = aa_status; g_aa_polling = 1;
    aa_poll_body();
}
static void playing() { g_dsp_pid = 300; g_l1_shown = 1; g_live_disp = 1; }   /* "Player started." */
static void leave() { g_live_user = 0; g_focus_left = 1; g_park_want = 1; }  /* key_dispatch: focus lost */
static void option() { g_live_user = 0; g_opt_page = 1; }                    /* OPTION: AA hidden, plugin page */
static void back() { g_focus_left = 0; g_live_user = 1; }                    /* AA's page visible again */
static void helper_ends() {                                                  /* player stopped, everything closed */
    g_auto_player.phase = AUTO_IDLE; g_dsp_pid = 0; g_l1_shown = 0; g_live_disp = 0;
}
int main() {
    /* cicaalive ended while hidden: AA opened again starts a new display instead of showing an empty page */
    session([](int t) {
        if (t == 2) playing();
        if (t == 3) leave();
        if (t == 4) { assert(ev == "Sr" && g_parked); helper_ends(); }
        if (t == 5) { assert(!g_parked && !g_park_want); back(); }
        if (t == 6) { assert(ev == "SrS" && !g_live_disp); playing(); }
    }, 6);
    assert(ev == "SrSX" && !g_parked && !g_park_want && !g_park_lost);
    /* AA opened again in the same tick as the end */
    session([](int t) {
        if (t == 2) playing();
        if (t == 3) leave();
        if (t == 4) { helper_ends(); back(); }
    }, 5);
    assert(ev == "SrSX");
    /* ... while the worker that closed the display has not ended yet: the start waits for it */
    session([](int t) {
        if (t == 2) playing();
        if (t == 3) leave();
        if (t == 4) { helper_ends(); worker = 1; back(); }
        if (t == 5) { assert(ev == "Sr" && g_park_lost); worker = 0; }
    }, 6);
    assert(ev == "SrSX" && !g_park_lost);
    /* AA still away when the worker ends, opened again later */
    session([](int t) {
        if (t == 2) playing();
        if (t == 3) leave();
        if (t == 4) { helper_ends(); worker = 1; }
        if (t == 5) worker = 0;
        if (t == 7) { assert(ev == "Sr"); back(); }
    }, 8);
    assert(ev == "SrSX");
    /* AA left in the tick cicaalive ended, before the hide ran */
    session([](int t) {
        if (t == 2) playing();
        if (t == 3) { leave(); helper_ends(); }
        if (t == 4) { assert(ev == "S" && !g_park_want); back(); }
    }, 5);
    assert(ev == "SSX");
    /* Connect on the plugin page before the poll thread took the end back: the poll thread starts the display,
       and the next OPTION still hides it */
    session([](int t) {
        if (t == 2) playing();
        if (t == 3) option();
        if (t == 5) { assert(ev == "SPrM" && g_parked); helper_ends(); worker = 1; }
        if (t == 6) { worker = 0; assert(press_connect() && g_park_lost); }
        if (t == 7) { assert(ev == "SPrMS"); playing(); }
        if (t == 8) option();
    }, 9);
    assert(ev == "SPrMSPrMX" && g_parked && !g_park_lost);
    /* cicaalive ended under a camera view that held the close past 20 s (AUTO_BLOCKED, L1 still held): the close
       is tried again once, then AA opened again starts a new display */
    session([](int t) {
        if (t == 2) playing();
        if (t == 3) leave();
        if (t == 4) { g_auto_player.phase = AUTO_BLOCKED; g_dsp_pid = 0; g_cam_view = 1; }
        if (t == 5) { assert(ev == "SrT" && !g_parked && g_park_lost); g_cam_view = 0; }
        if (t == 6) { assert(!g_park_lost && !g_l1_shown); back(); }
    }, 7);
    assert(ev == "SrTSX");
    /* the CIC stopped answering (abort) with cicaalive still there: the park stays, nothing is retried */
    session([](int t) {
        if (t == 2) playing();
        if (t == 3) leave();
        if (t == 4) { aborted = 1; g_auto_player.phase = AUTO_BLOCKED; }
        if (t == 5) assert(g_parked && !g_park_lost);
    }, 5);
    assert(ev == "SrX");
    /* ... and with cicaalive gone: the park is forgotten, no close is tried */
    session([](int t) {
        if (t == 2) playing();
        if (t == 3) leave();
        if (t == 4) { aborted = 1; g_auto_player.phase = AUTO_BLOCKED; g_dsp_pid = 0; g_l1_shown = 0; }
        if (t == 5) { assert(!g_parked && !g_park_lost); back(); }
    }, 6);
    assert(ev == "SrSX");
    /* a plugin page asked for while hidden opens once the close is done */
    session([](int t) {
        if (t == 2) playing();
        if (t == 3) leave();
        if (t == 4) { g_opt_page = 1; helper_ends(); }
    }, 5);
    assert(ev == "SrM" && !g_opt_page && !g_main_pending);
    /* cicaalive still running: back to AA only shows it again (fast switch) */
    session([](int t) {
        if (t == 2) playing();
        if (t == 3) leave();
        if (t == 4) back();
    }, 5);
    assert(ev == "SrPhOX" && g_live_disp && !g_parked);
    /* the phone's Exit while hidden: the stop forgets the park as before, the player's idle after it changes nothing */
    session([](int t) {
        if (t == 2) playing();
        if (t == 3) leave();
        if (t == 4) projecting = 0;
        if (t == 5) helper_ends();
    }, 6);
    assert(ev == "SrX" && !g_parked && !g_park_want && !g_park_lost);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "park.exe"
    subprocess.run(["g++", "-std=c++11", "-x", "c++", "-", "-o", str(exe)], input=code, text=True, check=True)
    subprocess.run([str(exe)], check=True)
print("PASS fast switch after cicaalive ended while AA was hidden")

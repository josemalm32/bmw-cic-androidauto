"""Compile the real lifecycle helpers with simulated QNX process responses."""
from pathlib import Path
import tempfile
import subprocess

source = (Path(__file__).resolve().parents[1] / "src/plugin/AAPlugin.cpp").read_text()
def part(start, end):
    return source[source.index(start):source.index(end, source.index(start))]

code = r"""
#include <cassert>
#include <cerrno>
#include <ctime>
#define WNOHANG 64
#define P_NOWAIT 1
#define AAP_DSPLOAD "dspload"
#define AAP_DSP_IMG "img"
#define AAP_AADSP "aadsp"
#define AAP_LOGDIR "logs"
static int g_logs, g_dspaux_pid, g_dspaux_set, g_dspaux_failed;
static char g_dspaux_mode;
static volatile int g_dsp_stale;
static long now, g_dspaux_ms;
static int launches, kills, joins, sleeps, quit_at, outcome, status, join_error;
static void alog(const char*) {}
static void alog_val(const char*,int) {}
static int file_exists(const char*) { return 1; }
static long mono_ms() { return now; }
static int mock_join(int tid,void*) { assert(tid==8); ++joins; return join_error; }
static int mock_spawn(int,const char*,...) { return 100 + ++launches; }
static int mock_wait(int pid,int* st,int flags) {
    assert(flags==WNOHANG && pid>0);
    if(outcome<0){errno=-outcome; return -1;}
    if(!outcome)return 0;
    *st=status;return pid;
}
static int mock_kill(int,int) { ++kills; return 0; }
#define pthread_join mock_join
#define spawnl mock_spawn
#define waitpid mock_wait
#define kill mock_kill
#define mkdir(a,b) ((void)0)
""" + part("static int g_poll_tid", "static volatile int g_live_disp") + r"""
static void pause_mock(timespec* t,void*) {
    assert(t->tv_nsec<=50000000);
    if(++sleeps==quit_at)g_poll_quit=1;
}
#define nanosleep pause_mock
""" + part("static int g_dspaux_timed_out", "static volatile int g_dsess_reclaim") + part(
    "static int g_patch_pid", "static volatile unsigned* g_ring") + r"""
int main() {
    dspaux_start("dec2");
    now=19999; assert(dspaux_poll()==-1 && !kills);
    outcome=-EINTR; assert(dspaux_poll()==-1 && g_dspaux_pid);
    outcome=0; now=20000;
    assert(dspaux_poll()==-1 && kills==1);
    dspaux_start("aux1");
    assert(dspaux_poll()==-1 && launches==1 && kills==1);
    outcome=1;status=9;
    assert(!dspaux_poll() && !g_dspaux_pid && g_dspaux_failed && !g_dspaux_set);
    dspaux_start("dec2");status=0;
    assert(!dspaux_poll() && g_dspaux_set);
    dspaux_start("aux1");assert(!dspaux_poll() && !g_dspaux_set);
    launches=0;outcome=0;quit_at=1;
    assert(!dsp_patch_ensure() && launches==1 && sleeps==1);
    g_poll_quit=0;
    assert(!dsp_patch_ensure() && launches==1);
    outcome=1;assert(dsp_patch_ensure() && launches==2 && !g_patch_pid);
    /* stuck DSP: one "reboot" spawn, cleared; a failed reboot falls through to linked + on */
    g_dsp_stale=1;assert(dsp_patch_ensure() && launches==3 && !g_dsp_stale);
    g_dsp_stale=1;status=5<<8;assert(!dsp_patch_ensure() && launches==6 && !g_dsp_stale);
    status=0;
    g_patch_pid=120;outcome=0;quit_at=2;
    assert(patch_wait(400)==-1 && g_poll_quit && sleeps==2);
    g_poll_tid=8;g_poll_joinable=1;join_error=1;
    assert(!poll_join() && g_poll_joinable);
    join_error=0;
    assert(poll_join() && !g_poll_joinable && poll_join() && joins==2);
}
"""

# The real poll thread and Connect of a running session, one poll tick per g_aa_busy() call; Connect is
# pressed between two ticks. ev: l/r/o = dspload linked/reboot/on, S/X/P = display start/stop/show or hide,
# s = a start auto_request() ignores (its worker is busy: a display starts, plays or closes).
stuck = r"""
#include <cassert>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <string>
#define P_NOWAIT 1
#define AAP_DSPLOAD "dspload"
#define AAP_DSP_IMG "img"
#define AAP_LIB "lib"
#define AAP_LOGDIR "logs"
#define AAP_PARK_FLAG "park"
#define AAP_STOP "stop"
#include <fcntl.h>
namespace bmw { struct PluginApp {}; }
static bmw::PluginApp hmi, *g_app=&hmi;
static std::string ev;
static int t, last, busy, video, projecting, wait_status;
static void (*on_tick)(int);
static void (*in_reboot)();
static int g_logs, g_dra_mode, g_cam_resume, g_l1_shown;
static volatile int g_live_user, g_focus_left, g_park_want, g_park_drop, g_auto_session;
static volatile unsigned g_recover_since;
static void alog(const char*) {}
static void alog_val(const char*,int) {}
static unsigned str_eq(const char* a,const char* b) { return !strcmp(a,b); }
static const char* snap(const char*,char* b,unsigned) { b[0]=0; return b; }
static const char* startup_step(const char*,bool,bool,bool) { return ""; }
static void show_step(bmw::PluginApp*,const char*) {}
static void status_line(bmw::PluginApp*) {}
static void language_activate(bmw::PluginApp*) {}
static void location_activate(bmw::PluginApp*) {}
static void keys_install() {}
static void keymap_load() {}
static unsigned long aal1_flips() { return 0; }
static long mono_ms() { return t*1000L; }
static void auto_clear_marks() {}
static void auto_end(int) {}
static int dsess_want() { return 0; }
static bool media_confirmed() { return false; }
static int file_exists(const char*) { return 1; }
static int auto_busy_control() { return busy; }
static int live_video_ready() { return video; }
static void auto_request(int c) {
    if (c==1) { ev+=busy?'s':'S'; busy=1; }
    else ev+=c==4?'X':'P';
}
static int mock_spawn(int,const char*,const char*,const char* cmd,...) {
    ev+=cmd[0];
    if (cmd[0]=='r' && in_reboot) { void (*f)()=in_reboot; in_reboot=0; f(); }
    return 200;
}
static int mock_wait(int pid,int* st,int) { *st=wait_status; return pid; }
static int mock_sleep(const timespec*,void*) { return 0; }
static int mock_join(int,void**) { return 0; }
static void* aa_poll_thread(void*) { return 0; }
static int mock_create(int*,const void*,void* (*)(void*),void*) { assert(0); return 1; }
#define spawnl mock_spawn
#define waitpid mock_wait
#define nanosleep mock_sleep
#define pthread_join mock_join
#define pthread_create mock_create
#define unlink(p) ((void)0)
#define mkdir(a,b) ((void)0)
#define dlopen(a,b) ((void*)0)
#define dlsym(h,n) ((void*)0)
#define open(p,f,m) (-1)
#define close(f) ((void)0)
""" + part("typedef int (*fn_int)(void);", "static volatile int g_live_disp") + r"""
static fn_vint g_aa_voice_conn, g_aa_voice_drop, g_aa_mic_conn;
static volatile int g_live_disp;
""" + part("static int g_dsp_pid = 0;", "static int g_dsp_attempted") + part(
    "static int live_reap() {", "/* The HMI menu") + r"""
struct Helper {
""" + part("    int helper_status() {", "};\nstatic void auto_tick") + r"""
};
""" + part("static int g_patch_pid", "static volatile unsigned* g_ring") + part(
    "static void aa_poll_body() {", "static void location_activate") + part(
    "static bool connect_aa(bmw::PluginApp* app, int automatic) {", "static void status_line") + r"""
static int aa_busy() { ++t; on_tick(t); return t<=last; }
static int aa_proj() { return projecting; }
static const char* aa_status() { return ""; }
static void session(void (*f)(int),int ticks) {
    ev.clear(); t=0; last=ticks; on_tick=f; busy=0; video=1; projecting=1; wait_status=0;
    g_live_disp=0; g_park_want=0; g_dsp_stale=0;
    g_aa_busy=aa_busy; g_aa_proj=aa_proj; g_aa_status=aa_status; g_aa_polling=1;
    aa_poll_body();
}
static void press_connect() { connect_aa(&hmi,0); }
int main() {
    /* cicaalive ended stuck while playing: noted like an exit at the start or at the stop */
    Helper h; g_dsp_pid=300; wait_status=3<<8;
    assert(h.helper_status()==2 && !g_dsp_pid && g_dsp_stale);
    g_dsp_stale=0; g_dsp_pid=300; wait_status=0;
    assert(h.helper_status()==1 && !g_dsp_stale);
    g_dsp_pid=300; wait_status=3<<8;
    assert(live_reap()==1 && !g_dsp_pid && g_dsp_stale);
    g_dsp_stale=0; wait_status=0;
    /* left stuck at a stop (the phone's Exit), AA opened again while the close runs: the next display start
       of the session reboots the DSP first, once the close has ended */
    session([](int t) {
        if (t==2) g_live_disp=1;
        if (t==3) projecting=0;
        if (t==4) { g_live_disp=0; g_dsp_stale=1; projecting=1; }
        if (t==6) { assert(ev=="lSX"); busy=0; }
    }, 7);
    assert(ev=="lSXrSX" && !g_dsp_stale);
    /* the display start failed stuck, its request is still open: Connect hands it to the poll thread */
    session([](int t) {
        if (t==3) g_dsp_stale=1;
        if (t==4) busy=0;
        if (t==5) { press_connect(); assert(ev=="lS" && g_start_ask); }
    }, 6);
    assert(ev=="lSrSX" && !g_dsp_stale && !g_start_ask);
    /* Connect while that display still closes: the reboot and the start wait for the close */
    session([](int t) {
        if (t==2) g_dsp_stale=1;
        if (t==3) press_connect();
        if (t==5) { assert(ev=="lS"); busy=0; }
    }, 6);
    assert(ev=="lSrSX" && !g_dsp_stale);
    /* Connect again during the reboot: still handed over; the picture is up before the poll thread sees it */
    session([](int t) {
        if (t==2) g_dsp_stale=1;
        if (t==3) busy=0;
        if (t==4) { in_reboot=[] { press_connect(); assert(ev=="lSr" && g_start_ask); }; press_connect(); }
        if (t==5) g_live_disp=1;
    }, 6);
    assert(ev=="lSrSX" && !in_reboot && !g_start_ask);
    /* Connect during the reboot of the poll thread's own start, picture not up yet: no second hand-over */
    session([](int t) {
        if (t==2) g_dsp_stale=1;
        if (t==3) busy=0;
        if (t==4) { in_reboot=[] { press_connect(); }; press_connect(); }
    }, 6);
    assert(ev=="lSrSX" && !g_start_ask);
    /* the plugin unloads during that reboot: no display start after it */
    session([](int t) {
        if (t==2) g_dsp_stale=1;
        if (t==3) busy=0;
        if (t==4) { in_reboot=[] { g_poll_quit=1; }; press_connect(); }
    }, 6);
    assert(ev=="lSr" && !in_reboot);
    g_poll_quit=0;
    /* DSP not stuck: Connect still asks for the display itself */
    session([](int t) {
        if (t==3) busy=0;
        if (t==4) { press_connect(); assert(ev=="lSS"); }
    }, 5);
    assert(ev=="lSSX" && !g_start_ask);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    for name, program in (("lifecycle", code), ("stuck", stuck)):
        exe = Path(tmp)/(name + ".exe")
        subprocess.run(["g++","-std=c++11","-x","c++","-","-o",str(exe)],input=program,text=True,check=True)
        subprocess.run([exe],check=True)
print("PASS nonblocking AUX timeout, single child, DSP cancellation, poll join, stuck DSP rebooted before "
      "a display start in the same session")

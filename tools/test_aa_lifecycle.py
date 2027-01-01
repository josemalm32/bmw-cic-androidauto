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
static int refuse, unlinked;
static int mock_spawn(int,const char*,...) { if(refuse){--refuse;errno=9;return -1;} return 100 + ++launches; }
#define AAP_SD_ONLY "sd"
#define unlink(x) (++unlinked)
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
    /* dspload does not start: tried again; loading the image allows 720p again, "already linked" does not */
    status=0;launches=unlinked=0;refuse=3;
    assert(dsp_patch_ensure() && launches==1 && !refuse && !unlinked);
    launches=0;refuse=8;
    assert(dsp_patch_ensure() && launches==1 && unlinked==1);
    launches=unlinked=0;refuse=16;
    assert(!dsp_patch_ensure() && !launches && !refuse && !unlinked && g_patch_pid<=0); sleeps=1;
    g_patch_pid=120;outcome=0;quit_at=2;
    assert(patch_wait(400)==-1 && g_poll_quit && sleeps==2);
    g_poll_tid=8;g_poll_joinable=1;join_error=1;
    assert(!poll_join() && g_poll_joinable);
    join_error=0;
    assert(poll_join() && !g_poll_joinable && poll_join() && joins==2);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp)/"lifecycle.exe"
    subprocess.run(["g++","-std=c++11","-x","c++","-","-o",str(exe)],input=code,text=True,check=True)
    subprocess.run([exe],check=True)
print("PASS nonblocking AUX timeout, single child, DSP cancellation, poll join")

# cicaalive exit 3 is noted wherever it is reaped, and the real poll loop reboots the DSP before the next display start.
stuck = r"""
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <fcntl.h>
#include <unistd.h>
#define WNOHANG 64
#define AAP_STOP "stop"
#define AAP_PARK_FLAG "park"
#define open(...) (-1)
#define unlink(x) ((void)0)
#define nanosleep(a,b) ((void)0)
namespace bmw { struct PluginApp {}; }
static bmw::PluginApp hmi, *g_app=&hmi;
static std::string ev;
static int tick, last, busy, video=1, reaped, wait_rc;
static void (*on_tick)(int);
static int g_dsp_pid, g_dra_mode, g_cam_resume, g_l1_shown, g_user_off;
static volatile int g_live_user, g_focus_left, g_park_want, g_park_drop, g_auto_session, g_poll_quit, g_aa_polling, g_live_disp;
static volatile int g_recover_n, g_recover_hidden, g_auto_unmark; static volatile unsigned g_recover_since;
static void alog(const char*) {}
static void alog_val(const char*,int) {}
static int waitpid(int pid,int* st,int) { if(wait_rc<0){errno=ECHILD;return -1;} *st=reaped; return pid; }
static const char* snap(const char* s,char* b,unsigned n) { snprintf(b,n,"%s",s); return b; }
static bool str_eq(const char* a,const char* b) { return !strcmp(a,b); }
static const char* startup_step(const char*,bool,bool,bool) { return ""; }
static std::string page;
static void show_step(bmw::PluginApp*,const char* k) { page=k; }
static void status_line(bmw::PluginApp*) {}
static void keymap_load() {}
static unsigned long aal1_flips() { return 0; }
static long mono_ms() { return tick*1000L; }
static void auto_end(int) {}
static int dsess_want() { return 0; }
static bool media_confirmed() { return false; }
static int auto_busy_control() { return busy; }
static int live_video_ready() { return video; }
static void auto_request(int c) { ev+=c==1?'S':c==4?'X':'P'; if(c==1) g_live_disp=1; }
static int busy_mock() { if(++tick>last) return 0; if(on_tick) on_tick(tick); return 1; }
static int (*g_aa_busy)()=busy_mock; static int (*g_aa_proj)()=0; static int (*g_aa_lost)()=0;
static const char* end_status=""; static const char* status_mock() { return end_status; } static const char* (*g_aa_status)()=status_mock;
static int dsp_patch_ensure();
""" + part("static volatile int g_dsp_stale", "static int g_dsp_attempted") + part("static int live_reap()", "/* The HMI menu") + \
"struct Backend {" + part("    int helper_status()", "};\n/* The AA page must be") + "};" + r"""
static int bad;                           /* dsp_patch_ensure calls that fail */
static int dsp_patch_ensure() { ev+=g_dsp_stale?'R':'l'; g_dsp_stale=0; if(bad){--bad;return 0;} return 1; }
static void aa_poll_body();
static volatile int g_park_lost;
""" + part("static void aa_poll_body() {", "\n}\n") + "\n}\n" + r"""
static void run(int n,void (*f)(int)) { ev=""; tick=0; last=n; on_tick=f; g_live_disp=busy=g_l1_shown=0; g_dsp_stale=0; aa_poll_body(); }
static void dies(int t) {                 /* picture up, cicaalive exits 3, Connect pressed while it still closes */
    if(t==3) { g_live_disp=0; busy=1; g_dsp_stale=1; }
    if(t==4) assert(ev=="lS");            /* not restarted by itself */
    if(t==5) g_start_ask=1;
    if(t==7) { assert(ev=="lS"); busy=0; }
}
static void leaves(int t) {               /* left AA, exit 3 at the stop, back in the same session */
    if(t==3) { g_live_user=0; }
    if(t==4) { g_live_user=0; }
    if(t==5) { g_live_disp=0; g_dsp_stale=1; g_park_want=0; }
    if(t==7) g_live_user=1;
}
static void asks(int t) { if(t==9) { assert(ev=="llllll" && g_patch_bad); g_start_ask=1; } }
static void healthy(int t) { if(t==3) g_live_disp=0; if(t==4) g_start_ask=1; }
static void hidden(int t) {               /* cicaalive ends while AA is hidden; opened again while its worker still closes */
    if(t==3) { g_live_user=0; g_park_want=1; g_live_disp=0; }
    if(t==5) { g_park_want=0; g_park_lost=1; busy=1; }          /* auto_tick */
    if(t==6) g_live_user=1;
    if(t==8) { assert(ev=="lS" && g_park_lost); busy=0; }
}
static void hidden_stuck(int t) { hidden(t); if(t==5) g_dsp_stale=1; if(t==7) g_start_ask=1; }
static void hidden_away(int t) { if(t!=6 && t!=8) hidden(t); if(t==8) busy=0; if(t==12) { assert(ev=="lS"); g_live_user=1; } }
static int broke_mock() { return 1; }
int main() {
    Backend b;
    reaped=3<<8; g_dsp_pid=7; assert(live_reap() && g_dsp_stale && !g_dsp_pid);
    g_dsp_stale=0; g_dsp_pid=7; assert(b.helper_status()==2 && g_dsp_stale);
    g_dsp_stale=0; reaped=0; g_dsp_pid=7; assert(b.helper_status()==1 && !g_dsp_stale);
    reaped=1<<8; g_dsp_pid=7; assert(live_reap() && !g_dsp_stale);
    wait_rc=-1; g_dsp_pid=7; assert(live_reap() && !g_dsp_stale);
    run(10,dies); assert(ev=="lSRSX");
    run(4,healthy); assert(ev=="lSX");                    /* DSP not stuck: no reboot, connect_aa starts it itself */
    run(10,leaves); assert(ev.find('R')!=std::string::npos && ev.find("RS")!=std::string::npos);
    /* image not loaded: no display on BMW's own one; tried again, five times and after Connect */
    bad=1; run(5,0); assert(ev=="llSX" && !g_patch_bad);
    bad=100; run(12,0); assert(ev=="llllll" && g_patch_bad);
    bad=7; run(14,asks); assert(ev=="llllllllSX" && !g_patch_bad);
    bad=0;
    run(12,hidden); assert(ev=="lSSX" && !g_park_lost);
    run(12,hidden_stuck); assert(ev=="lSRSX");
    run(14,hidden_away); assert(ev=="lSSX");
    /* the session broke: reconnect by itself */
    g_aa_lost=broke_mock; g_auto_session=0; g_recover_n=0; end_status="Session ended with error"; run(0,0);
    assert(g_recover_n==2 && page=="Reconnecting phone");
    g_aa_lost=0; g_recover_n=1; g_auto_session=1;          /* aux_tick's automatic retry */
    end_status="No phone"; run(0,0); assert(page=="Reconnecting phone");
    /* io-usb not restarted: no further attempt comes, so the page has to say what helps */
    end_status="No USB power"; run(0,0); assert(page=="USB off: restart the CIC");
    g_user_off=1; run(0,0); assert(page=="AA disconnected"); g_user_off=0;
    g_live_user=0;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp)/"stuck.exe"
    subprocess.run(["g++","-std=c++11","-x","c++","-","-o",str(exe)],input=stuck,text=True,check=True)
    subprocess.run([exe],check=True)
print("PASS stuck DSP noted at every exit, rebooted before the next display start")

# auto_tick forgets the park once the player has stopped with cicaalive gone, and only then.
lost = r"""
#include <cassert>
#define AAP_PARK_FLAG "park"
#define unlink(x) (++unlinked)
enum { AUTO_IDLE, AUTO_PLAYING, AUTO_STOPPING, AUTO_BLOCKED };
struct B {}; static int unlinked, stops;
static struct { int phase; bool active() const { return phase==AUTO_PLAYING||phase==AUTO_STOPPING; }
    void stop(B&,long) { ++stops; phase=AUTO_STOPPING; } } g_auto_player;
static int g_dsp_pid, g_parked, g_park_want, g_park_drop, g_park_lost, g_opt_page, g_main_pending;
static void alog(const char*) {}
static bool tick(int phase,int pid,int parked,int want,int drop,int abort,int opt) {
    B b; long now=0; g_auto_player.phase=phase; g_dsp_pid=pid; g_parked=parked; g_park_want=want; g_park_drop=drop;
    g_opt_page=opt; g_park_lost=g_main_pending=stops=unlinked=0;
""" + part("    if (!g_auto_player.active() && !g_dsp_pid && (g_parked", "    park_tick(app);") + r"""
    assert(!g_park_lost || (!g_parked && !g_park_want && unlinked==1));
    return g_park_lost;
}
int main() {
    assert(!tick(AUTO_PLAYING,7,1,1,0,0,0) && g_parked);          /* hidden, decoder running */
    assert(!tick(AUTO_STOPPING,0,1,1,0,0,0));                     /* still closing */
    assert(!tick(AUTO_IDLE,0,0,0,0,0,0));                         /* not hidden */
    assert(!tick(AUTO_IDLE,0,1,1,1,0,0) && g_park_drop);          /* stopped on purpose: park_tick forgets it */
    assert(!tick(AUTO_BLOCKED,7,1,1,0,1,0));                      /* CIC not answering, cicaalive still there */
    assert(tick(AUTO_IDLE,0,1,1,0,0,0) && !stops && !g_main_pending);
    assert(tick(AUTO_IDLE,0,1,0,0,0,0));                          /* opened again in the same tick */
    assert(tick(AUTO_IDLE,0,0,1,0,0,1) && g_main_pending && !g_opt_page);   /* OPTION asked for the plugin page */
    assert(tick(AUTO_BLOCKED,0,1,1,0,0,0) && stops==1);           /* close not confirmed: once more */
    assert(tick(AUTO_BLOCKED,0,1,1,0,1,0) && !stops);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp)/"lost.exe"
    subprocess.run(["g++","-std=c++11","-x","c++","-","-o",str(exe)],input=lost,text=True,check=True)
    subprocess.run([exe],check=True)
print("PASS cicaalive ended while AA was hidden: new display at the next opening")

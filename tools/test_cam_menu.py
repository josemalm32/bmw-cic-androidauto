"""Camera guard against MENU during the PDC view: the car's loop of 2026-12-22 replayed through the real cam_tick()."""
from pathlib import Path
import subprocess
import tempfile

src = (Path(__file__).resolve().parents[1] / "src/plugin/AAPlugin.cpp").read_text()
start = src.index("static int g_cam_app = -1, g_cam_off = 0;")
guard = src[start:src.index("/* Geometry hold + fade-in", start)]
code = r"""
#include <cassert>
enum { O_WRONLY=1, O_CREAT=2, O_TRUNC=4, EVENT_OPEN_AA=1 };
#define AAP_CAM_FLAG "x"
namespace bmw { struct PluginApp { int opened; void triggerEvent(int){ ++opened; } }; }
static bmw::PluginApp the_app, *g_app=&the_app;
static long now_ms=1000; static long mono_ms(){return now_ms;}
static int front=15; static int cam_app(){return front;}
static void cam_arm(){} static int aal1_state(){return 0;}
static void alog(const char*){} static void alog_val(const char*,int){}
static int open(const char*,int,int){return -1;} static void close(int){} static void unlink(const char*){}
static void tui_keys_release(const char*){} static void menu_restore(){} static void aal1_handback(const char*){}
static int hides; static void menu_hide_for_video(){++hides;}
static int g_cam_view,g_live_disp=1,g_live_user=1,g_focus_left,g_aa_polling=1,g_cam_took_aa,g_parked,g_park_want,g_l1_shown=1;
static long g_cam_gone_ms; static long g_focus_left_ms;
#define AAP_CALLVIEW_ON "callview.on"
static int g_park_drop, projected=1;
static int projection(){return projected;}
static int (*g_aa_proj)()=projection;
#define AAP_PARK_FLAG "park"
enum { EVENT_MAIN=2 };
static int g_hmi_show_tries, g_dsp_pid, g_iba_mgr=1;
static long g_main_ms;

static long g_live_disp_ms;
static int audio_checks; static void call_audio_reclaim(){++audio_checks;}
static struct Camera {unsigned long appmgr;} build={0x08dc6f08UL}, *g_cam_b=0;
static int supported=1; static bool call_view_supported(){return supported;}
static int g_logs=1; static int enabled, forwards, fail, g_user_off, g_opt_page, g_main_pending;
static int file_exists(const char*){return enabled;}
static int app_front(int id){assert(id==6); ++forwards;return fail;}
""" + guard + src[src.index("static void opt_page_open("):src.index("/* One step of the native flow")] + r"""
static void run(int app,int ms){ front=app; for(;ms>0;ms-=250){ now_ms+=250; cam_tick(); } }
static void lose(int app){ run(app,250); g_live_user=0; g_focus_left=1; g_focus_left_ms=now_ms; }
static void reset(){ g_live_disp=g_live_user=1; g_park_want=g_parked=g_focus_left=0; the_app.opened=hides=0; run(15,5000); }
static void takeover(){
    reset(); run(6,32000); lose(6); g_park_want=1;
    run(3,250); g_live_disp=0; g_parked=1;
}
int main(){
    /* plain reverse: AA comes back, also when the main menu is the application before and after */
    reset(); run(11,8000); run(15,1000);
    assert(the_app.opened==1 && g_live_user && !g_park_want && hides==1);
    /* the car's loop: reopened, the view back at once, the menu again -> no second reopening */
    run(11,1000); run(15,1000);
    assert(the_app.opened==1 && !g_live_user && g_park_want && hides==1);
    run(11,1000); run(15,1000); assert(the_app.opened==1);
    /* MENU seen during the view: hidden at the first end */
    reset(); run(11,2000); g_cam_menu=1; run(15,1000);
    assert(!the_app.opened && !g_live_user && g_park_want && !hides);
    /* a second manoeuvre later is a normal one again */
    reset(); run(11,2000); run(15,5000); run(11,2000); run(15,1000);
    assert(the_app.opened==2 && g_live_user && !g_park_want);
    /* view back at once, but not the main menu after it: AA comes back */
    reset(); run(9,1000); run(11,2000); run(9,1000); run(11,1000); run(9,1000);
    assert(the_app.opened==2 && g_live_user);
    /* AA started under the view (the car's first start): its page again after it, whatever application follows */
    reset(); g_live_disp=0; run(11,1000); g_live_disp=1; aa_page_open(&the_app); assert(the_app.opened==1);
    run(11,1000); run(9,1000); assert(the_app.opened==2 && g_live_user && !g_park_want && hides==1);
    run(9,5000); assert(the_app.opened==2);
    /* MENU before AA was on screen does not hide it, MENU after it does */
    reset(); g_live_disp=0; run(11,1000); g_cam_menu=1; g_live_disp=1; aa_page_open(&the_app); run(15,1000);
    assert(the_app.opened==2 && g_live_user);
    reset(); g_live_disp=0; run(11,1000); g_live_disp=1; aa_page_open(&the_app); g_cam_menu=1; run(15,1000);
    assert(the_app.opened==1 && !g_live_user && g_park_want);
    /* no view: opened once */
    reset(); aa_page_open(&the_app); run(9,2000); assert(the_app.opened==1);
    /* issue 239: focus lost, telephone 7 s later, Multimedia again and no event -> AA back, after 1 s of it */
    lose(6); run(6,6900); run(3,19000); run(6,750); assert(!g_live_user); run(6,250); assert(g_live_user && !g_focus_left);
    /* the telephone comes right back over AA: not fought */
    run(6,1000); lose(6); run(3,3000); run(6,9000); assert(!g_live_user);
    /* a later call is a normal one again */
    g_live_user=1; g_focus_left=0; run(6,20000); lose(6); run(3,3000); run(6,2000); assert(g_live_user);
    /* MENU, another application in between, or the telephone long after AA was left: the user's */
    run(6,9000); lose(6); run(15,1000); run(6,5000); assert(!g_live_user);
    lose(6); run(3,3000); run(15,1000); run(6,5000); assert(!g_live_user);
    lose(6); run(6,12000); run(3,3000); run(6,5000); assert(!g_live_user);
    /* session gone during the call */
    lose(6); run(3,3000); g_aa_polling=0; run(6,1000); g_aa_polling=1; run(6,5000); assert(!g_live_user);
    /* reverse during the call */
    lose(6); run(3,5000); run(11,5000); run(3,2000); run(6,2000); assert(g_live_user);
    takeover(); run(3,4000); assert(!forwards); run(6,1000); assert(g_live_user);
    enabled=1; supported=0; takeover(); run(3,4000); assert(!forwards); supported=1;
    takeover(); run(3,250); assert(!forwards); run(3,250); assert(forwards==1 && !g_live_user);
    run(6,250); assert(g_live_user && !g_park_want);
    g_park_want=1; lose(6); run(3,35000); assert(forwards==1);
    takeover(); run(15,1000); run(3,3000); assert(forwards==1);
    takeover(); run(5,1000); run(3,3000); assert(forwards==1);
    takeover(); run(11,3000); run(3,3000); assert(forwards==1);
    takeover(); g_user_off=1; run(3,2000); g_user_off=0; assert(forwards==1);
    takeover(); g_opt_page=1; run(3,2000); g_opt_page=0; assert(forwards==1);
    takeover(); g_aa_polling=0; run(3,2000); g_aa_polling=1; assert(forwards==1);
    takeover(); fail=-1; run(3,5000); assert(forwards==2 && !g_live_user);
    run(6,1000); assert(g_live_user);
    takeover(); fail=0; run(3,40000); assert(forwards==3 && !g_live_user);
    takeover(); run(3,500); projected=0; run(6,250); assert(!g_live_user && g_park_want); projected=1;
    takeover(); g_park_drop=1; run(3,3000); assert(forwards==4); g_park_drop=0;
    /* Replay session 2, 190.258 focus lost, 190.466 phone, 191.463 Multimedia. */
    reset(); now_ms=190008; lose(6); g_park_want=1;
    now_ms=190466; front=3; cam_tick(); g_live_disp=0; g_parked=1;
    now_ms=191328; cam_tick(); assert(forwards==5 && !g_live_user);
    now_ms=191463; front=6; cam_tick(); assert(!g_park_want && g_live_user);
    g_live_disp=1; g_parked=0; now_ms=192517; cam_tick(); assert(followup_window==2);
    now_ms=201015; g_focus_left_ms=now_ms; g_focus_left=1; g_live_user=0; g_park_want=1;
    now_ms=201114; front=3; cam_tick(); g_live_disp=0; g_parked=1;
    run(3,250); assert(forwards==5); run(3,250); assert(forwards==6 && followup_request);
    run(6,250); assert(!g_park_want && g_live_user && !followup_window);
    g_live_disp=1; g_parked=0; run(6,7000); lose(6); g_park_want=1; g_live_disp=0; g_parked=1;
    run(3,3000); assert(forwards==6);
    for(int i=0;i<7;i++){
        takeover(); run(3,500); run(6,250); g_live_disp=1; g_parked=0; run(6,6000);
        assert(followup_window==2);
        int count=forwards;
        if(i==0)run(15,250);
        if(i==1)run(5,250);
        if(i==2)run(11,250);
        if(i==3){g_aa_polling=0;run(6,250);g_aa_polling=1;}
        if(i==4)enabled=0;
        if(i==5)fail=-1;
        if(i==6)run(-1,250);
        lose(6); g_park_want=1; run(3,250); g_live_disp=0; g_parked=1; run(3,4000);
        assert(forwards==count+(i==5) && !followup_window);
        enabled=1; fail=0;
    }
    reset(); g_opt_page=3; g_park_want=1; g_live_user=0;
    int before=forwards;
    park_tick(g_app);
    assert(g_parked && !g_live_disp && !g_opt_page && forwards==before+1 && the_app.opened==1);
    park_tick(g_app); assert(the_app.opened==1);
    g_cam_b=&build;
    reset(); run(6,32000); int base=forwards;
    for(int i=0;i<2;i++){
        lose(6); g_park_want=1;
        now_ms+=i?263:554; front=3; cam_tick();
        park_tick(g_app); assert(delay_call_park() && g_live_disp && !g_parked && forwards==base+i+1);
        now_ms+=i?292:260; front=6; cam_tick();
        park_tick(g_app); assert(!delay_call_park() && !g_park_want && g_live_disp && g_live_user);
        assert(the_app.opened==i+1 && audio_checks==i+1);
        run(6,24000-(i*16000));
    }
    lose(6); g_park_want=1; run(3,250); assert(!delay_call_park() && forwards==base+2);
    for(int i=0;i<10;i++){
        reset(); run(6,32000); lose(6); g_park_want=1;
        if(i==0)fail=-1;
        if(i==1)enabled=0;
        run(3,250); assert(delay_call_park()==(i>1));
        if(i==2)run(11,250);
        if(i==3)run(15,250);
        if(i==4)run(5,250);
        if(i==5)g_user_off=1;
        if(i==6)g_opt_page=1;
        if(i==7)projected=0;
        if(i==8)g_aa_polling=0;
        if(i==9)run(3,750);
        assert(!delay_call_park() && audio_checks==2);
        park_tick(g_app); assert(!g_live_disp && g_parked);
        enabled=projected=g_aa_polling=1; g_user_off=g_opt_page=fail=0;
    }
}
"""
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / "cam.cpp"
    path.write_text(code)
    exe = path.with_suffix(".exe")
    subprocess.run(["g++", "-std=c++98", str(path), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print("PASS camera guard: reverse, MENU during the view, bounced view, later view, other application, AA started under the view, phone call")

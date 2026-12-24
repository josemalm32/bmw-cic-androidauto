"""Ignition and CIC power state hooks: values, who is called first, and what a missing hook leaves."""
from pathlib import Path
import subprocess
import tempfile

s = (Path(__file__).resolve().parents[1] / "src/plugin/AAPlugin.cpp").read_text(encoding="utf-8")
code = r"""
#include <cassert>
#include <cstring>
#include <pthread.h>
typedef int (*MsgHandler)(void*, void*);
struct IbaXlat {}; struct IbaProfile { const IbaXlat* xlat; };
static const IbaXlat* kXlatE60=0; static const IbaXlat* kXlatF30=0;
static const IbaProfile* iba_profile_select(){return 0;}
static pthread_t g_iba_tid;
static volatile int g_clamp=-1;
static int slept,logged;
static void auto_sleep_seen(){++slept;}
static void alog(const char*){} static void alog_val(const char*,int){++logged;}
static void* vtab[2][16];
static bool found=true;
static void* dlopen(const char*,int){return &vtab;}
static void* dlsym(void*,const char* n){return found?(strstr(n,"Clamp")?vtab[0]:vtab[1]):0;}
static int tui_code_ptr(unsigned long p){return p!=0;}
""".replace("unsigned long", "uintptr_t").replace("#include <cassert>", "#include <cassert>\n#include <cstdint>") \
  + s[s.index("struct CarLayout {"):s.index("/* HMI thread, once: the value from before our hook")].replace("unsigned long", "uintptr_t").replace("static const CarLayout kCarLayout", "static CarLayout kCarLayout") + r"""
alignas(8) static unsigned short good[2][64], bad[64];
static int next_valid, next_raw, next_off, order;
static int cic(void* self,void*){order=1;*(int*)((char*)self+0x64)=next_valid;*(int*)((char*)self+next_off)=next_raw;return 1;}
static int send(int k,void* self,int op,int raw,int valid=1){
    unsigned char msg[16]={0}; msg[8]=op; next_raw=raw; next_valid=valid; next_off=k?0x7c:0x80;
    g_car_orig[k]=(uintptr_t)&cic; order=0;
    int rc=k?car_hook_power(self,msg):car_hook_clamp(self,msg); assert(order && rc==1); return g_clamp;
}
int main(){
    static char clamp[256],power[256],rear[256];
    /* fingerprint: mov.l and mova displacements may move, a field offset (mov.w constant) may not */
    unsigned short f[12]={0x2f86,0xd104,0x9106,0xc705,0x880c,0x000b,0x0009,0,0,0,0x80,0}, g[14];
    memcpy(g,f,sizeof f); unsigned h=car_code_hash(f);
    g[1]=0xd109; g[3]=0xc70a; assert(car_code_hash(g)==h);
    g[2]=0x9107; g[11]=0x80; assert(car_code_hash(g)==h);
    g[11]=0x84; assert(car_code_hash(g)!=h);
    memcpy(g,f,sizeof f); g[4]=0x880d; assert(car_code_hash(g)!=h);
    memset(bad,0,sizeof bad); static unsigned short endless[500]; assert(!car_code_hash(endless));
    good[0][0]=1; good[0][1]=0x000b; good[1][0]=2; good[1][1]=0x000b; bad[0]=3; bad[1]=0x000b;
    CarLayout& first=kCarLayout[0];
    first.hash[0]=car_code_hash(good[0]); first.hash[1]=car_code_hash(good[1]);
    vtab[0][8]=good[0]; vtab[1][8]=bad;
    car_state_install();                                  /* one of the two unknown: nothing touched */
    assert(vtab[0][8]==(void*)good[0] && vtab[1][8]==(void*)bad && !g_car_lay);
    vtab[1][8]=good[1];
    car_state_install();
    assert(vtab[0][8]==(void*)&car_hook_clamp && vtab[1][8]==(void*)&car_hook_power);
    assert(send(0,clamp,12,0)==0 && send(0,clamp,12,1)==1 && send(0,clamp,12,0)==0 && send(0,clamp,12,2)==1);
    assert(send(0,clamp,12,3)==-1);                       /* invalid: not known, nothing held back */
    send(0,clamp,12,1); assert(send(0,clamp,12,0,0)==1);  /* status without a valid value: ignored */
    assert(send(0,clamp,2,0)==1);                         /* not a status message */
    send(1,power,12,3); send(1,power,12,4); assert(!slept);
    send(1,power,12,3); send(1,rear,12,0); assert(!slept);
    send(1,power,12,0); assert(slept==1); send(1,power,12,1); assert(slept==1);
    car_state_restore(); assert(g_clamp==-1 && !g_car_slot[0]);
    found=false; vtab[0][8]=good[0]; car_state_install(); assert(vtab[0][8]==(void*)good[0] && !g_car_slot[0]);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "carstate.exe"
    subprocess.run(["g++", "-std=c++11", "-fpermissive", "-w", "-x", "c++", "-", "-o", str(exe)], input=code.encode(), check=True)
    subprocess.run([str(exe)], check=True)
print("PASS car state: ignition values, invalid and foreign messages, power off, handler fingerprint, restore")

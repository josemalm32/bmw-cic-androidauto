"""aa_usb_open decisions with a mock bus: USB reset after a session without a goodbye, AOA restart
otherwise, and AOA START retries."""
from pathlib import Path
import subprocess
import tempfile

source = (Path(__file__).resolve().parents[1] / "src/libcicaa/aa_usb_qnx.c").read_text(encoding="utf-8")
code = r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define _USBDI_NFUNCS 4
#define USBD_CONNECT_WILDCARD 0xffffffff
#define USBD_CONNECT_WAIT 1
#define USB_VERSION 1
#define USBD_VERSION 1
#define AA_USB_WAS_RESET (-4)
#define AOA_START_FAILED (-3)
#define AOA_START_TRIES 3
#define AOA_ASKS 4
#define AA_USB_NO_POWER (-5)
typedef struct {struct {unsigned vendor,device;} ident;} usbd_device_instance_t;
typedef struct {int n;void *i,*r,*e;} usbd_funcs_t;
typedef struct {unsigned v,d,c,s,p;} usbd_device_ident_t;
typedef struct {int vusb,vusbd;usbd_device_ident_t *ident;usbd_funcs_t *funcs;int connect_wait;} usbd_connect_parm_t;
typedef struct {char controller[8];int capabilities,ndev;} usbd_hcd_info_t;
typedef void (*aa_log_fn)(const char *,...);
typedef void (*aa_status_fn)(const char *);
typedef struct {void *ctx;void *send,*recv;} aa_transport_t;
static aa_log_fn LG;
static void *g_conn,*g_acc;
static int g_aa_unclean,g_gen;
/* the mock phone: accessory now?, START results, when it changes over */
static int g_ctl_silent,g_reset_tried,g_iousb_restarts,g_dead,silent,ghosts,no_power;
static int acc,starts,start_fails,resets,attach_rc,opened,slept,loose,bump,flap,vanish,dead_fails,connects;
static void lg(const char *f,...){(void)f;} static void st(const char *s){(void)s;}
static void ins(void){} static void rem(void){} static void take_bus(void){}
#define aa_usb_power_log(...) ((void)0)
#define aa_ehci_log(...) (no_power)
#define aa_iousb_learn() ((void)0)
static int dead_restart(void){if(dead_fails)return -1;if(!g_dead)return 0;++g_iousb_restarts;g_dead=0;silent=0;return 0;}
static int ghost(usbd_device_instance_t *i){(void)i;if(g_iousb_restarts)return 0;++ghosts;g_dead=1;return 1;}
static int usbd_connect(usbd_connect_parm_t *c,void **h){(void)c;++connects;*h=&acc;return 0;}
static int usbd_hcd_info(void *c,usbd_hcd_info_t *h){(void)c;(void)h;return 1;}
static int usbd_attach(void *c,usbd_device_instance_t *i,int n,void **d){(void)c;(void)i;(void)n;if(!attach_rc)*d=&acc;return attach_rc;}
static unsigned sleep(unsigned s){slept+=s;return 0;}
static int find_inst(int want_acc,usbd_device_instance_t *o){memset(o,0,sizeof *o);if(bump){bump=0;++g_gen;}return want_acc==acc;}

static int aoa_switch(usbd_device_instance_t *i){(void)i;++starts;g_ctl_silent=silent;if(silent)return -2;g_reset_tried=0;if(start_fails){--start_fails;return AOA_START_FAILED;}if(loose){--loose;bump=1;return 2;}acc=1;if(vanish){--vanish;flap=1;}return 2;}
static int open_accessory(usbd_device_instance_t *i){(void)i;++opened;if(flap){flap=0;acc=0;bump=1;return -1;}return 0;}
static int aa_usb_reset(void){assert(g_acc);++resets;if(!silent)acc=0;return 0;}
static int t_send,t_recv;
#define t_send ((void*)&t_send)
#define t_recv ((void*)&t_recv)
""" + source[source.index("int aa_usb_open("):source.index("/* V61: USB reset of the attached phone")] + r"""
static aa_transport_t t;
static int run(int accessory,int unclean,int fails,int att){
    acc=accessory;g_aa_unclean=unclean;start_fails=fails;attach_rc=att;
    starts=resets=opened=slept=0;g_acc=0;return aa_usb_open(lg,st,30,&t);
}
int main(void){
    assert(run(0,0,0,0)==0 && starts==1 && !resets && opened==1);          /* normal phone */
    assert(run(1,0,0,0)==0 && starts==1 && !resets && slept>=8);           /* goodbye said: AOA restart */
    assert(run(1,1,0,0)==AA_USB_WAS_RESET && resets==1 && !starts && slept<8 && !g_aa_unclean);
    assert(aa_usb_open(lg,st,30,&t)==0 && starts==1 && resets==1);         /* second open: plain phone, no loop */
    assert(run(1,1,0,19)==0 && !resets && starts==1);                      /* no attach: AOA restart as before */
    assert(run(0,1,0,0)==0 && !resets && !g_aa_unclean);                   /* replugged: nothing left over */
    assert(run(0,0,2,0)==0 && starts==3 && opened==1);                     /* START accepted at the third try */
    assert(run(0,0,99,0)==-2 && starts==3 && !opened);                     /* refused: asked 3 times only */
    loose=1; assert(run(0,0,0,0)==0 && starts==2 && opened==1);            /* loose cable: back as a phone, asked again */
    vanish=1; assert(run(0,0,0,0)==0 && starts==2 && opened==2);           /* wireless adapter gone at the attach, back as a phone */
    vanish=99; assert(run(0,0,0,0)==-2 && starts==4 && opened==4); vanish=0; /* always: 4 STARTs at most */
    /* listed as an accessory, answers nothing (issue 240): reset, then io-usb restarted, then it works */
    silent=1; assert(run(1,1,0,0)==AA_USB_WAS_RESET && resets==1 && !ghosts);
    assert(aa_usb_open(lg,st,30,&t)==AA_USB_WAS_RESET && ghosts==1 && g_dead && resets==1);
    assert(aa_usb_open(lg,st,30,&t)==0 && g_iousb_restarts==1);
    /* a goodbye was said: still a reset first; a second time in the same CIC start: no restart, tried as before */
    silent=1; assert(run(1,0,0,0)==AA_USB_WAS_RESET && resets==1);
    assert(aa_usb_open(lg,st,30,&t)==0 && ghosts==1 && g_iousb_restarts==1); silent=0; g_reset_tried=0;
    acc=2; no_power=1; g_conn=0; assert(aa_usb_open(lg,st,3,&t)==AA_USB_NO_POWER);
    no_power=0; g_conn=0; assert(aa_usb_open(lg,st,3,&t)==-2);
    /* io-usb could not be restarted: only a CIC restart helps, and the page has to say so */
    dead_fails=1; g_conn=&acc; connects=0; assert(aa_usb_open(lg,st,3,&t)==AA_USB_NO_POWER && !connects);
    return 0;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "reopen.exe"
    subprocess.run(["gcc", "-std=gnu99", "-x", "c", "-", "-o", str(exe)], input=code.encode(), check=True)
    subprocess.run([str(exe)], check=True)
print("PASS USB reopen: reset after a session without goodbye, AOA restart otherwise, START retries, AOA asked again after a loose cable")

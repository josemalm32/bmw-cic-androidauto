"""Exercise the actual QNX receive state machine with a mock asynchronous pipe."""
from pathlib import Path
import subprocess
import tempfile

source = (Path(__file__).resolve().parents[1] / "src/libcicaa/aa_usb_qnx.c").read_text()
code = r"""
#include <assert.h>
#include <string.h>
typedef unsigned _uint32;
static unsigned char g_bin[16384];
static unsigned g_last_in, posts, fail;
/* the cached view: a copy that only changes where it is invalidated, like stale cache lines */
static unsigned char cache[16384], got_len_hi;
static const unsigned char *g_view;
static unsigned g_view_checks, inval, broken;
static int g_view_bad;
static void line_invalidate(const unsigned char *p, unsigned n) {
    assert(p==cache && n<=16384); inval+=n;
    if (!broken) memcpy(cache,g_bin,n);
}
static int g_gen, g_acc_gen; static volatile int g_gone;
static void LG(const char *f, ...) { (void)f; }
#define aa_usb_power_log(...) ((void)0)
#define aa_ehci_log(...) ((void)0)
#include <pthread.h>
#include <time.h>
struct usbd_urb;
struct usbd_pipe;
""" + source[source.index("typedef struct { pthread_mutex_t m;"):source.index("static int t_send(")] + r"""
#define completed g_win.done

#define usbd_setup_bulk(...) ((void)0)
static int post(void) {
    if (fail) { fail=0; return -1; }
    memset(g_bin,++posts,sizeof g_bin);
    if(posts==2 || posts==4) xfer_cb(NULL,NULL,&g_win);
    return 0;
}
#define usbd_io(...) post()

#define mono_ms() 99
#define usbd_urb_status(u,s,g) (*(s)=1,*(g)=got_len_hi?100:16384)
#define USBD_URB_STATUS_MASK 255
#define USBD_STATUS_CMP 1
""" + source[source.index("static int post_in("):source.index("/* Is the phone")] + r"""
int main(void) {
    unsigned char data[16384];
    assert(t_recv(0,data,16384,10)==0 && posts==1 && g_in_pending);
    completed=1;
    assert(t_recv(0,data,16384,5000)==16384 && posts==1 && !g_in_pending);
    assert(t_recv(0,data,1000,5)==1000 && posts==2 && !g_in_pending && g_rem_len==15384);
    assert(t_recv(0,data+1000,15384,5)==15384 && posts==3 && g_in_pending);
    for (int i=0;i<16384;i++) assert(data[i]==2);
    completed=0;
    assert(t_recv(0,data,16384,1)==0 && posts==3 && g_in_pending);
    aa_usb_wake_input();
    assert(input_wake && !xw_wait(&g_wout,1,1) && input_wake);
    assert(t_recv(0,data,16384,5)==0 && !input_wake && g_in_pending && posts==3);
    aa_usb_wake_input();
    xfer_cb(NULL,NULL,&g_win);
    assert(xw_wait(&g_win,500,0) && input_wake);
    fail=1;
    assert(t_recv(0,data,16384,3)==16384 && data[0]==3 && !g_in_pending);
    assert(!input_wake);
    assert(t_recv(0,data,16384,5)==16384 && posts==5 && g_in_pending && data[16383]==4);
    /* accessory removed: no wait, but bytes that already arrived are still delivered */
    completed=1; g_gone=1;
    assert(t_recv(0,data,16384,5000)==16384 && data[0]==5);
    assert(t_recv(0,data,16384,5000)==-1 && posts==5);
    g_gone=0; assert(t_recv(0,data,16384,1)==0 && g_in_pending);
    g_gone=1; wake_removed(); time_t t0=time(0);
    assert(t_recv(0,data,16384,5000)==-1 && time(0)-t0<3);
    assert(!inval);                                              /* no view: nothing invalidated */
    /* cached view: every completion is invalidated before it is read, a tail is read without a second one */
    g_gone=0; g_view=cache; g_view_checks=2; memset(cache,0xee,sizeof cache);
    completed=1; assert(t_recv(0,data,1000,5000)==1000 && data[999]==(unsigned char)posts && inval==16384 && g_view_checks==1);
    assert(t_recv(0,data,16384,5000)==15384 && data[15383]==(unsigned char)posts && inval==16384);
    assert(t_recv(0,data,16384,1)==0); completed=1; got_len_hi=1;
    assert(t_recv(0,data,16384,5000)==100 && data[99]==(unsigned char)posts && inval==16484 && !g_view_checks);
    got_len_hi=0;
    /* a view that is not the buffer: the right bytes still come out, and it is given up */
    broken=1; g_view_checks=1; memset(cache,0xee,sizeof cache);
    assert(t_recv(0,data,16384,1)==0); completed=1;
    assert(t_recv(0,data,16384,5000)==16384 && data[0]==(unsigned char)posts && !g_view && g_view_bad);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'prefetch.exe'
    subprocess.run(['gcc', '-Wall', '-pthread', '-Werror', '-x', 'c', '-', '-o', exe], input=code.encode(), check=True)
    subprocess.run([exe], check=True)
print("PASS USB prefetch, iDrive wake, partial completion, timeout, post failure and retry, cached view")

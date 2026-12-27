"""Host checks for AA music startup and navigation device recovery counters."""
from pathlib import Path
import tempfile
import subprocess

root = Path(__file__).resolve().parents[1] / "src"
mic = (root / "libcicaa/aa_mic.h").read_text()
dsp = (root / "aadsp/aadsp.c").read_text()
assert dsp.index("ring_attach();", dsp.index("set_prio(13);")) < dsp.index("restart:",dsp.index("set_prio(13);"))
assert "int dspipc_destroy(void *h);" in dsp and "dspipc_destroy(g_h)" in dsp and "dspipc_destroy(&g_h)" not in dsp
code = r"""
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include "aa_aring.h"
typedef int snd_pcm_t;
enum { SND_PCM_CHANNEL_PLAYBACK, SND_PCM_STATUS_READY, SND_PCM_STATUS_UNDERRUN };
static int status, calls;
static int snd_pcm_plugin_write(int *h, const unsigned char *p, int n) { return calls++ ? n : 0; }
static int pcm_status(int *h, int ch) { return status; }
static int snd_pcm_plugin_prepare(int *h, int ch) { return 0; }
static void pcm_wait(int fd, int cap, int ms) {}
""" + mic[mic.index("static int pcm_write_all"):mic.index("/* play out what")] + r"""
#define RING_FRAMES (ARING_CH/4u)
#define PF 504u
#define RATE 48000u
#define lg(...) ((void)0)
static aring_hdr ring, *g_ring;
static unsigned g_rpos, g_gen;
static void ring_attach(void) {
    g_ring=&ring;
    g_rpos=ring.wpos[0]; g_gen=ring.gen[0];
}
""" + dsp[dsp.index("static struct {\n    unsigned target"):dsp.index("static void drop(unsigned n)")] + r"""
int main(void) {
    int ready=0,under=0;
    unsigned char pcm[] = {99, 0,0, 0xff,0xff, 0xff,0x7f, 0,0x80};
    assert(aring_peak(pcm+1, 3)==0);
    assert(aring_peak(pcm+1, 4)==1);
    assert(aring_peak(pcm+1, 6)==32767);
    assert(aring_peak(pcm+1, 8)==32768);
    unsigned char buf[1022]={0};
    status=SND_PCM_STATUS_READY;
    assert(!pcm_write_all(NULL,0,buf,sizeof buf,&under,&ready));
    assert(!under && ready==1);
    calls=0; status=SND_PCM_STATUS_UNDERRUN;
    assert(!pcm_write_all(NULL,0,buf,sizeof buf,&under,&ready));
    assert(under==1 && ready==1);
    F.target=ms_fr(600);
    ring.active[0]=1; ring.gen[0]=1; ring.wpos[0]=425984u;
    ring_attach();
    assert(level_now()==0);
    ring.wpos[0]+=15*8192;
    assert(level_now()==30720 && level_now()>=F.target);
    ++ring.gen[0]; assert(level_now()==0);
    ring.wpos[0]+=ARING_CH+8192; assert(level_now()==F.target && F.trims==1);
    ring.active[0]=0; assert(level_now()==0);
    puts("PASS startup queue, stream reset, overflow and READY vs UNDERRUN");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'audio.exe'
    subprocess.run(['gcc', '-std=gnu99', '-I',root/'libcicaa','-x','c','-','-o',exe],input=code.encode(),check=True)
    subprocess.run([exe],check=True)

# Regression check: voice_thread must exit and close FABNavi when g_play_run drops
# to 0 while >= frag bytes remain buffered in aring and speech_want != 2 or 0x58 is down.
voice_code = r"""
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <pthread.h>
#include "aa_aring.h"
typedef void (*aa_log_fn)(const char *, ...);
typedef int snd_pcm_t;
typedef struct {
    int channel, mode, start_mode, stop_mode;
    struct { int interleave, format, rate, voices; } format;
    struct { struct { int frag_size, frags_min, frags_max; } block; } buf;
} snd_pcm_channel_params_t;
typedef struct {
    int channel;
    struct { struct { int frag_size; } block; } buf;
} snd_pcm_channel_setup_t;
enum { SND_PCM_OPEN_PLAYBACK, PLUGIN_DISABLE_MMAP, SND_PCM_CHANNEL_PLAYBACK,
       SND_PCM_MODE_BLOCK, SND_PCM_SFMT_S16_LE, SND_PCM_START_DATA, SND_PCM_STOP_STOP };
#define MIC_RING 8192
#define VOICE_DEV 0
static unsigned char g_ring_mem[ARING_BYTES];
static aring_hdr *g_aring = (aring_hdr *)g_ring_mem;
static unsigned g_now_ms = 5000;
static unsigned long long mono_us(void) { return (unsigned long long)g_now_ms * 1000ULL; }
static int g_opened, g_closed, g_sleeps;
static int snd_pcm_open(snd_pcm_t **p, int c, int d, int m) { static snd_pcm_t h; (void)c;(void)d;(void)m; *p=&h; g_opened++; return 0; }
static int snd_pcm_close(snd_pcm_t *p) { (void)p; g_closed++; return 0; }
static void pcm_drain_close(snd_pcm_t *p) { (void)p; g_closed++; }
static void snd_pcm_plugin_set_disable(snd_pcm_t *p, int f) { (void)p;(void)f; }
static int snd_pcm_plugin_params(snd_pcm_t *p, snd_pcm_channel_params_t *pp) { (void)p;(void)pp; return 0; }
static int snd_pcm_plugin_prepare(snd_pcm_t *p, int ch) { (void)p;(void)ch; return 0; }
static int snd_pcm_plugin_flush(snd_pcm_t *p, int ch) { (void)p;(void)ch; return 0; }
static int snd_pcm_plugin_setup(snd_pcm_t *p, snd_pcm_channel_setup_t *su) { (void)p; su->buf.block.frag_size = 1024; return 0; }
static int snd_pcm_nonblock_mode(snd_pcm_t *p, int m) { (void)p;(void)m; return 0; }
static int snd_pcm_file_descriptor(snd_pcm_t *p, int ch) { (void)p;(void)ch; return 0; }
static int pcm_status(snd_pcm_t *p, int ch) { (void)p;(void)ch; return 0; }
static int pcm_write_all(snd_pcm_t *p, int fd, const unsigned char *b, int n, int *x, int *r) {
    (void)p;(void)fd;(void)b;(void)n;(void)x;(void)r; return 0;
}
static int g_stop_after, g_drop_conn_at;
static void mock_usleep(unsigned u);
#define usleep mock_usleep
""" + mic[mic.index("#define VOICE_PREFILL"):mic.index("static void voice_start")] + r"""
static void mock_usleep(unsigned u) {
    (void)u;
    ++g_sleeps;
    if (g_drop_conn_at && g_sleeps == g_drop_conn_at) { g_voice_gate = 1; g_voice_conn = 0; }
    if (g_sleeps == g_stop_after) { g_play_run = 0; }
    assert(g_sleeps < 20);
}
static void run_case(int speech_want, int drop_conn_at, unsigned route_ms) {
    memset(g_ring_mem, 0, sizeof g_ring_mem);
    g_aring->wpos[1] = 4096;
    g_aring->active[1] = 1;
    g_play_rpos = 0;
    g_play_run = 1; g_play_alive = 1;
    g_voice_gate = 1; g_voice_conn = 1;
    g_speech_want = speech_want;
    g_voice_route_ms = route_ms;
    g_sleeps = 0; g_drop_conn_at = drop_conn_at; g_stop_after = 2;
    voice_thread(0);
    assert(!g_play_alive && g_opened == g_closed);
}
int main(void) {
    /* 1: session/speech stops (speech_want=0) with 4 KiB still buffered */
    run_case(0, 0, 0);
    /* 2: settling wait interrupted by stop with 4 KiB still buffered */
    run_case(2, 0, g_now_ms);
    /* 3: 0x58 revoked mid-prefill while 4 KiB buffered and play stops */
    run_case(2, 1, 0);
    puts("PASS voice_thread clean exit with buffered tail");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'voice.exe'
    subprocess.run(['gcc', '-std=gnu99', '-I', root/'libcicaa', '-x', 'c', '-', '-o', exe], input=voice_code.encode(), check=True)
    subprocess.run([exe], check=True)

"""The music after a navigation prompt: the plugin's own speech and music routing against a simulated CIC.

The CIC keeps a connection table (id, state) and answers later, with the median times of car logs: 0x58 built after
0.3 s and released after 0.13 s, 0x80 built 0.65 s after the request. Music is heard while 0x80 is listed with state 0.
An optional argument is another AAPlugin.cpp to run the same prompts through."""
from pathlib import Path
import subprocess
import sys
import tempfile

path = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / "src/plugin/AAPlugin.cpp"
source = path.read_text()
def part(start, end):
    return source[source.index(start):source.index(end, source.index(start))]

code = r"""
#include <cassert>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#define O_RDONLY 0
#define P_NOWAIT 1
#define WNOHANG 64
#define AAP_AADSP "aadsp"
#define AAP_LOGDIR "logs"
#define AAP_SECOND "second"
typedef int (*fn_int)(); typedef void (*fn_vint)(int);
static unsigned long now;
static long mono_ms() { return now; }
static int g_iba_tid = 1, g_iba_cm = 1, g_iba_suspended, g_logs, polling = 1, g_live_disp = 1;
#define g_aa_polling polling
static fn_int g_aa_speech_want;                    /* libcicaa: 0 nothing, 1 microphone, 2 voice */
static bool stall;
static int file_exists(const char* p) { return strcmp(p, "/dev/shmem/aadra_stall") ? strcmp(p, "/dev/shmem/aadra_signal") != 0 : stall; }
static int mock_self() { return 1; }
static int mock_unlink(const char* p) { if (!strcmp(p, "/dev/shmem/aadra_stall")) stall = false; return 0; }
static int mock_open(const char*, int) { return 3; }
static int mock_read(int, char* b, unsigned) { memcpy(b, "CicHighEceUsaSecond", 19); return 19; }
static int mock_close(int) { return 0; }
static int pids = 100, writer, aux_fails;            /* the writer runs until it is stopped, "aux ..." ends at once */
static int mock_kill(int pid, int) { if (pid == writer) writer = 0; return 0; }
static int mock_spawn(int, const char*, const char*, const char* cmd, ...) { ++pids; if (!strcmp(cmd, "ring")) writer = pids; return pids; }
static int mock_wait(int pid, int* st, int) { *st = aux_fails ? 5 << 8 : 0; return pid == writer ? 0 : pid; }
#define pthread_self mock_self
#define unlink mock_unlink
#define open mock_open
#define read mock_read
#define close mock_close
#define kill mock_kill
#define spawnl mock_spawn
#define waitpid mock_wait
#define mkdir(a, b) ((void)0)
static std::string said;
static void alog(const char* s) { said += s; said += '\n'; }
static void alog_val(const char*, int) {}

/* ---- the CIC ---- */
struct Row { unsigned id, state; };
struct Job { unsigned long due; bool remove; unsigned id; unsigned short h; };
static std::vector<Row> conns; static std::vector<Job> jobs;
static unsigned char table[160], rows[64]; static bool readable = true, tells = true, keeps58;
static int removed80, built80, voice_open;
static void* iba_cm(int) { return table; }
static unsigned iba_handle() { static unsigned h = 100; return ++h; }
static void drop(unsigned id) { for (size_t i = 0; i < conns.size(); ++i) if (conns[i].id == id) { conns.erase(conns.begin() + i); return; } }
static Row* row(unsigned id) { for (size_t i = 0; i < conns.size(); ++i) if (conns[i].id == id) return &conns[i]; return 0; }
static int cic_build(void*, unsigned short h, unsigned short id) {
    if (id == 0x80 || id == 0x9A) ++built80;
    jobs.push_back(Job{now + (id == 0x58 || id == 0x2E ? 300 : row(id) ? 50 : 650), false, id, h}); return 1;
}
static int cic_remove(void*, unsigned short h, unsigned short id) {
    if (id == 0x80 || id == 0x9A) { ++removed80; drop(id); }
    if (id == 0x58) assert(!voice_open);          /* FABNavi is closed before its connection goes */
    jobs.push_back(Job{now + 130, true, id, h}); return 1;
}
static unsigned long iba_a(unsigned a) { return (unsigned long)(a == 0x08b9d460UL ? cic_remove : cic_build); }
""" + part("static unsigned long g_audio_table_vptr", "static int audio_listed(") + part("static int audio_listed(", "\n}") + "\n}\n" + part(
    "static int g_speech_have = 0;", "static volatile int g_aux_stop = 0;") + r"""
static int phone_voice;
static int phone_want() { return phone_voice; }
static void voice_gate(int on) { voice_open = on; }
/* Writes the table and tells the plugin when it changed, as the CIC does. */
static void sync() {
    static std::vector<Row> old; bool same = old.size() == conns.size();
    for (size_t i = 0; same && i < old.size(); ++i) same = old[i].id == conns[i].id && old[i].state == conns[i].state;
    table[116] = (unsigned char)conns.size();
    for (size_t i = 0; i < conns.size(); ++i) { *(unsigned short*)(rows + 8 * i) = (unsigned short)conns[i].id; *(unsigned*)(rows + 8 * i + 4) = conns[i].state; }
    *(unsigned*)(table + 100) = readable;
    if (!same) { old = conns; if (tells) audio_table_changed(0, 0); }
}
static unsigned long silent, voiced;
/* 10 ms steps; the plugin's worker looks every 100 ms, as aux_thread. */
static void run(unsigned ms) {
    for (unsigned t = 0; t < ms; t += 10) {
        now += 10;
        for (size_t i = 0; i < jobs.size();) {
            Job j = jobs[i];
            if (now < j.due) { ++i; continue; }
            jobs.erase(jobs.begin() + i);
            if (j.remove) { if ((j.id == 0x58 && !keeps58) || j.id == 0x2E) drop(j.id); }
            else if (!row(j.id)) conns.push_back(Row{j.id, 0});
            sync();                                     /* the CIC reports the table before it answers */
            if (j.remove) speech_result(1, j.h, !(j.id == 0x58 && keeps58));
            else if (!speech_result(0, j.h, 1)) media_result(j.h, 1);
        }
        sync();
        if (now % 100 == 0 && (speech_needs_tick() || dsess_dirty() || g_dsess_reclaim)) { speech_apply(); dsess_apply(); }
        Row* m = row(g_dsess_path == 2 ? 0x9A : 0x80);
        if (!m || m->state) silent += 10;
        if (voice_open && row(0x58)) voiced += 10;
    }
}
/* One prompt of 3 s. Returns the ms without music from its start until 3 s after it; it must be heard itself. */
static unsigned long prompt() {
    silent = voiced = 0; removed80 = built80 = 0;
    phone_voice = 2; run(3000); phone_voice = 0; run(3000);
    assert(voiced >= 2500 && !voice_open && !row(0x58) && g_sp.st == SP_IDLE);
    return silent;
}
static void end_session() { polling = 0; run(4000); assert(!g_dsess_conn && !writer && !row(0x80)); polling = 1; }
static void start(bool shown = true) { g_live_disp = shown; run(6000); g_live_disp = 1; run(1000); }

int main() {
    unsigned char* r = rows; memcpy(table + 132, &r, sizeof r);
    g_audio_table_vptr = 123; *(unsigned long*)table = 123;
    g_dra_mode = 1; g_aa_speech_want = phone_want; g_aa_voice_conn = voice_gate;

    start();
    assert(row(0x80) && media_confirmed());
    for (int i = 0; i < 3; ++i) {
        unsigned long gap = prompt();
        printf("prompt %d: %lu ms without music, 0x80 removed %d times\n", i + 1, gap, removed80);
        fflush(stdout);
        assert(!gap && !removed80 && !built80);
    }

    /* prompts close together: the next one within the hold, during the release, after it */
    silent = voiced = removed80 = 0;
    for (int pause = 200; pause <= 700; pause += 150) { phone_voice = 2; run(2000); phone_voice = 0; run(pause); }
    run(3000); assert(!silent && !removed80 && voiced >= 6500 && !row(0x58));

    /* From here on 0x80 may be silent although it is listed: rebuilt once as before, then left alone again. */
#define REBUILT_ONCE() do { prompt(); assert(removed80 == 1 && row(0x80) && !row(0x80)->state); assert(!prompt() && !removed80); } while (0)

    /* the Assistant: nothing between question and answer, rebuilt after the answer; then the microphone alone */
    removed80 = 0; phone_voice = 1; run(2500); phone_voice = 2; run(3000); assert(!removed80 && voice_open);
    phone_voice = 0; run(3000); assert(removed80 == 1 && row(0x80)); assert(!prompt() && !removed80);
    removed80 = 0; phone_voice = 1; run(2000); phone_voice = 0; run(3000); assert(removed80 == 1 && row(0x80));
    assert(!prompt() && !removed80);

    /* another source muted it and gave it back; took it and gave it back; took it until AA was shown again */
    row(0x80)->state = 1; run(1000); row(0x80)->state = 0; run(1000); REBUILT_ONCE();
    drop(0x80); run(1000); conns.push_back(Row{0x80, 0}); run(1000); REBUILT_ONCE();
    drop(0x80); run(1000); g_dsess_reclaim = 1; run(2000); assert(row(0x80)); REBUILT_ONCE();
    row(0x80)->state = 1; g_dsess_reclaim = 1; run(200); row(0x80)->state = 0; run(2000); REBUILT_ONCE();
    /* AA shown again while 0x80 was ours all the time */
    g_dsess_reclaim = 1; run(2000); assert(!prompt() && !removed80);

    /* still muted when the prompt ends, or the table cannot be read; also when the plugin was not told of a change */
    for (int i = 0; i < 2; ++i) {
        tells = !i; run(9000);
        removed80 = 0; phone_voice = 2; run(3000); row(0x80)->state = 1; phone_voice = 0; run(3000);
        assert(removed80 == 1 && !row(0x80)->state); assert(!prompt() && !removed80);
        readable = false; prompt(); assert(removed80 == 1); readable = true; assert(!prompt() && !removed80);
    }
    tells = true;

    /* the CIC does not let the voice connection go */
    removed80 = 0; keeps58 = true; phone_voice = 2; run(3000); phone_voice = 0; run(3000); assert(removed80 == 1 && row(0x80));
    keeps58 = false; drop(0x58); assert(!prompt() && !removed80);

    /* the CIC was about to sleep and AA stayed hidden for longer than the renewal waits */
    g_live_disp = 0; row(0x80)->state = 1; conns.push_back(Row{0x12, 0}); run(1000); assert(g_renew_seen);
    row(0x80)->state = 0; drop(0x12); run(70000); g_live_disp = 1; run(500); REBUILT_ONCE();

    /* the writer reports a stall: rebuilt at once, flag gone */
    removed80 = 0; stall = true; run(2000); assert(removed80 == 1 && !stall && row(0x80)); run(2000);
    assert(!prompt() && !removed80);

    /* unplugged in the middle of a prompt; the next session misses its startup refresh (picture not shown in time) */
    phone_voice = 2; run(1500); assert(voice_open);
    polling = 0; run(1000); assert(!voice_open && !row(0x58)); phone_voice = 0;
    end_session(); start(false); assert(row(0x80)); REBUILT_ONCE();

    /* the fallback 0x9A + decoder 1 does stop after 0x58: always rebuilt */
    end_session(); aux_fails = 1; start(); assert(g_dsess_path == 2 && row(0x9A));
    for (int i = 0; i < 2; ++i) { prompt(); assert(removed80 == 1 && row(0x9A)); }
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "gap.exe"
    subprocess.run(["g++", "-std=c++11", "-w", "-x", "c++", "-", "-o", str(exe)],
                   input=code.replace("unsigned long", "uintptr_t").replace("%lu", "%zu"), text=True, check=True)
    subprocess.run([str(exe)], check=True)
print("PASS no gap after a prompt on 0x80; rebuilt once when it may be silent, always on 0x9A")

"""The life of the wireless helper: the supervisor and the sessions.

The unit tests hold the parts. This one holds the assembly: the supervisor of
the plugin (which starts the helper and starts it again) and the loop of the
helper (which serves the sessions), driven against a radio that dies and a
helper that exits with every code it can.

It is the test that would have caught the two faults of the car log of run 17:

- The helper sat in the wait for the phone to go for ninety seconds after the
  dongle was unplugged, because the radio was only asked between sessions.
- The wait before the helper was started again never grew, because two places
  moved it and they fought.

Both are in the wiring, not in a part, so they cannot be held by a test of the
parts.
"""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
PLUGIN = (ROOT / "src/plugin/AAPlugin.cpp").read_text()
HELPER = (ROOT / "src/wireless/aawireless.c").read_text()


def between(text, start, end):
    """The part of the source between two marks."""
    return text[text.index(start):text.index(end)]


# The supervisor of the plugin, and the rules it follows.
sup = between(PLUGIN, "/* The exit code of the helper, out of the wait status:",
              "static void* aux_thread(void*) {")

# The decisions of the helper: why a wait ends, and what the helper does when
# the dongle goes.
helper = between(HELPER, "/* Why a wait ends.", "/* ---- the main ---- */")

# The link of the helper: the real functions, so that the guard that keeps a
# failure on the page is the one under test.
link = between(HELPER, "static void link_state(uint32_t state)",
               "/* The plugin stops the helper with a signal.")

# The loop of the helper that serves the sessions.
serve = between(HELPER, "/* The sessions, one after the other",
                "int main(int argc, char **argv)")

# The two threads that carry the bytes of a session. They are part of the
# teardown: the helper ends a session by stopping them and closing the socket
# after them, and that is the part that can hang.
threads = between(HELPER, "/* ---- the TCP side ---- */",
                  "/* ---- the end of a session ---- */")

# The helper has a wl_nap_ms of its own, above the parts that are sliced here.
# The waits of the helper are what the test drives, so the one of the test is
# the one the slices call.
assert "static void wl_nap_ms(int ms)" not in helper
assert "static void wl_nap_ms(int ms)" not in threads
assert "static void wl_nap_ms(int ms)" not in serve

code = r"""
#include <cassert>
#include <stdint.h>
#include <cstdio>
#include <cstring>
#include <cerrno>
#include <map>
#include <string>
#include <pthread.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* The link between the helper and the session, the real header. It has the
 * states of the link, the reasons a helper fails and the codes it exits with. */
extern "C" {
#include "aa_wlan_link.h"
}

/* The tag of the helper's log lines, and the levels they are written at. */
#define TAG "aawl"
#define LOGE(tag, ...) do { } while (0)
#define LOGW(tag, ...) do { } while (0)
#define LOGI(tag, ...) do { } while (0)

/* The task the HMI is asked for. */
enum { TASK_DISPLAY = 1, TASK_AUX = 2 };

/* ---- the world the plugin sees ---- */

/* The RAM flag the helper leaves behind, and the setting on the disk. The
 * flag is in a temporary place, so that the test may unlink it. */
#define AAP_WLAN      "/tmp/aap-wlan-flag"
#define AAP_WLAN_ON   "/tmp/aap-wlan-on"
#define AAP_WLAN_BIN  "/tmp/aawireless"

/* The setting: on or off, as the button leaves it. */
static bool setting_on = false;
/* The clock of the test. */
static long now_ms = 1000;
/* The helper the plugin thinks it has. */
static pid_t g_wlan_pid = 0;
/* The state of the helper, as the shared link holds it. The plugin caches it
 * in g_wlan_state and compares the two: the link is what the helper wrote,
 * the cache is what the plugin last saw. */
static unsigned g_link_state = AA_WLAN_NONE;
static unsigned g_wlan_state = AA_WLAN_NONE;
static volatile int g_wlan_state_new = 0;
/* The tenths of a second since the phone was last asked for. */
static int g_wlan_tick;
/* What the plugin did, so that the test can look. */
static int launches = 0;
static int stops = 0;
/* The helpers that have exited, and the code each of them exited with. */
static std::map<int, int> exit_codes;

/* ---- the world the plugin calls into ---- */

static bool file_exists(const char *p) { (void)p; return setting_on; }
static unsigned wlan_helper_state(void) { return g_link_state; }
static void iba_queue(int) {}
static void alog(const char *) {}
static void alog_val(const char *, int) {}
static void wlan_stop(void) { ++stops; g_wlan_pid = 0; }
static int wlan_launch(void);
static long mono_ms(void) { return now_ms; }

/* The helper is a child that has already exited: the test says with which
 * code. That is what the plugin reads. The real waitpid is not called: the
 * test has no child, and the plugin must not reap one that is not its own.
 *
 * A code below zero is a signal that killed the helper: the wait status of a
 * helper that died that way holds the signal, not a code in the high byte. */
extern "C" int waitpid(pid_t pid, int *status, int options)
{
    (void)options;
    std::map<int, int>::iterator it = exit_codes.find(pid);
    if (it == exit_codes.end()) return 0;
    exit_codes.erase(it);
    *status = (it->second < 0) ? -it->second : (it->second << 8);
    return pid;
}

#define WLAN_BACKOFF_FIRST_MS 5000
#define WLAN_BACKOFF_MAX_MS 60000
static long g_wlan_retry_at = 0;
static long g_wlan_backoff_ms = WLAN_BACKOFF_FIRST_MS;

""" + sup + r"""
/* The helper the supervisor starts: a child that stays until the test says
 * otherwise. */
static int wlan_launch(void)
{
    ++launches;
    g_wlan_pid = 1000 + launches;
    exit_codes[g_wlan_pid] = AA_WLAN_EXIT_STOPPED;
    return 0;
}

/* ---- the world the helper sees ---- */

/* The radio: it can die. */
static int radio_gone = 0;
/* The radio itself, and the state the helper keeps. */
static struct { int unused; } radio_fake;
static void *g_wl = &radio_fake;
static volatile int g_stop = 0;
static int g_sock = -1;
static volatile int g_conn_end = 0;
/* The result of the accept: the phone connects, or the wait times out. */
#define WL_SOCK_ACCEPT_TIMEOUT (-2)
/* The result of a read: the socket is closed, or the wait times out. */
#define WL_SOCK_CLOSED (-1)
/* The address of a peer: the helper does not look at it. */
struct wl_addr { unsigned char storage[128]; unsigned int len; };

/* The time of the helper, as the test counts it. The helper waits between the
 * sessions and between the polls of the radio; every wait is one tick.
 *
 * What happens is set by the test: the radio dies at this tick, the phone
 * leaves at this tick, the plugin stops the helper at this tick. -1: never. */
static int radio_gone_at = -1;
static int phone_gone_at = -1;
static int stop_at = -1;
static int ticks = 0;
/* The phone connects at the next accept. */
static bool phone_connects = false;
static bool accepted = false;
/* The thread that runs the helper: only its waits are counted, the threads of
 * the session wait on the socket and not on the radio. */
static pthread_t helper_thread;

/* The link of the helper, and the state it holds. The real link functions
 * write it, so that the guard against a failure being overwritten is the one
 * under test. The rings are empty: the session is about the decisions, not
 * about the bytes, and the writer of the helper must find nothing to send. */
static aa_wlan_hdr g_link_fake;
static aa_wlan_hdr *g_link = &g_link_fake;

/* The report of a phone that joined the access point and has not opened the
 * projection: a line in the log of the helper, and nothing the decisions of
 * the helper depend on. */
static unsigned long g_sta_up_at;
static int g_sta_wait_logged;
static void phone_wait_report(void) {}

static void apply_events(void)
{
    /* The helper must end: it waits for the radio, not for the keep-alive of
     * the socket. The car log of run 17 shows what happens when it does not:
     * the helper sat there for ninety seconds. The bound here is that wait,
     * and it fails the test rather than hanging it. */
    assert(ticks < 200);
    if ((radio_gone_at >= 0) && (ticks >= radio_gone_at)) {
        radio_gone = 1;
        radio_gone_at = -1;
    }
    if ((phone_gone_at >= 0) && (ticks >= phone_gone_at)) {
        /* The phone closed the connection: the thread of the helper writes the
         * state, as it does in the car. */
        g_link_fake.state = AA_WLAN_PHONE_OUT;
        phone_gone_at = -1;
    }
    if ((stop_at >= 0) && (ticks >= stop_at)) {
        g_stop = 1;
        stop_at = -1;
    }
}

static void wl_nap_ms(int ms);

static int accept_fails = 0;       /* the accept returns an error, not a timeout */
static int wl_sock_accept(int, int, void *)
{
    ++ticks;                       /* the accept waited a second */
    apply_events();
    if (phone_connects && !accepted) {
        accepted = true;
        return 4;                  /* the phone is on the line */
    }
    return accept_fails ? -1 : WL_SOCK_ACCEPT_TIMEOUT;
}
static void wl_sock_tcp_tune(int) {}
/* The socket of the test: the reader waits on it and the writer sends on it.
 * A read that has nothing to give says so, the way a timeout does, and the
 * reader waits again: the socket of the test has no timeout of its own. The
 * shutdown closes it, and the reader then finds out.
 *
 * The test counts the closes: the helper must close the socket of a session
 * after the threads of that session are gone, because a socket that is closed
 * while a thread waits on it stays marked in the socket table of lwIP and the
 * next connection finds the mark there. */
static int sock_closed = 0;
static int sock_closes = 0;
static int thread_joins = 0;
static int closes_before_joins = 0;
static void wl_sock_shutdown(int) { sock_closed = 1; }
static void wl_sock_close(int)
{
    sock_closed = 1;
    ++sock_closes;
    if (thread_joins == 0) {
        ++closes_before_joins;
    }
}

/* The helper joins the threads of a session before it closes the socket of
 * that session. The test counts both, so that it can see a session torn down
 * and not left behind: a socket that is closed while a thread waits on it
 * stays marked in the socket table of lwIP, and the next connection finds the
 * mark there.
 *
 * The join is counted through the linker (--wrap), so that the real one still
 * runs. */
extern "C" int __real_pthread_join(pthread_t th, void **ret);
extern "C" int __wrap_pthread_join(pthread_t th, void **ret)
{
    ++thread_joins;
    return __real_pthread_join(th, ret);
}
static int wl_sock_recv(int, void *, size_t, int)
{
    if (sock_closed) {
        return WL_SOCK_CLOSED;
    }
    wl_nap_ms(1);
    return 0;
}
static int wl_sock_send_all(int, const void *, size_t) { return 0; }
static int wl_wireless_dongle_gone(const void *) { return radio_gone; }
static void wl_nap_ms(int ms)
{
    if (pthread_equal(pthread_self(), helper_thread)) {
        ++ticks;                   /* the helper waited */
        apply_events();
    }
    else {
        /* The threads of the session wait on the socket. They must not spin
         * on the CPU while the test runs. */
        struct timespec t;
        t.tv_sec = 0;
        t.tv_nsec = 1000000L;       /* 1 ms */
        nanosleep(&t, 0);
    }
    (void)ms;
}

""" + link + threads + helper + serve + r"""
/* The sessions of the helper, as the source has them. The loop is driven
 * here with the socket and the radio of the test. */

/* The state of the test before a session: a fresh link, a phone that may come
 * or not, and the events that are to happen. */
static void reset(bool phone, int radio_at, int phone_at, int stop_when)
{
    radio_gone = 0;
    g_stop = 0;
    ticks = 0;
    phone_connects = phone;
    accepted = false;
    accept_fails = 0;
    radio_gone_at = radio_at;
    phone_gone_at = phone_at;
    stop_at = stop_when;
    sock_closed = 0;
    g_link_fake.state = AA_WLAN_RADIO_UP;
    g_link_fake.reason = 0;
    g_link_fake.rx.wpos = g_link_fake.rx.rpos = 0;
    g_link_fake.tx.wpos = g_link_fake.tx.rpos = 0;
}

int main(void)
{
    /* 1. The radio dies under a session: the helper ends at once, and it says
     * why. Before the fix the helper waited for the keep-alive of the socket,
     * which is ninety seconds. */
    reset(true, 2, -1, -1);
    helper_thread = pthread_self();
    int code = helper_serve(3);
    assert(code == AA_WLAN_EXIT_DONGLE_GONE);
    assert(g_link_fake.state == AA_WLAN_FAILED);
    assert(g_link_fake.reason == AA_WLAN_FAIL_NO_DONGLE);

    /* 2. The radio dies while the helper waits for a phone that never comes:
     * the helper ends too, with the same reason. */
    reset(false, 1, -1, -1);
    code = helper_serve(3);
    assert(code == AA_WLAN_EXIT_DONGLE_GONE);
    assert(g_link_fake.state == AA_WLAN_FAILED);
    assert(g_link_fake.reason == AA_WLAN_FAIL_NO_DONGLE);

    /* 2b. The accept itself fails, and the dongle goes under the wait. The
     * helper must end on that path too: an accept that keeps failing is not a
     * reason to sit there for ever, and the radio knows the dongle has gone. */
    reset(false, 1, -1, -1);
    accept_fails = 1;
    code = helper_serve(3);
    assert(code == AA_WLAN_EXIT_DONGLE_GONE);
    assert(g_link_fake.state == AA_WLAN_FAILED);

    /* 3. The plugin stops the helper: the helper ends with the code that
     * says so, and not with the one that says the dongle went.
     *
     * The session that was running is torn down on the way: the threads of it
     * are joined and the socket is closed after them. A socket that is closed
     * while a thread waits on it stays marked in the socket table of lwIP, and
     * the next connection finds the mark there. */
    reset(true, -1, -1, 3);              /* the phone is on the line */
    thread_joins = 0;
    sock_closes = 0;
    closes_before_joins = 0;
    code = helper_serve(3);
    assert(code == AA_WLAN_EXIT_STOPPED);
    assert(g_link_fake.state != AA_WLAN_FAILED);
    assert(g_link_fake.reason != AA_WLAN_FAIL_NO_DONGLE);
    assert(thread_joins == 2);           /* both threads of the session */
    assert(sock_closes == 1);            /* and the socket was closed */
    assert(closes_before_joins == 0);    /* after the threads were gone */

    /* 4. The phone goes: the helper closes the connection and waits for the
     * next one. It does not end: the radio is still up. */
    reset(true, -1, 2, 4);
    code = helper_serve(3);
    assert(code == AA_WLAN_EXIT_STOPPED);                   /* it waited */
    assert(g_link_fake.state == AA_WLAN_PHONE_OUT);       /* for the next phone */
    assert(g_link_fake.state != AA_WLAN_FAILED);          /* and it did not fail */

    /* 5. A failure stays on the page: the thread that ends with the
     * connection writes PHONE_OUT after it, and that must not take the reason
     * off the page. */
    reset(true, 2, -1, -1);
    code = helper_serve(3);
    assert(code == AA_WLAN_EXIT_DONGLE_GONE);
    assert(g_link_fake.state == AA_WLAN_FAILED);
    link_state(AA_WLAN_PHONE_OUT);
    assert(g_link_fake.state == AA_WLAN_FAILED);
    assert(g_link_fake.reason == AA_WLAN_FAIL_NO_DONGLE);

    /* ---- the supervisor of the plugin ---- */

    /* 6. A helper that dies of a broken setup: the plugin waits longer each
     * time, and starts it again when the wait is over. */
    setting_on = true;
    launches = 0;
    stops = 0;
    g_wlan_pid = 0;
    g_wlan_retry_at = 0;
    g_wlan_backoff_ms = WLAN_BACKOFF_FIRST_MS;
    now_ms = 1000;
    /* The setting is on and no helper runs: the supervisor starts one at once. */
    wlan_supervise();
    assert(launches == 1);
    assert(g_wlan_pid > 0);

    /* The helper dies with the code that says the radio did not come up. */
    exit_codes[g_wlan_pid] = AA_WLAN_EXIT_RADIO;
    now_ms += 100;
    wlan_supervise();
    assert(g_wlan_pid == 0);                       /* it is gone */
    assert(g_wlan_retry_at == now_ms + 5000);     /* five seconds: the first try */

    /* The wait is over: the helper starts again, and dies the same way. */
    now_ms = g_wlan_retry_at;
    wlan_supervise();
    assert(launches == 2);
    exit_codes[g_wlan_pid] = AA_WLAN_EXIT_RADIO;
    now_ms += 100;
    wlan_supervise();
    assert(g_wlan_retry_at == now_ms + 10000);    /* ten seconds: the wait grew */

    now_ms = g_wlan_retry_at;
    wlan_supervise();
    assert(launches == 3);
    exit_codes[g_wlan_pid] = AA_WLAN_EXIT_RADIO;
    now_ms += 100;
    wlan_supervise();
    assert(g_wlan_retry_at == now_ms + 20000);    /* twenty seconds */

    now_ms = g_wlan_retry_at;
    wlan_supervise();
    assert(launches == 4);
    exit_codes[g_wlan_pid] = AA_WLAN_EXIT_RADIO;
    now_ms += 100;
    wlan_supervise();
    assert(g_wlan_retry_at == now_ms + 40000);    /* forty seconds */

    now_ms = g_wlan_retry_at;
    wlan_supervise();
    assert(launches == 5);
    exit_codes[g_wlan_pid] = AA_WLAN_EXIT_RADIO;
    now_ms += 100;
    wlan_supervise();
    assert(g_wlan_retry_at == now_ms + 60000);    /* a minute: the top of the ladder */

    now_ms = g_wlan_retry_at;
    wlan_supervise();
    assert(launches == 6);
    exit_codes[g_wlan_pid] = AA_WLAN_EXIT_RADIO;
    now_ms += 100;
    wlan_supervise();
    assert(g_wlan_retry_at == now_ms + 60000);    /* and it stays there */

    /* 7. A helper that got its radio up and then died for a reason of its own:
     * the setup worked, so the ladder starts over. The next try waits five
     * seconds and not the minute that the six failures above left behind.
     *
     * This is what the state of the helper is for: the link keeps the state
     * the dead helper reached, and the radio being up in it says the dongle
     * was there and the access point came up. */
    assert(g_wlan_backoff_ms == WLAN_BACKOFF_MAX_MS);
    /* The next helper is started and gets its radio up: the setup works. */
    now_ms = g_wlan_retry_at;
    wlan_supervise();
    assert(launches == 7);
    g_link_state = AA_WLAN_RADIO_UP;
    /* It is killed for a reason of its own. The setup worked, so the ladder
     * starts over and the next try waits five seconds, not the minute that the
     * six failures above left behind.
     *
     * This is what the state of the helper is for: the link keeps the state
     * the dead helper reached, and the radio being up in it says the dongle
     * was there and the access point came up. */
    exit_codes[g_wlan_pid] = -9;
    now_ms += 100;
    wlan_supervise();
    assert(g_wlan_retry_at == now_ms + 5000);
    assert(g_wlan_backoff_ms == WLAN_BACKOFF_FIRST_MS);

    /* 8. A helper that lost the dongle: the setup is not broken, so the wait
     * starts over at five seconds. */
    now_ms = g_wlan_retry_at;
    wlan_supervise();
    assert(launches == 8);
    exit_codes[g_wlan_pid] = AA_WLAN_EXIT_DONGLE_GONE;
    now_ms += 100;
    wlan_supervise();
    assert(g_wlan_retry_at == now_ms + 5000);

    /* 9. A helper that did not find the dongle: the same, the user puts it
     * back and the helper finds it. */
    now_ms = g_wlan_retry_at;
    wlan_supervise();
    assert(launches == 9);
    exit_codes[g_wlan_pid] = AA_WLAN_EXIT_NO_DONGLE;
    now_ms += 100;
    wlan_supervise();
    assert(g_wlan_retry_at == now_ms + 5000);

    /* 10. A helper killed by a signal: the reason is unknown, so the wait
     * grows. The helper had its radio up, so the setup worked and the ladder
     * starts over: the wait is five seconds, and not the minute that the six
     * failures above left behind.
     *
     * This is the case the state of the helper is for. A helper that never
     * got its radio up grows the ladder as well, and that is what the next
     * case shows. */
    now_ms = g_wlan_retry_at;
    wlan_supervise();
    assert(launches == 10);
    exit_codes[g_wlan_pid] = -9;         /* SIGKILL */
    now_ms += 100;
    wlan_supervise();
    assert(g_wlan_retry_at == now_ms + 5000);
    assert(g_wlan_backoff_ms == WLAN_BACKOFF_FIRST_MS);

    /* 11. A helper that never got its radio up and was killed for a reason
     * of its own: the setup is not known to work, so the wait grows. */
    g_link_state = AA_WLAN_STARTING;      /* it died before the radio came up */
    now_ms = g_wlan_retry_at;
    wlan_supervise();
    assert(launches == 11);
    exit_codes[g_wlan_pid] = -9;         /* SIGKILL */
    now_ms += 100;
    wlan_supervise();
    assert(g_wlan_retry_at == now_ms + 5000);
    assert(g_wlan_backoff_ms == WLAN_BACKOFF_FIRST_MS * 2);

    /* And the next one waits ten seconds: the ladder grew. */
    now_ms = g_wlan_retry_at;
    wlan_supervise();
    assert(launches == 12);
    exit_codes[g_wlan_pid] = -9;         /* SIGKILL again */
    now_ms += 100;
    wlan_supervise();
    assert(g_wlan_retry_at == now_ms + 10000);

    /* 12. The helper served a session and the phone left: the link holds the
     * phone being gone. A helper killed then is not a broken setup either,
     * because the radio was up and the phone had joined. */
    g_link_state = AA_WLAN_PHONE_OUT;
    now_ms = g_wlan_retry_at;
    wlan_supervise();
    assert(launches == 13);
    exit_codes[g_wlan_pid] = -9;         /* SIGKILL */
    now_ms += 100;
    wlan_supervise();
    assert(g_wlan_retry_at == now_ms + 5000);
    assert(g_wlan_backoff_ms == WLAN_BACKOFF_FIRST_MS);

    /* 13. The mode goes off: the helper stops and the ladder starts over, so
     * the user asks again with a fresh try.
     *
     * The ladder is put up first, so that the reset is what brings it down:
     * the mode going off is the only thing that starts it over here. */
    g_wlan_backoff_ms = WLAN_BACKOFF_MAX_MS;
    setting_on = false;
    stops = 0;
    now_ms = g_wlan_retry_at;
    wlan_supervise();
    assert(stops == 1);
    assert(g_wlan_pid == 0);
    assert(g_wlan_retry_at == 0);
    assert(g_wlan_backoff_ms == WLAN_BACKOFF_FIRST_MS);

    /* The user asks again: the helper starts at once. */
    setting_on = true;
    launches = 0;
    exit_codes.clear();
    now_ms += 100;
    wlan_supervise();
    assert(launches == 1);

    /* And a broken setup now waits five seconds, not the minute the last
     * failure left behind. */
    exit_codes[g_wlan_pid] = AA_WLAN_EXIT_RADIO;
    now_ms += 100;
    wlan_supervise();
    assert(g_wlan_retry_at == now_ms + 5000);

    /* 14. The clock wraps. A long is 32 bits on the CIC, and the clock of the
     * helper is one: after twenty-four days of uptime it starts over, and two
     * absolute times compared across that wrap hold a retry back for nearly
     * the whole period. The wait is compared as a difference, and a difference
     * survives the wrap.
     *
     * The values here are the ones a wider long would hold: the deadline is
     * one that the clock passes just after its own wrap. */
    setting_on = true;
    g_wlan_pid = 0;
    exit_codes.clear();
    g_wlan_backoff_ms = WLAN_BACKOFF_FIRST_MS;
    launches = 0;
    {
        const long wrap = 0x100000000L;    /* where the 32 bits start over */
        g_wlan_retry_at = 1000;            /* the deadline, after the wrap */
        now_ms = wrap - 500;               /* the clock, before it */
        wlan_supervise();
        assert(launches == 0);             /* the deadline is the whole wrap ahead */
        now_ms = wrap + 500;               /* past the wrap, not yet at the deadline */
        wlan_supervise();
        assert(launches == 0);
        now_ms = wrap + 1500;              /* the deadline is behind the clock */
        wlan_supervise();
        assert(launches == 1);
    }

    printf("wlan_lifecycle: the helper ends when the radio dies, and the wait grows\n");
    return 0;
}
"""

with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "life.exe"
    subprocess.run(
        ["g++", "-std=c++98", "-Wall", "-Wextra", "-x", "c++", "-",
         "-I", str(ROOT / "src/common"), "-o", str(exe),
         "-Wl,--wrap=pthread_join"],
        input=code.encode(), check=True)
    subprocess.run([str(exe)], check=True)
print("PASS the supervisor and the sessions, against a radio that dies")

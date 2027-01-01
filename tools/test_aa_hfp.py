"""The hands-free profile: the head unit starts the exchange and the phone answers.

The head unit is the hands-free side and the phone is the audio gateway. The
head unit opens the service level connection with AT+BRSF, the phone answers
with its own features and with the acknowledgement, and the last command of
the exchange (AT+CMER) is what tells the phone that the profile is up.

The phone has five seconds for the whole exchange and closes the channel when
it is not over in time, so the test drives it the way the phone does: the
answers come framed with a carriage return and a line feed, and the results of
the phone are of no use to the head unit.
"""
from pathlib import Path
import subprocess
import tempfile

src = Path(__file__).resolve().parents[1] / "src"

code = r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <time.h>

#include "aa_hfp.h"
#include "wl_log.h"

/* The phone's side: what the head unit wrote, and what the phone answers. */
static char out_buf[4096];
static size_t out_len;

/* What the phone has ready to answer. */
static char in_buf[4096];
static size_t in_len, in_pos;

static int feed_read(struct wl_stream *s, uint8_t *b, size_t len, int timeout_ms)
{
    (void)s;
    (void)timeout_ms;
    if (in_pos >= in_len) {
        return 0;
    }
    size_t take = in_len - in_pos;
    if (take > len) {
        take = len;
    }
    memcpy(b, in_buf + in_pos, take);
    in_pos += take;
    return (int)take;
}

static int feed_write(struct wl_stream *s, const uint8_t *b, size_t n)
{
    (void)s;
    if (out_len + n > sizeof out_buf) {
        return -1;
    }
    memcpy(out_buf + out_len, b, n);
    out_len += n;
    return 0;
}

static void feed_close(struct wl_stream *s) { (void)s; }

/* The phone answers, the way its stack frames the answers: a carriage return
 * and a line feed around the result and around the acknowledgement. */
static void phone_says(const char *result)
{
    char line[256];
    size_t n = (size_t)snprintf(line, sizeof line, "\r\n%s\r\n", result);
    memcpy(in_buf + in_len, line, n);
    in_len += n;
    n = (size_t)snprintf(line, sizeof line, "\r\nOK\r\n");
    memcpy(in_buf + in_len, line, n);
    in_len += n;
}

/* The phone answers with the plain acknowledgement, the way it answers the
 * last command of the exchange. */
static void phone_ok(void)
{
    const char *ok = "\r\nOK\r\n";
    size_t n = strlen(ok);
    memcpy(in_buf + in_len, ok, n);
    in_len += n;
}

/* The phone writes a command of its own. */
static void phone_asks(const char *cmd)
{
    size_t n = strlen(cmd);
    memcpy(in_buf + in_len, cmd, n);
    in_len += n;
}

/* Waits until the head unit has written the given text. */
static void waits_for(const char *want)
{
    for (int i = 0; i < 200; i++) {
        if (strstr(out_buf, want) != NULL) {
            return;
        }
        struct timespec ts = {0, 10000000};
        nanosleep(&ts, 0);
    }
    fprintf(stderr, "the head unit wrote [%s], wanted [%s]\n", out_buf, want);
    assert(0);
}

static void reset(void)
{
    out_len = 0;
    out_buf[0] = 0;
    in_len = 0;
    in_pos = 0;
}

int main(void)
{
    struct wl_stream s;

    wl_log_threshold = WL_LOG_DEBUG;
    memset(&s, 0, sizeof s);
    s.read = feed_read;
    s.write = feed_write;
    s.close = feed_close;

    /* 1. The exchange starts at once: the phone has five seconds for it. */
    reset();
    assert(aa_hfp_start(&s) == 0);
    waits_for("AT+BRSF=28");

    /* 2. The phone answers with its own features and the acknowledgement: the
     *    exchange moves on to the indicators. */
    phone_says("+BRSF: 3943");
    waits_for("AT+CIND=?");

    /* 3. The indicators, and then their values. */
    phone_says("+CIND: (\"call\",(0,1)),(\"callsetup\",(0-3))");
    waits_for("AT+CIND?");
    phone_says("+CIND: 0,0");
    waits_for("AT+CMER=3,0,0,1");

    /* 4. The last command of the exchange: the phone opens the service level
     *    connection when it answers it with the acknowledgement. */
    phone_ok();
    waits_for("AT+CMER=3,0,0,1");
    for (int i = 0; i < 50; i++) {
        struct timespec ts = {0, 10000000};
        nanosleep(&ts, 0);
    }
    /* and the head unit says that the profile is up */
    assert(strstr(out_buf, "AT+CMER=3,0,0,1") != NULL);

    /* 5. The phone may ask at any time: it gets an answer. */
    reset();
    phone_asks("AT+CLCC\r");
    waits_for("OK");
    reset();
    phone_asks("AT+CHLD=?\r");
    waits_for("+CHLD: (0,1,2,3)");

    /* 6. A command that comes in two pieces is understood when the line ends. */
    reset();
    phone_asks("AT+CL");
    for (int i = 0; i < 50; i++) {
        struct timespec ts = {0, 10000000};
        nanosleep(&ts, 0);
    }
    assert(out_len == 0);   /* the line is not finished */
    phone_asks("CC\r");
    waits_for("OK");

    aa_hfp_stop();

    printf("aa_hfp: the phone is answered like a car\n");
    return 0;
}
"""


def main():
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        (td / "main.c").write_text(code, encoding="utf-8")
        exe = td / "t"
        r = subprocess.run(
            ["gcc", "-std=gnu99", "-Wall", "-Wextra", "-g", "-O1",
             "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
             "-fno-sanitize-recover=all",
             "-o", str(exe), str(td / "main.c"),
             str(src / "wireless" / "aa_hfp.c"), str(src / "common" / "wl_log.c"),
             "-I", str(src / "wireless"), "-I", str(src / "common")],
            capture_output=True, text=True)
        if r.returncode:
            print(r.stderr)
            return 1
        r = subprocess.run([str(exe)], capture_output=True, text=True,
                           env={"ASAN_OPTIONS": "detect_leaks=1", "PATH": "/usr/bin:/bin"})
        print((r.stdout + r.stderr).strip())
        return r.returncode


if __name__ == "__main__":
    raise SystemExit(main())

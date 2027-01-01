"""The readers of the Bluetooth channels, and the stack they live inside.

A reader of a channel is detached: it ends when its channel does, and it frees
what belongs to it. Its channel lives inside the Bluetooth stack, though, and
the shutdown of the helper may not free the stack while a reader is still in
it. A reader that is woken by a destroy touches a destroyed mutex and freed
memory.

The rule is a count: the reader is counted before it starts and counts itself
out as its last act, and the shutdown waits for the count to reach zero. The
test drives that rule: the wait returns when the readers are done, it waits
for them rather than racing ahead, and it gives up with a word in the log
rather than hanging for ever.

The reader itself is not driven here: it needs the Bluetooth stack and the USB
timeouts of the dongle, which a host does not have. What is held here is the
count that decides when the stack may go.
"""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
HELPER = (ROOT / "src/wireless/aawireless.c").read_text()


def between(text, start, end):
    return text[text.index(start):text.index(end)]


# The count of the readers and the two functions that move it.
counter = between(HELPER, "static pthread_mutex_t g_readers_lock",
                  "static int64_t wl_now_ms(void)")

# The count is only worth what the wiring around it is worth. Two things are
# checked against the source, because they cannot be driven here:
reader = between(HELPER, "static void *rfcomm_reader(void *arg)",
                 "static void on_rfcomm_ready(")
ready = between(HELPER, "static void on_rfcomm_ready(", "/* ---- the TCP side ---- */")

# 1. The reader counts itself out as its last act. The shutdown may free the
#    stack the moment the count reaches zero, so anything it touches after
#    that would be a use after free.
assert reader.index("free(ch)") < reader.index("reader_done()"), "reader_done() before free(ch)"
assert reader.index("reader_done()") < reader.index("return 0;"), "reader_done() not last"

# 2. The count is taken before the thread starts, and given back when the
#    thread cannot start: a reader that starts and ends at once must not count
#    out a thread that was never created.
assert ready.index("++g_readers") < ready.index("pthread_create"), "count taken after the thread starts"
assert "reader_done()" in ready[ready.index("pthread_create"):], "the failed thread does not give the count back"

code = r"""
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

#define TAG "aawl"
#define LOGE(tag, ...) do { fprintf(stderr, "LOGE: "); fprintf(stderr, __VA_ARGS__); \
                            fprintf(stderr, "\n"); } while (0)

""" + counter + r"""
/* The nap of the helper, which the counter waits with. */
static void wl_nap_ms(int ms)
{
    struct timespec t;
    t.tv_sec = ms / 1000;
    t.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&t, 0);
}

static int64_t ms_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* A reader that ends after a while, the way one does when it is woken. */
static void *reader(void *arg)
{
    int ms = (int)(long)arg;
    struct timespec t;
    t.tv_sec = ms / 1000;
    t.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&t, 0);
    reader_done();
    return 0;
}

/* The helper counts a reader before the thread starts. */
static void reader_started(void)
{
    pthread_mutex_lock(&g_readers_lock);
    ++g_readers;
    pthread_mutex_unlock(&g_readers_lock);
}

int main(void)
{
    int64_t t0;
    pthread_t th[3];

    /* 1. No reader: the wait returns at once. */
    g_readers = 0;
    t0 = ms_now();
    readers_wait();
    assert(ms_now() - t0 < 100);

    /* 2. One reader that ends after a moment: the wait waits for it and
     * returns when it is gone, not before. */
    reader_started();
    assert(pthread_create(&th[0], 0, reader, (void *)300L) == 0);
    t0 = ms_now();
    readers_wait();
    assert(g_readers == 0);                 /* the reader counted itself out */
    assert(ms_now() - t0 >= 250);           /* and the wait did wait for it */
    assert(ms_now() - t0 < 1500);           /* and it did not sit there longer */
    pthread_join(th[0], 0);

    /* 3. Three readers that end at different times: the wait returns only
     * when the last one is gone. */
    for (int i = 0; i < 3; i++) {
        reader_started();
        assert(pthread_create(&th[i], 0, reader, (void *)(long)(100 + 150 * i)) == 0);
    }
    t0 = ms_now();
    readers_wait();
    assert(g_readers == 0);
    assert(ms_now() - t0 >= 300);           /* the slowest one, 400 ms, has gone */
    for (int i = 0; i < 3; i++)
        pthread_join(th[i], 0);

    /* 4. A reader that never ends: the wait gives up after its bound and says
     * so, rather than hanging for ever. */
    reader_started();
    t0 = ms_now();
    readers_wait();                         /* the LOGE says the reader is left */
    assert(ms_now() - t0 >= 2900);          /* it did give the readers their time */
    assert(ms_now() - t0 < 4500);           /* and did not hang */
    assert(g_readers == 1);                 /* and it did not lie about the count */
    reader_done();

    printf("aa_bt_reader: the stack waits for the readers of its channels\n");
    return 0;
}
"""

with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "t"
    subprocess.run(["gcc", "-std=gnu99", "-Wall", "-Wextra", "-g", "-O1",
                    "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
                    "-fno-sanitize-recover=all", "-x", "c", "-", "-o", str(exe)],
                   input=code.encode(), check=True)
    subprocess.run([str(exe)], check=True)
print("PASS the reader count: the stack waits, and the wait is bounded")

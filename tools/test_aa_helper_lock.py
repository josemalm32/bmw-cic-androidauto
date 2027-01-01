"""One helper owns the link, and the lock goes when the helper does.

The link between the helper and the session is a ring in shared memory. Two
helpers would reset the rings of each other and drive the dongle at the same
time, and the second one is possible: a helper left behind by a plugin that
died, or two starts too close together.

The rule is a lock on the link's own file, taken before the helper reads or
writes the header. The test drives that rule with real processes, because the
lock is one per process and not one per file descriptor: the second process is
refused, the first one ending — even killed the way the plugin kills it — frees
the link, and a file system without locks leaves the helper running as it does
today.

The wiring is checked against the source as well, because it cannot be driven
here: the claim has to come before the header is touched, and the helper has to
end with the code that says so.
"""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
HELPER = (ROOT / "src/wireless/aawireless.c").read_text()


def between(text, start, end):
    return text[text.index(start):text.index(end)]


# The claim itself, and the function that has to call it first.
claim = between(HELPER, "static int link_claim(int fd)", "static int link_open(void)")
opened = between(HELPER, "static int link_open(void)", "static void link_state(uint32_t state)")

# 1. The claim comes before the header is touched, and before the file is sized:
#    a helper that is refused must leave the rings of the one that holds them
#    alone.
assert opened.index("link_claim(fd)") < opened.index("ftruncate"), "the link is sized before it is claimed"
assert opened.index("link_claim(fd)") < opened.index("h->magic"), "the link is used before it is claimed"

# 2. A refused helper closes what it opened and ends. The fd is closed, and the
#    code that says the shared link could not be opened is the one main returns.
refused = opened[opened.index("link_claim(fd) != 0"):]
assert "close(fd)" in refused[:refused.index("return -1")], "the refused helper does not close the link"
assert "if (link_open() != 0)" in HELPER, "main does not check the link"
assert "AA_WLAN_EXIT_LINK" in HELPER[HELPER.index("if (link_open() != 0)"):][:200], \
    "a helper that cannot claim the link does not say why it ended"

code = r"""
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define TAG "aawl"
#define LOGW(tag, ...) do { fprintf(stderr, "LOGW: "); fprintf(stderr, __VA_ARGS__); \
                            fprintf(stderr, "\n"); } while (0)

""" + claim + r"""
/* A process that tries the claim and exits with 0 when it got it and 1 when it
 * was refused: the lock is one per process, so it has to be another process. */
static int claim_in_child(const char *path)
{
    pid_t pid = fork();
    int st = 0;
    assert(pid >= 0);
    if (pid == 0) {
        int fd = open(path, O_RDWR);
        int rc = (fd >= 0) ? link_claim(fd) : 2;
        _exit(rc == 0 ? 0 : 1);
    }
    assert(waitpid(pid, &st, 0) == pid);
    assert(WIFEXITED(st));
    return WEXITSTATUS(st);
}

int main(void)
{
    char path[] = "/tmp/aa-helper-lock-XXXXXX";
    int fd;

    fd = mkstemp(path);
    assert(fd >= 0);
    close(fd);

    /* 1. The first helper claims the link. */
    fd = open(path, O_RDWR);
    assert(fd >= 0);
    assert(link_claim(fd) == 0);

    /* 2. A second one, in a process of its own, is refused. */
    assert(claim_in_child(path) == 1);

    /* The first one lets go the way a helper does when it ends. */
    close(fd);

    /* 3. The lock goes with the process that holds it, however it ends. The
     * helper is killed with SIGKILL, the way the plugin kills one that will not
     * stop, and the link is free at once: a lock left behind would need the
     * user to reboot the car. */
    {
        int ready[2];
        pid_t pid;
        char c = 0;
        int st = 0;
        assert(pipe(ready) == 0);
        pid = fork();
        assert(pid >= 0);
        if (pid == 0) {
            int f = open(path, O_RDWR);
            if (f < 0 || link_claim(f) != 0) _exit(2);
            if (write(ready[1], "x", 1) != 1) _exit(3);
            pause();                    /* holds the link until it is killed */
            _exit(0);
        }
        assert(read(ready[0], &c, 1) == 1);   /* it holds the link now */
        assert(claim_in_child(path) == 1);   /* and somebody else cannot have it */
        kill(pid, SIGKILL);
        assert(waitpid(pid, &st, 0) == pid);
        close(ready[0]);
        close(ready[1]);
    }
    assert(claim_in_child(path) == 0);       /* the lock went with the process */

    /* 4. Where the file system has no locks the helper goes on without one and
     * says so: the claim is an addition, not a dependency. A pipe has no
     * locks. */
    {
        int p[2];
        assert(pipe(p) == 0);
        assert(link_claim(p[0]) == 0);
        close(p[0]);
        close(p[1]);
    }

    unlink(path);
    printf("aa_helper_lock: one helper owns the link, and a killed one leaves it\n");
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
print("PASS the helper lock: one owner, and it goes with the process")

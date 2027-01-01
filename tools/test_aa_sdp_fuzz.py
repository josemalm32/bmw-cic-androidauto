"""The Bluetooth SDP server must survive whatever the phone sends.

The phone queries the SDP server of the car to find the Android Auto service.
The query is data from the phone: it can be malformed, cut short, or a search
for a UUID the server does not have. The server must answer without reading or
writing outside its buffers, and it must not write more than the caller gave
room for.

The harness feeds the server random and adversarial requests and checks it with
the address and undefined behaviour sanitizers.
"""
from pathlib import Path
import subprocess
import tempfile

src = Path(__file__).resolve().parents[1] / "src"

code = r"""
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include "bt_sdp.h"

static uint64_t g_seed = 0xfeedfacecafebeefull;

static uint32_t rnd(void)
{
    g_seed = g_seed * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(g_seed >> 33);
}

/* The server must never write more than out_cap bytes. The buffer is on the
 * heap and is exactly out_cap bytes long, so the sanitizer sees a write past
 * the end: the room the caller gave is the room the server may use. */
static uint8_t *out;

int main(void)
{
    uint8_t req[1024];
    int round;

    /* 1. Random requests. */
    for (round = 0; round < 20000; round++) {
        size_t n = 1 + rnd() % 200u;
        size_t cap = 64 + rnd() % 512u;
        out = malloc(cap);
        assert(out);
        for (size_t i = 0; i < n; i++)
            req[i] = (uint8_t)rnd();
        size_t got = bt_sdp_server_handle(req, n, out, cap);
        assert(got <= cap);           /* the answer fits in the room given */
        free(out);
    }

    /* 2. The three request types the server knows, with the fields of each. */
    for (round = 0; round < 5000; round++) {
        size_t o = 0;
        size_t n;
        uint16_t tid = (uint16_t)rnd();
        req[o++] = (uint8_t)(2 + rnd() % 3u); /* the request type */
        req[o++] = (uint8_t)(tid >> 8);
        req[o++] = (uint8_t)tid;
        size_t plen_at = o;
        o += 2;
        /* a service search pattern: a sequence with one element */
        req[o++] = 0x35;
        req[o++] = (uint8_t)(1 + rnd() % 20u);
        req[o++] = (uint8_t)(0x1c);
        for (size_t i = 0; i < 16; i++)
            req[o++] = (uint8_t)rnd();
        /* the count */
        req[o++] = (uint8_t)rnd();
        req[o++] = (uint8_t)rnd();
        /* the attribute list, sometimes */
        if (rnd() & 1u) {
            req[o++] = 0x35;
            req[o++] = (uint8_t)(rnd() % 8u);
            for (size_t i = 0; i < 6; i++)
                req[o++] = (uint8_t)rnd();
        }
        req[o++] = (uint8_t)rnd();     /* the continuation state */
        req[o++] = (uint8_t)rnd();
        req[plen_at] = (uint8_t)(o - plen_at - 2);
        req[plen_at + 1] = 0;
        n = o;
        size_t cap = 64 + rnd() % 512u;
        out = malloc(cap);
        assert(out);
        size_t got = bt_sdp_server_handle(req, n, out, cap);
        assert(got <= cap);
        free(out);
    }

    /* 3. A request whose length field claims more than was sent. */
    {
        req[0] = 0x02;
        req[1] = 0;
        req[2] = 1;
        req[3] = 0xff;   /* 255 bytes claimed */
        req[4] = 0xff;
        memset(req + 5, 0, 16);
        out = malloc(512);
        assert(out);
        size_t got = bt_sdp_server_handle(req, 21, out, 512);
        assert(got <= 512);
        free(out);
    }

    /* 4. The smallest and the emptiest requests. */
    {
        out = malloc(512);
        assert(out);
        bt_sdp_server_handle(req, 0, out, 512);
        bt_sdp_server_handle(req, 1, out, 512);
        bt_sdp_server_handle(req, 5, out, 512);
        free(out);
        out = malloc(1);
        assert(out);
        bt_sdp_server_handle(req, 5, out, 0);       /* no room */
        bt_sdp_server_handle(req, 5, out, 1);
        free(out);
    }

    printf("bt_sdp fuzz: the server survived random and broken queries\n");
    return 0;
}
"""


def main():
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        (td / "main.c").write_text(code, encoding="utf-8")
        exe = td / "t"
        flags = ["-std=gnu99", "-Wall", "-Wextra", "-g", "-O1",
                 "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
                 "-fno-sanitize-recover=all"]
        r = subprocess.run(
            ["gcc"] + flags + ["-o", str(exe), str(td / "main.c"),
                               str(src / "bt" / "bt_sdp.c"), "-I", str(src / "bt")],
            capture_output=True, text=True)
        if r.returncode:
            print(r.stderr)
            return 1
        if r.stderr.strip():
            print(r.stderr.strip())
        r = subprocess.run([str(exe)], capture_output=True, text=True,
                           env={"ASAN_OPTIONS": "detect_leaks=1", "PATH": "/usr/bin:/bin"})
        print((r.stdout + r.stderr).strip())
        return r.returncode


if __name__ == "__main__":
    raise SystemExit(main())

"""The wireless projection protocol must survive whatever the phone sends.

The bytes over the Bluetooth link come from the phone: a phone with a different
idea of the protocol, a phone that is cut off mid-message, a phone that sends
rubbish. The parser must not read past the buffer, must not write past it, must
not leak and must not spin.

The harness feeds the parser random and adversarial input and checks that it
stays inside its buffers. It is compiled with the address and undefined
behaviour sanitizers, so an out-of-bounds access or a bad shift fails the test.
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
#include "aa_wpp.h"

/* A deterministic generator, so a failure is reproducible. */
static uint64_t g_seed = 0x123456789abcdefull;

static uint32_t rnd(void)
{
    g_seed = g_seed * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(g_seed >> 33);
}

static uint8_t sent[8192];
static size_t sent_n;
static int send_cb(void *user, const uint8_t *b, size_t n)
{
    (void)user;
    if (sent_n + n > sizeof sent)
        return -1;
    memcpy(sent + sent_n, b, n);
    sent_n += n;
    return (int)n;
}

int main(void)
{
    struct aa_wpp_cfg cfg;
    uint8_t buf[1024];
    int round;

    memset(&cfg, 0, sizeof cfg);
    cfg.ssid = "BMW CIC";
    cfg.bssid = "02:43:49:43:88:21";
    cfg.passphrase = "0123456789abcdef";
    cfg.channel = 36;
    cfg.ip_address = "192.168.50.1";
    cfg.port = WPP_PROJECTION_PORT;
    cfg.send = send_cb;

    /* 1. Random bytes, in random chunks. The parser may answer or refuse, but
     *    it must never read or write outside its buffers. */
    for (round = 0; round < 20000; round++) {
        struct aa_wpp *w = aa_wpp_create(&cfg);
        size_t total = rnd() % 200u;
        size_t off = 0;
        assert(w);
        while (off < total) {
            size_t chunk = 1 + rnd() % 64u;
            if (chunk > total - off)
                chunk = total - off;
            for (size_t i = 0; i < chunk; i++)
                buf[i] = (uint8_t)rnd();
            aa_wpp_feed(w, buf, chunk);
            off += chunk;
        }
        aa_wpp_destroy(w);
    }

    /* 2. Frames with a length that does not match the bytes. */
    for (round = 0; round < 5000; round++) {
        struct aa_wpp *w = aa_wpp_create(&cfg);
        uint16_t len = (uint16_t)rnd();
        uint16_t type = (uint16_t)rnd();
        size_t n;
        buf[0] = (uint8_t)(len >> 8);
        buf[1] = (uint8_t)len;
        buf[2] = (uint8_t)(type >> 8);
        buf[3] = (uint8_t)type;
        n = 4 + (rnd() % 100u);
        if (n > sizeof buf)
            n = sizeof buf;
        for (size_t i = 4; i < n; i++)
            buf[i] = (uint8_t)rnd();
        aa_wpp_feed(w, buf, n);
        aa_wpp_destroy(w);
    }

    /* 3. A frame that claims to be longer than the buffer that holds it. */
    {
        struct aa_wpp *w = aa_wpp_create(&cfg);
        buf[0] = 0xff;
        buf[1] = 0xff;              /* 65535 bytes claimed */
        buf[2] = 0;
        buf[3] = WPP_WIFI_SETUP_INFO;
        memset(buf + 4, 0xaa, sizeof buf - 4);
        assert(aa_wpp_feed(w, buf, sizeof buf) < 0);   /* refused */
        aa_wpp_destroy(w);
    }

    /* 4. A protobuf message with a field number that does not fit, and with a
     *    length that runs past the end of the frame. */
    for (round = 0; round < 5000; round++) {
        struct aa_wpp *w = aa_wpp_create(&cfg);
        size_t n = 4;
        uint16_t len = (uint16_t)(1 + rnd() % 60u);
        buf[2] = 0;
        buf[3] = (uint8_t)(1 + rnd() % 11u);
        for (size_t i = 0; i < len; i++)
            buf[4 + i] = (uint8_t)rnd();
        n = 4 + len;
        aa_wpp_feed(w, buf, n);
        aa_wpp_destroy(w);
    }

    /* 5. A varint that never ends. */
    {
        struct aa_wpp *w = aa_wpp_create(&cfg);
        size_t n = 4;
        buf[2] = 0;
        buf[3] = WPP_WIFI_VERSION_RESPONSE;
        for (size_t i = 0; i < 60; i++)
            buf[4 + i] = 0xff;      /* every byte says "more" */
        n = 4 + 60;
        aa_wpp_feed(w, buf, n);
        aa_wpp_destroy(w);
    }

    /* 6. The same bytes many times over: the parser must not grow without end. */
    {
        struct aa_wpp *w = aa_wpp_create(&cfg);
        for (round = 0; round < 1000; round++) {
            memset(buf, 0, sizeof buf);
            buf[0] = 0;
            buf[1] = 8;
            buf[2] = 0;
            buf[3] = WPP_WIFI_PING_REQUEST;
            buf[4] = 0x08;          /* field 1, varint */
            buf[5] = 0xff;
            buf[6] = 0xff;
            buf[7] = 0xff;
            buf[8] = 0xff;
            buf[9] = 0xff;
            buf[10] = 0xff;
            buf[11] = 0xff;
            buf[12] = 0x01;
            aa_wpp_feed(w, buf, 13);
        }
        aa_wpp_destroy(w);
    }

    printf("aa_wpp fuzz: the parser survived random and broken frames\n");
    return 0;
}
"""


def main():
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        (td / "main.c").write_text(code, encoding="utf-8")
        exe = td / "t"
        # The sanitizers: an out-of-bounds access or a bad shift fails the test.
        flags = ["-std=gnu99", "-Wall", "-Wextra", "-g", "-O1",
                 "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
                 "-fno-sanitize-recover=all"]
        r = subprocess.run(
            ["gcc"] + flags + ["-o", str(exe), str(td / "main.c"),
                               str(src / "wireless" / "aa_wpp.c"), str(src / "common" / "wl_log.c"),
                               "-I", str(src / "wireless"), "-I", str(src / "common")],
            capture_output=True, text=True)
        if r.returncode:
            print(r.stderr)
            return 1
        if r.stderr.strip():
            print(r.stderr.strip())
        r = subprocess.run([str(exe)], capture_output=True, text=True,
                           env={"ASAN_OPTIONS": "detect_leaks=1", "PATH": "/usr/bin:/bin"})
        out = (r.stdout + r.stderr).strip()
        print(out)
        return r.returncode


if __name__ == "__main__":
    raise SystemExit(main())

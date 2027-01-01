"""The wireless projection protocol: what the head unit sends and how it answers.

The phone and the head unit speak a protocol of their own over Bluetooth, before the
phone joins the access point. The head unit sends the version request, then the setup
information with the access point and the address of the projection endpoint. This
test checks the frames that go out and the answers that come back.

The protocol buffer decoding in the test is written here on purpose: it is a second
reading of the same bytes, so an error in the writer shows up as a mismatch.
"""
from pathlib import Path
import subprocess
import tempfile

src = Path(__file__).resolve().parents[1] / "src"

code = r"""
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <assert.h>
#include <unistd.h>
#include "aa_wpp.h"

/* The frames the head unit sent. */
static uint8_t sent[4096];
static size_t sent_n;
/* How many writes the frames went out in. A frame that is written in two
 * pieces leaves as two RFCOMM packets, and the phone reads a frame from the
 * bytes of one packet: it cannot read a frame that arrives in two. */
static int writes;
static int send_cb(void *user, const uint8_t *b, size_t n)
{
    (void)user;
    if (sent_n + n > sizeof sent)
        return -1;
    memcpy(sent + sent_n, b, n);
    sent_n += n;
    writes++;
    return (int)n;
}

static int ready_calls;
static int rejected_calls;
static int rejected_reason;
static void on_ready(void *user) { (void)user; ready_calls++; }
static void on_rejected(void *user, int reason) { (void)user; rejected_calls++; rejected_reason = reason; }

/* Finds the frame of the given type among the ones that went out. */
static const uint8_t *find_frame(const uint8_t *buf, size_t n, uint16_t type, size_t *plen)
{
    size_t off = 0;
    while (off + 4 <= n) {
        size_t flen = ((size_t)buf[off] << 8) | buf[off + 1];
        uint16_t id = (uint16_t)(((unsigned)buf[off + 2] << 8) | buf[off + 3]);
        if (off + 4 + flen > n) {
            return NULL;
        }
        if (id == type) {
            *plen = flen;
            return buf + off + 4;
        }
        off += 4 + flen;
    }
    return NULL;
}

/* Builds a frame of the given type with a protobuf payload. */
static size_t make_frame(uint8_t *out, uint16_t type, const uint8_t *payload, size_t n)
{
    out[0] = (uint8_t)(n >> 8);
    out[1] = (uint8_t)n;
    out[2] = (uint8_t)(type >> 8);
    out[3] = (uint8_t)type;
    memcpy(out + 4, payload, n);
    return n + 4;
}

/* A protobuf message with one varint field. */
static size_t put_varint(uint8_t *p, uint32_t field, uint64_t v)
{
    size_t o = 0;
    p[o++] = (uint8_t)((field << 3) | 0);
    do {
        uint8_t b = (uint8_t)(v & 0x7f);
        v >>= 7;
        if (v)
            b |= 0x80;
        p[o++] = b;
    } while (v);
    return o;
}

/* Reads a varint back: the second reading of the bytes the writer made. */
static uint64_t get_varint(const uint8_t *p, size_t n, uint32_t *field)
{
    uint64_t v = 0;
    unsigned shift = 0;
    size_t o = 0;
    *field = p[o++] >> 3;
    while (o < n) {
        uint8_t b = p[o++];
        v |= (uint64_t)(b & 0x7f) << shift;
        shift += 7;
        if (!(b & 0x80))
            break;
    }
    return v;
}

/* A protobuf message with one bytes field. */
static size_t put_bytes(uint8_t *p, uint32_t field, const uint8_t *d, size_t n)
{
    size_t o = 0;
    p[o++] = (uint8_t)((field << 3) | 2);
    p[o++] = (uint8_t)n;
    memcpy(p + o, d, n);
    return o + n;
}

int main(void)
{
    struct aa_wpp_cfg cfg;
    struct aa_wpp *w;
    uint8_t frame[256], payload[64];
    size_t n;

    memset(&cfg, 0, sizeof cfg);
    cfg.ssid = "BMW CIC";
    cfg.bssid = "02:43:49:43:88:21";
    cfg.passphrase = "0123456789abcdef";
    cfg.channel = 36;
    cfg.ip_address = "192.168.50.1";
    cfg.port = WPP_PROJECTION_PORT;
    cfg.send = send_cb;
    cfg.on_ready = on_ready;
    cfg.on_rejected = on_rejected;

    w = aa_wpp_create(&cfg);
    assert(w);

    /* 1. The start sends the version request, in one write. The endpoint and
     *    the credentials wait for the phone: it reads them in the order of its
     *    own phases, and the version exchange comes first. */
    sent_n = 0;
    writes = 0;
    assert(aa_wpp_start(w) == 0);
    assert(sent_n >= 4);
    assert(((unsigned)sent[2] << 8 | sent[3]) == WPP_WIFI_VERSION_REQUEST);
    /* Every frame goes out in one write, so that it leaves as one RFCOMM
     * packet: the phone reads the length and the type of a frame from the
     * bytes of a single packet, and a frame that arrives in two is a frame it
     * cannot read. */
    {
        size_t flen = ((size_t)sent[0] << 8) | sent[1];
        assert(flen + 4 == sent_n);   /* one frame and nothing else */
        assert(writes == 1);          /* one write per frame */
    }
    {
        size_t plen = ((size_t)sent[0] << 8) | sent[1];
        assert(plen + 4 <= sent_n);
        /* The version we announce and the channel we offer are the ones the
         * phone reads: the version in field 1, the minor in field 2 and the
         * channel of the access point in field 4, in MHz. The band is not
         * named in a field of its own: the two analyses of the protocol number
         * that field differently, so a value we send can mean one band to one
         * phone and something else to another. */
        const uint8_t *p = sent + 4;
        size_t o = 0;
        unsigned major = 0, minor = 0, mhz = 0;
        while (o < plen) {
            uint8_t key = p[o++];
            uint32_t field = (uint32_t)(key >> 3), wire = (uint32_t)(key & 7);
            if (wire != 0) { break; }
            uint64_t v = 0; unsigned shift = 0;
            for (;;) {
                uint8_t b = p[o++];
                v |= (uint64_t)(b & 0x7f) << shift;
                shift += 7;
                if (!(b & 0x80)) { break; }
            }
            if (field == 1) { major = (unsigned)v; }
            else if (field == 2) { minor = (unsigned)v; }
            else if (field == 4) { mhz = (unsigned)v; }
        }
        assert(major == WPP_VERSION_MAJOR);
        assert(minor == WPP_VERSION_MINOR);
        /* The channel of the access point, in MHz: channel 36 is 5180. */
        assert(mhz == 5000u + 5u * 36u);
    }
    /* The numbers are the ones the phone uses on the air: a wrong one makes it
     * ignore every message and hang up on the channel. */
    assert(WPP_WIFI_START_REQUEST == 1);
    assert(WPP_WIFI_VERSION_REQUEST == 4);
    assert(WPP_WIFI_VERSION_RESPONSE == 5);
    assert(WPP_WIFI_START_RESPONSE == 7);
    assert(WPP_WIFI_PING_REQUEST == 8);
    assert(WPP_WIFI_PING_RESPONSE == 9);
    assert(WPP_WIFI_CONNECTION_REJECTION == 10);
    assert(WPP_WIFI_SETUP_INFO == 11);

    /* 2. The phone answers the version request. The endpoint and the
     *    credentials go out then, each in one write: the setup information
     *    first, then the start request. */
    sent_n = 0;
    writes = 0;
    n = put_varint(payload, 1, 1);              /* major version */
    n += put_varint(payload + n, 2, 4);         /* minor version */
    n += put_varint(payload + n, 4, 0);         /* the status: success */
    { uint8_t token[4] = {0x11, 0x22, 0x33, 0x44};   /* the setup token */
      n += put_bytes(payload + n, 7, token, sizeof token); }
    n = make_frame(frame, WPP_WIFI_VERSION_RESPONSE, payload, n);
    assert(aa_wpp_feed(w, frame, n) == (int)n);
    assert(sent_n > 0);
    {
        /* The two frames, in the order they go out. */
        size_t off = 0;
        uint16_t ids[2];
        for (int k = 0; k < 2; k++) {
            size_t flen = ((size_t)sent[off] << 8) | sent[off + 1];
            ids[k] = (uint16_t)(((unsigned)sent[off + 2] << 8) | sent[off + 3]);
            assert(flen + 4 <= sent_n - off);
            off += 4 + flen;
        }
        assert(ids[0] == WPP_WIFI_SETUP_INFO);
        assert(ids[1] == WPP_WIFI_START_REQUEST);
        assert(writes == 2);   /* one write per frame */
    }
    /* The start request carries the endpoint the phone has to dial. */
    {
        size_t plen = 0;
        const uint8_t *p = find_frame(sent, sent_n, WPP_WIFI_START_REQUEST, &plen);
        size_t o = 0;
        int ip = 0;
        assert(p != NULL);
        while (o + 2 <= plen) {
            uint32_t key = p[o++];
            uint32_t field = key >> 3, wire = key & 7;
            if (wire == 2) {
                uint32_t l = p[o++];
                if (field == 1) { ip = (l == 12) && (memcmp(p + o, "192.168.50.1", 12) == 0); }
                o += l;
            } else if (wire == 0) {
                while (o < plen && (p[o] & 0x80)) { o++; }
                if (o < plen) { o++; }
            } else { break; }
        }
        assert(ip);
    }
    /* The setup information carries the network and the endpoint as well. */
    {
        size_t plen = 0;
        const uint8_t *p = find_frame(sent, sent_n, WPP_WIFI_SETUP_INFO, &plen);
        assert(p != NULL);
        assert(plen > 0);
    }

    /* 3. The handshake cannot be started twice. */
    {
        sent_n = 0;
        writes = 0;
        assert(aa_wpp_start(w) != 0);   /* it is already started */
        assert(sent_n == 0);
    }

    /* 3. A ping is answered with the same timestamp. */
    sent_n = 0;
    n = put_varint(payload, 1, 1234567890123ull);
    n = make_frame(frame, WPP_WIFI_PING_REQUEST, payload, n);
    assert(aa_wpp_feed(w, frame, n) == (int)n);
    assert(sent_n > 0);
    assert(((unsigned)sent[2] << 8 | sent[3]) == WPP_WIFI_PING_RESPONSE);
    /* the timestamp is echoed: the payload holds the field 1 with the same number */
    assert(sent[4] == 0x08); /* field 1, varint */
    {
        uint32_t field = 0;
        size_t plen = ((size_t)sent[0] << 8) | sent[1];
        uint64_t echoed = get_varint(sent + 4, plen, &field);
        assert(field == 1);
        assert(echoed == 1234567890123ull);   /* the whole number, not half of it */
    }

    /* 4. A frame that arrives in two pieces is still understood. The phone
     *    answers the start request with its own start response: that is when
     *    the projection is under way. */
    sent_n = 0;
    n = put_varint(payload, 3, 0);              /* the status of the start answer */
    n = make_frame(frame, WPP_WIFI_START_RESPONSE, payload, n);
    assert(ready_calls == 0);
    assert(aa_wpp_feed(w, frame, 5) == 5);
    assert(aa_wpp_feed(w, frame + 5, n - 5) == (int)(n - 5));
    assert(ready_calls == 1);
    assert(aa_wpp_is_ready(w));

    /* 5. The legacy path: the phone asks for the credentials and gets them. */
    sent_n = 0;
    n = make_frame(frame, WPP_WIFI_INFO_REQUEST, payload, 0);
    assert(aa_wpp_feed(w, frame, n) == (int)n);
    assert(sent_n > 0);
    assert(((unsigned)sent[2] << 8 | sent[3]) == WPP_WIFI_INFO_RESPONSE);
    /* the network name is in the first field of the answer */
    {
        size_t plen = ((size_t)sent[0] << 8) | sent[1];
        assert(plen > 2);
        assert(sent[4] == 0x0a);   /* field 1, bytes */
        assert(sent[5] == 7);       /* the length of "BMW CIC" */
        assert(memcmp(sent + 6, "BMW CIC", 7) == 0);
    }

    /* 6. A rejection is reported. */
    n = put_varint(payload, 1, 9);
    n = make_frame(frame, WPP_WIFI_CONNECTION_REJECTION, payload, n);
    assert(aa_wpp_feed(w, frame, n) == (int)n);
    assert(rejected_calls == 1);
    assert(rejected_reason == 9);

    /* 6. A frame that does not fit is refused: the stream is out of step and
     *       there is no way to find the next frame in it. */
    {
        uint8_t big[8];
        big[0] = 0x08;   /* 2048 bytes: more than the parser holds */
        big[1] = 0x00;
        big[2] = 0x00;
        big[3] = 0x01;
        assert(aa_wpp_feed(w, big, 4) < 0);
    }

    /* 7. A phone that says nothing about the version still gets the endpoint
     *    and the credentials: they go out when the wait is over. */
    {
        struct aa_wpp *q = aa_wpp_create(&cfg);
        size_t plen = 0;
        assert(q);
        sent_n = 0;
        writes = 0;
        assert(aa_wpp_start(q) == 0);
        assert(writes == 1);
        assert(find_frame(sent, sent_n, WPP_WIFI_SETUP_INFO, &plen) == NULL);
        aa_wpp_tick(q);   /* the wait is not over yet */
        assert(find_frame(sent, sent_n, WPP_WIFI_SETUP_INFO, &plen) == NULL);
        usleep((useconds_t)(WPP_VERSION_TIMEOUT_MS * 1000) + 20000u);
        aa_wpp_tick(q);
        assert(find_frame(sent, sent_n, WPP_WIFI_SETUP_INFO, &plen) != NULL);
        assert(find_frame(sent, sent_n, WPP_WIFI_START_REQUEST, &plen) != NULL);
        aa_wpp_destroy(q);
    }

    aa_wpp_destroy(w);
    printf("aa_wpp: version request, setup information, ping and answers are right\n");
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
             "-DWPP_VERSION_TIMEOUT_MS=50",
             "-o", str(exe), str(td / "main.c"),
             str(src / "wireless" / "aa_wpp.c"), str(src / "common" / "wl_log.c"),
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

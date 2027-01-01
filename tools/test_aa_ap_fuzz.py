"""The access point must survive whatever the phone sends over the air.

The phone sends raw 802.11 frames to the access point: probe requests,
authentication, association, the four-way handshake, data frames, block ack
requests, and whatever else it feels like sending. Every one of those frames is
parsed by the access point, and a mistake there is a mistake in the car.

The harness feeds the access point random and adversarial frames and checks it
with the address and undefined behaviour sanitizers. The radio is a set of
stubs: the harness tests the parsing, not the hardware.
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
#include "wl_ap_mlme.h"

static uint64_t g_seed = 0x0badc0ffee0ddf00ull;

static uint32_t rnd(void)
{
    g_seed = g_seed * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(g_seed >> 33);
}

/* ---- the radio: stubs that do nothing ---- */

static int tx_80211(void *user, const struct rtl8821c_tx_meta *m, const uint8_t *f, size_t n)
{
    (void)user; (void)m; (void)f; (void)n;
    return 0;
}
static int cam_set_key(void *user, uint8_t i, uint8_t k, int g, const uint8_t a[6], const uint8_t key[16])
{
    (void)user; (void)i; (void)k; (void)g; (void)a; (void)key;
    return 0;
}
static int cam_clear_key(void *user, uint8_t i) { (void)user; (void)i; return 0; }
static int sta_ra_init(void *user, uint8_t id, uint8_t bw, int vht, int sgi)
{
    (void)user; (void)id; (void)bw; (void)vht; (void)sgi;
    return 0;
}
static int sta_media_status(void *user, uint8_t id, int c) { (void)user; (void)id; (void)c; return 0; }
static void rx_eth(void *user, const uint8_t *f, size_t n) { (void)user; (void)f; (void)n; }
static void rand_bytes(void *user, uint8_t *o, size_t n) { memset(o, 0x5a, n); (void)user; }
static void on_sta_authorized(void *user, const uint8_t m[6]) { (void)user; (void)m; }
static void on_sta_disconnected(void *user, const uint8_t m[6], int why) { (void)user; (void)m; (void)why; }
static int beacon_changed(void *user) { (void)user; return 0; }

static struct wl_ap_mlme *ap_new(void)
{
    struct wl_ap_mlme *ap = calloc(1, sizeof *ap);
    struct wl_ap_mlme_cfg cfg;
    struct wl_ap_mlme_ops ops;
    assert(ap);
    memset(&cfg, 0, sizeof cfg);
    memset(&ops, 0, sizeof ops);
    memcpy(cfg.bssid, "\x02\x43\x49\x43\x88\x21", 6);
    snprintf(cfg.ssid, sizeof cfg.ssid, "%s", "BMW CIC");
    memset(cfg.pmk, 0x11, sizeof cfg.pmk);
    memset(cfg.gtk, 0x22, sizeof cfg.gtk);
    cfg.channel = 36;
    cfg.bw_mhz = 40;
    cfg.sta_idle_timeout_ms = 15000;
    ops.tx_80211 = tx_80211;
    ops.cam_set_key = cam_set_key;
    ops.cam_clear_key = cam_clear_key;
    ops.sta_ra_init = sta_ra_init;
    ops.sta_media_status = sta_media_status;
    ops.rx_eth = rx_eth;
    ops.rand_bytes = rand_bytes;
    ops.on_sta_authorized = on_sta_authorized;
    ops.on_sta_disconnected = on_sta_disconnected;
    ops.beacon_changed = beacon_changed;
    ops.user = 0;
    wl_ap_mlme_init(ap, &cfg, &ops);
    return ap;
}

int main(void)
{
    uint8_t frame[512];
    struct rtl8821c_rx_info rx;
    int round;

    /* 1. Random frames of every length. */
    for (round = 0; round < 8000; round++) {
        struct wl_ap_mlme *ap = ap_new();
        size_t n = rnd() % sizeof frame;
        for (size_t i = 0; i < n; i++)
            frame[i] = (uint8_t)rnd();
        memset(&rx, 0, sizeof rx);
        rx.pkt_len = (uint16_t)n;
        wl_ap_mlme_rx_80211(ap, frame, n, &rx, 1000);
        wl_ap_mlme_tick(ap, 1000);
        wl_ap_mlme_poll(ap, 1000);
        wl_ap_mlme_free(ap);
        free(ap);
    }

    /* 2. Frames that look like the real ones: the right header and the wrong
     *    lengths. The frame control of every kind the access point knows. */
    for (round = 0; round < 20000; round++) {
        struct wl_ap_mlme *ap = ap_new();
        size_t n = 24 + rnd() % 200u;
        uint8_t type = (uint8_t)(rnd() % 4u);   /* management, control, data, extension */
        uint8_t subtype = (uint8_t)(rnd() % 16u);
        for (size_t i = 0; i < n; i++)
            frame[i] = (uint8_t)rnd();
        frame[0] = (uint8_t)((type << 2) | (subtype << 4));
        frame[1] = (uint8_t)rnd();              /* the sequence number */
        frame[2] = 0;
        frame[3] = 0;
        memcpy(frame + 4, "\x02\x43\x49\x43\x88\x21", 6);   /* the BSSID */
        memcpy(frame + 10, "\x02\x43\x49\x43\x88\x21", 6);  /* the source */
        memcpy(frame + 16, "\x0a\x0b\x0c\x0d\x0e\x0f", 6);  /* the station */
        memset(&rx, 0, sizeof rx);
        rx.pkt_len = (uint16_t)n;
        wl_ap_mlme_rx_80211(ap, frame, n, &rx, 1000);
        wl_ap_mlme_tick(ap, 1000);
        wl_ap_mlme_poll(ap, 1000);
        wl_ap_mlme_free(ap);
        free(ap);
    }

    /* 3. The frames that start a session, with the lengths cut short. */
    for (round = 0; round < 20000; round++) {
        struct wl_ap_mlme *ap = ap_new();
        size_t n = 4 + rnd() % 60u;
        uint8_t subtype = (uint8_t)(rnd() % 16u);
        for (size_t i = 0; i < n; i++)
            frame[i] = (uint8_t)rnd();
        frame[0] = (uint8_t)(subtype << 4);     /* management */
        frame[1] = (uint8_t)rnd();
        memcpy(frame + 4, "\x02\x43\x49\x43\x88\x21", 6);
        memcpy(frame + 10, "\x0a\x0b\x0c\x0d\x0e\x0f", 6);
        memset(&rx, 0, sizeof rx);
        rx.pkt_len = (uint16_t)n;
        wl_ap_mlme_rx_80211(ap, frame, n, &rx, 1000);
        wl_ap_mlme_tick(ap, 1000);
        wl_ap_mlme_poll(ap, 1000);
        wl_ap_mlme_free(ap);
        free(ap);
    }

    /* 4. Data frames with a short body: the length in the header is a lie. */
    for (round = 0; round < 10000; round++) {
        struct wl_ap_mlme *ap = ap_new();
        size_t n = 24 + rnd() % 100u;
        for (size_t i = 0; i < n; i++)
            frame[i] = (uint8_t)rnd();
        frame[0] = 0x08;                        /* data */
        frame[1] = 0x00;
        memcpy(frame + 4, "\x02\x43\x49\x43\x88\x21", 6);
        memcpy(frame + 10, "\x0a\x0b\x0c\x0d\x0e\x0f", 6);
        memcpy(frame + 16, "\x0a\x0b\x0c\x0d\x0e\x0f", 6);
        memset(&rx, 0, sizeof rx);
        rx.pkt_len = (uint16_t)n;
        wl_ap_mlme_rx_80211(ap, frame, n, &rx, 1000);
        wl_ap_mlme_free(ap);
        free(ap);
    }

    /* 5. The transmit path: an Ethernet frame of every length, and a broken
     *    one. The access point puts it in an 802.11 frame. */
    for (round = 0; round < 10000; round++) {
        struct wl_ap_mlme *ap = ap_new();
        uint8_t eth[1600];
        size_t n = rnd() % sizeof eth;
        for (size_t i = 0; i < n; i++)
            eth[i] = (uint8_t)rnd();
        wl_ap_mlme_tx_eth(ap, eth, n);
        wl_ap_mlme_free(ap);
        free(ap);
    }

    printf("wl_ap_mlme fuzz: the access point survived random and broken frames\n");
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
                               str(src / "wireless" / "wl_ap_mlme.c"),
                               str(src / "wireless" / "wl_ap_wpa2.c"),
                               str(src / "wireless" / "rtl8821c.c"),
                               str(src / "wireless" / "rtl8821c_tables.c"),
                               str(src / "common" / "wl_log.c"),
                               *sorted(str(f) for f in (src.parent / "third_party" / "mbedtls" / "library").glob("*.c")
                                 if f.name not in ("net_sockets.c", "timing.c")),
                               "-I", str(src / "wireless"), "-I", str(src / "common"), "-I", str(src / "net"),
                               "-I", str(src.parent / "third_party" / "mbedtls" / "include")],
            capture_output=True, text=True)
        if r.returncode:
            print(r.stderr[-4000:])
            return 1
        if r.stderr.strip():
            print(r.stderr.strip()[:2000])
        r = subprocess.run([str(exe)], capture_output=True, text=True,
                           env={"ASAN_OPTIONS": "detect_leaks=1", "PATH": "/usr/bin:/bin"})
        print((r.stdout + r.stderr).strip()[-4000:])
        return r.returncode


if __name__ == "__main__":
    raise SystemExit(main())

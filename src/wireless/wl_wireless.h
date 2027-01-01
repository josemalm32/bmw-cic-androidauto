/*
 * High-level wireless transport controller for the CIC:
 *   RTL8821CU 5 GHz WPA2-PSK SoftAP + lwIP netif (192.168.50.1/24) + DHCPv4
 *   server + Minimal BR/EDR BT stack (RFCOMM, SDP).
 *
 * The phone finds the CIC over Bluetooth SDP, joins the access point and opens
 * a TCP connection to the port the setup message names. This controller owns
 * the dongle, the access point and the Bluetooth link; the protocol on top
 * (Android Auto's wireless projection) is the caller's business.
 */
#ifndef WL_WIRELESS_H
#define WL_WIRELESS_H

#include <stddef.h>
#include <stdint.h>

#include "bt_hci_usb.h"
#include "wl_stream.h"
#include "rtl_usb.h"

struct wl_wireless;

struct wl_wireless_cfg {
    const char *name;           /* SSID of the access point (1..31 ASCII) */
    const char *fw_dir;         /* e.g. /mnt/hbdebug/aap/fw */
    const char *state_dir;      /* e.g. /mnt/hbdebug/aap/state */
    uint8_t channel;            /* 0 -> 36 (5 GHz non-DFS) */
    uint8_t bw_mhz;             /* 0 -> 40 MHz */

    /* The phone opened the RFCOMM channel of the accessory service. */
    void (*on_rfcomm_ready)(void *user, struct wl_stream *stream, const char *peer_mac,
                            unsigned channel);
    void (*on_rfcomm_closed)(void *user, const char *peer_mac);
    /* The phone joined the access point (it passed the WPA2 handshake). */
    void (*on_sta_authorized)(void *user, const uint8_t sta_mac[6]);
    void (*on_sta_disconnected)(void *user, const uint8_t sta_mac[6], int why); /* enum ap_sta_gone */
    /* Non-zero once the start is no longer wanted: wl_wireless_start looks at it between its steps (the longest takes
     * some 2.5 s), undoes what it did and returns NULL. May be NULL. */
    int (*cancelled)(void);
    void *user;
};

/* Starts the wireless transport. Does NOT own wlan_usb or bt_usb (caller closes
 * them after wl_wireless_stop). bt_usb may be NULL to run WLAN SoftAP alone. */
struct wl_wireless *wl_wireless_start(struct rtl_usb *wlan_usb, struct bt_hci_usb *bt_usb,
                                      const struct wl_wireless_cfg *cfg);
void wl_wireless_stop(struct wl_wireless *w);
/* After wl_wireless_start returned NULL: the step it failed at, e.g. "Wi-Fi firmware load", for the screen
 * ("cancelled" if cfg.cancelled said so). */
const char *wl_wireless_failed_step(void);

/* Is the dongle gone? The radio stops hearing when it is unplugged, and the
 * helper has to end then: nothing can come back over a dongle that is not
 * there, and the plugin starts a new helper when this one ends. */
int wl_wireless_dongle_gone(const struct wl_wireless *w);

const char *wl_wireless_ssid(const struct wl_wireless *w);
const char *wl_wireless_passphrase(const struct wl_wireless *w);
const uint8_t *wl_wireless_bssid(const struct wl_wireless *w);
const char *wl_wireless_bt_mac(const struct wl_wireless *w);
const char *wl_wireless_ipv4(const struct wl_wireless *w);
const char *wl_wireless_ipv6(const struct wl_wireless *w);
int wl_wireless_channel(const struct wl_wireless *w);
/* Whether the phone has an address on the access point (the DHCP server leased one). */
int wl_wireless_phone_has_address(const struct wl_wireless *w);

void wl_wireless_drop_bt(struct wl_wireless *w);
void wl_wireless_mark_manual_disconnect(struct wl_wireless *w, const char *peer_mac);
void wl_wireless_clear_manual_disconnect(struct wl_wireless *w);

#endif

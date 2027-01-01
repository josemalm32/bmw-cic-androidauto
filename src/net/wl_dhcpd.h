/*
 * Minimal single-client DHCPv4 server for the wireless SoftAP.
 *
 * Assigns a fixed client IPv4 address (e.g. 192.168.50.2) with subnet mask
 * 255.255.255.0 and NO default router or DNS options so the phone keeps its cellular
 * data active while it is connected to the car's Wi-Fi network.
 *
 * Pure packet logic (wl_dhcpd_process) is exposed separately from the lwIP
 * UDP PCB binding (wl_dhcpd_start/stop) for unit testing.
 */
#ifndef WL_DHCPD_H
#define WL_DHCPD_H

#include <stddef.h>
#include <stdint.h>

struct netif;
struct wl_dhcpd;

struct wl_dhcpd_cfg {
    uint8_t server_ip[4]; /* e.g. {192, 168, 50, 1} */
    uint8_t client_ip[4]; /* e.g. {192, 168, 50, 2} */
    uint8_t netmask[4];   /* e.g. {255, 255, 255, 0} */
    uint32_t lease_sec;   /* 0 -> 86400 */
};

struct wl_dhcpd_state {
    struct wl_dhcpd_cfg cfg;
    uint8_t leased_mac[6];
    int has_lease;
};

void wl_dhcpd_state_init(struct wl_dhcpd_state *st, const struct wl_dhcpd_cfg *cfg);

/* Processes one BOOTP/DHCP request payload (UDP port 67).
 * Returns reply length (> 0) written into out (capacity >= 576), 0 if ignored.
 * Sets *broadcast to 1 if reply should be sent to 255.255.255.255:68, else 0
 * (unicast to client_ip:68). */
size_t wl_dhcpd_process(struct wl_dhcpd_state *st, const uint8_t *req, size_t req_len,
                        uint8_t *out, size_t out_cap, int *broadcast);

/* Starts the DHCP server on lwIP UDP port 67 bound to netif. Returns NULL on error. */
struct wl_dhcpd *wl_dhcpd_start(struct netif *netif, const struct wl_dhcpd_cfg *cfg);
void wl_dhcpd_stop(struct wl_dhcpd *d);
/* Whether a phone holds the lease (an ACK went out). */
int wl_dhcpd_leased(const struct wl_dhcpd *d);

#endif

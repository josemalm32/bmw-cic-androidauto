/*
 * QNX 6.3.2 io-usb (libusbdi) transport for the TP-Link Archer T2UB Nano /
 * Realtek RTL8821CU composite Wi-Fi + Bluetooth USB 2.0 dongle.
 *
 * Matches VID:PID 2357:013c (T2UB Nano) and generic Realtek RTL8821CU IDs
 * (0bda:c820, c821, c811, c82a, c82b, b820, b82b, c80c), and automatically
 * performs standard USB Mass Storage BOT SCSI eject if the dongle presents in
 * 0bda:1a2b CD-ROM mode.
 *
 * Compiles to stubs off QNX, so libcicplay builds on a host.
 */
#ifndef CIC_USB_RTL8821CU_QNX_H
#define CIC_USB_RTL8821CU_QNX_H

#include <stdint.h>

#include "bt_hci_usb.h"
#include "rtl_usb.h"

struct wl_rtl_qnx;

/* Starts watching io-usb for an RTL8821CU dongle (including 0bda:1a2b CD-ROM). */
int wl_rtl_qnx_watch_start(void (*arrived)(void *user), void *user);
void wl_rtl_qnx_watch_stop(void);

/* 1 if an RTL8821CU dongle (or 0bda:1a2b CD-ROM) is currently attached. */
int wl_rtl_qnx_present(void);
/* Probes io-usb for up to wait_ms (useful when Auto-open watch is not active). */
int wl_rtl_qnx_probe(int wait_ms);

/* Opens the composite RTL8821CU device (handling 0bda:1a2b SCSI eject +
 * re-enumeration if needed) and attaches both Interface 0 (BT HCI) and the
 * vendor-specific FF/FF/FF WLAN interface. Returns NULL on error/timeout. */
struct wl_rtl_qnx *wl_rtl_qnx_open(int64_t deadline_ms, int (*cancelled)(void),
                                   struct rtl_usb **wlan_out, struct bt_hci_usb **bt_out);
/* 1 when the last open failed because io-usb never answered: the dongle was
 * not searched for, so it must not be reported as missing from the port. */
int wl_rtl_qnx_fail_no_usb(void);
/* 1 when the last open found the dongle but its Bluetooth did not open: the
 * wireless helper is useless without it, so the open fails rather than
 * leaving an access point that can never be used. */
int wl_rtl_qnx_fail_bt(void);
void wl_rtl_qnx_close(struct wl_rtl_qnx *r);

#endif

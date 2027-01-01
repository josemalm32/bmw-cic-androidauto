#ifndef AA_USB_H
#define AA_USB_H
#include "aa_core.h"
/* 0 = accessory bulk transport ready in *t; <0 = failure (see log).
 * AA_USB_WAS_RESET: the phone was still in a session that ended without a goodbye and its USB was
 * reset; close, wait 3 s and open again. */
#define AA_USB_WAS_RESET (-4)
#define AA_USB_NO_POWER (-5)     /* USB ports switched off, or io-usb not restarted: only a CIC restart helps */
int aa_usb_open(aa_log_fn lg, aa_status_fn st, int wait_s, aa_transport_t *t);
void aa_usb_wake_input(void);
void aa_usb_close(void);
int aa_usb_reset(void);
#endif

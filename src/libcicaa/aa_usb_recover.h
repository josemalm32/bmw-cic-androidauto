/* Getting the CIC's USB back when it hangs (aa_usb_recover.c, from the CarPlay port). */
#ifndef AA_USB_RECOVER_H
#define AA_USB_RECOVER_H
#include "aa_core.h"

/* One log line with the EHCI controller's PCI status, command, status and port registers. Only reads. */
/* 1 if every port was read and none has power (a healthy CIC keeps its glovebox port powered on OHCI 0), else 0. */
int aa_ehci_log(aa_log_fn lg, const char *when);
/* usbPowerMonitor's power status (read only). only_change: log only when it differs from the last read
 * (also the first one). 1 if logged. */
int aa_usb_power_log(aa_log_fn lg, const char *when, int only_change);
/* Notes where this CIC's io-usb lives (RAM), once, while it runs: aa_iousb_start needs it once io-usb is gone. */
void aa_iousb_learn(void);
/* Ends io-usb with its controllers at rest: bus mastering and interrupts off, SIGKILL (no SIGTERM: see the .c),
 * then a reset of each; also when io-usb is already gone. 0 = gone and the controllers quiet. Every io-usb connection of
 * this process is dead after it: disconnect them before aa_iousb_start(). An io-usb that does not end after the SIGKILL
 * leaves the controllers off: -1, and later calls touch nothing until it is gone. */
int aa_iousb_stop(aa_log_fn lg);
/* Starts io-usb as the CIC's starter does and waits for its name. 0 or -1. */
int aa_iousb_start(aa_log_fn lg);
/* CPU time io-usb has used so far, in ns, for the PERF line; 0 = not known. Looks for its pid only once per session
 * (start = 1). */
unsigned long long aa_iousb_cpu(int start);
#endif

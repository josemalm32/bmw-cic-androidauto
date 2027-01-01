/* The wireless transport for the Android Auto session. See aa_wlan.c. */
#ifndef AA_WLAN_H
#define AA_WLAN_H

#include "aa_core.h"

/* Opens the shared link with the wireless helper and waits for the phone.
 * Returns 0 and fills the transport, or -1. */
int aa_wlan_open(aa_log_fn lg, int wait_s, aa_transport_t *t);
/* Closes it. */
void aa_wlan_close(aa_transport_t *t);

#endif

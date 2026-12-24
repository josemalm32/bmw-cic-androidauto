#ifndef AA_TLS_RX_H
#define AA_TLS_RX_H
#include <stddef.h>
#include "mbedtls/ssl.h"

enum { AA_TLS_RX_FALLBACK = 1, AA_TLS_RX_OVERFLOW = -1, AA_TLS_RX_BAD_MAC = -2 };

/* Decrypt whole TLS 1.2 AES-GCM application-data records from in[0..n)
 * straight into out[0..cap). Stops at the first record it cannot take
 * whole; the caller hands the rest of in (from used) to mbedtls_ssl_read().
 * Returns 0 (possibly *used == 0), AA_TLS_RX_FALLBACK when the session
 * state needs mbedTLS, or a negative error (outn and used: done so far). */
int aa_tls_rx_direct(mbedtls_ssl_context *ssl, const unsigned char *in, size_t n,
                     unsigned char *out, size_t cap, size_t *outn, size_t *used);

/* What is known about the last record that did not decrypt. No key and no content. */
typedef struct {
    unsigned off, len, avail;      /* record offset in the input, TLS length, input bytes from it */
    unsigned char hdr[5], iv[8];   /* as received; the phone's explicit nonce is normally its record counter */
    unsigned char seq[8];          /* the counter expected here */
    int retried;                   /* 1: the same bytes passed at the second attempt, 0: failed again, -1: not tried */
    int seq_delta;                 /* passes with the expected counter + this (record lost or repeated), 0: no */
    unsigned zero_run, zero_at;    /* longest run of 00 in the record: encrypted data has none above 3 or 4 */
} aa_tls_rx_bad;
extern aa_tls_rx_bad aa_tls_rx_last;
extern unsigned aa_tls_rx_recovered;   /* records that passed at the second attempt */

/* Fill aa_tls_rx_last (header, counters, zero run) for a record mbedTLS refused. */
void aa_tls_rx_note(mbedtls_ssl_context *ssl, const unsigned char *in, size_t n);

#endif

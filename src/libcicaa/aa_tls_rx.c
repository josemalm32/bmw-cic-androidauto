/* Direct TLS 1.2 AES-GCM application-data decryption (see aa_tls_rx.h).
 *
 * mbedtls_ssl_read() copies every record twice: BIO -> in_buf, then
 * in_buf -> caller after decrypting in place. This path decrypts a record
 * straight from the received USB frame into the message buffer with the
 * session's own GCM context and keeps mbedTLS's record counter in step,
 * so mbedtls_ssl_read() can take over again at any record boundary. */
#define MBEDTLS_ALLOW_PRIVATE_ACCESS
#include <string.h>
#include "aa_tls_rx.h"
#include "aa_gcm_fast.h"
#include "mbedtls/ssl.h"
#include "mbedtls/gcm.h"
#include "ssl_misc.h"

#define REC_HDR 5
#define EXPLICIT_IV 8
#define TAG 16

/* Only an idle, established AES-GCM session qualifies: no record or
 * application data half-way through mbedTLS's own buffers. */
static mbedtls_gcm_context *direct_gcm(mbedtls_ssl_context *ssl)
{
    mbedtls_ssl_transform *t;
    if (!mbedtls_ssl_is_handshake_over(ssl)) return NULL;
    if (ssl->tls_version != MBEDTLS_SSL_VERSION_TLS1_2) return NULL;
    /* in_msglen may still describe the last, fully consumed record: mbedTLS
     * drops it lazily on the next read, which is what check_pending sees. */
    if (ssl->in_left || mbedtls_ssl_check_pending(ssl)) return NULL;
    t = ssl->transform_in;
    if (!t || t->ivlen != 12 || t->fixed_ivlen != 4 || t->taglen != TAG || t->maclen) return NULL;
    if (mbedtls_cipher_get_cipher_mode(&t->cipher_ctx_dec) != MBEDTLS_MODE_GCM) return NULL;
    return (mbedtls_gcm_context *)t->cipher_ctx_dec.cipher_ctx;
}

aa_tls_rx_bad aa_tls_rx_last;
unsigned aa_tls_rx_recovered;

void aa_tls_rx_note(mbedtls_ssl_context *ssl, const unsigned char *in, size_t n)
{
    aa_tls_rx_bad *b = &aa_tls_rx_last;
    size_t i, run = 0, end;
    memset(b, 0, sizeof *b);
    b->retried = -1;
    b->avail = (unsigned)n;
    memcpy(b->seq, ssl->in_ctr, 8);
    if (n < REC_HDR + EXPLICIT_IV) return;
    memcpy(b->hdr, in, REC_HDR);
    memcpy(b->iv, in + REC_HDR, EXPLICIT_IV);
    b->len = ((unsigned)in[3] << 8) | in[4];
    end = REC_HDR + (size_t)b->len < n ? REC_HDR + (size_t)b->len : n;
    for (i = REC_HDR + EXPLICIT_IV; i < end; i++) {
        run = in[i] ? 0 : run + 1;
        if (run > b->zero_run) { b->zero_run = (unsigned)run; b->zero_at = (unsigned)(i + 1 - run); }
    }
}

/* A refused record, once more with mbedTLS's own GCM: 0 when the same bytes now
 * authenticate (the first computation was wrong, not the data). Otherwise tells
 * whether it belongs to a neighbouring counter; that one is never accepted. */
static int second_try(mbedtls_ssl_context *ssl, mbedtls_gcm_context *g, const unsigned char *r, size_t n,
                      size_t plen, const unsigned char *nonce, const unsigned char *aad, unsigned char *out)
{
    const unsigned char *c = r + REC_HDR + EXPLICIT_IV;
    unsigned char a2[13];
    int d, i;
    aa_tls_rx_note(ssl, r, n);
    if (!mbedtls_gcm_auth_decrypt(g, plen, nonce, 12, aad, 13, c + plen, TAG, c, out)) {
        aa_tls_rx_last.retried = 1;
        aa_tls_rx_recovered++;
        return 0;
    }
    aa_tls_rx_last.retried = 0;
    for (d = -4; d <= 4; d++) {
        int carry = d;
        if (!d) continue;
        memcpy(a2, aad, 13);
        for (i = 7; i >= 0 && carry; i--) {
            int v = a2[i] + carry;
            a2[i] = (unsigned char)v;
            carry = v < 0 ? -1 : v > 255;
        }
        if (!mbedtls_gcm_auth_decrypt(g, plen, nonce, 12, a2, 13, c + plen, TAG, c, out)) {
            aa_tls_rx_last.seq_delta = d;
            break;
        }
    }
    memset(out, 0, plen);
    return -1;
}

int aa_tls_rx_direct(mbedtls_ssl_context *ssl, const unsigned char *in, size_t n,
                     unsigned char *out, size_t cap, size_t *outn, size_t *used)
{
    mbedtls_gcm_context *g = direct_gcm(ssl);
    size_t o = 0, w = 0;
    int fast = aa_gcm_fast_init() == 0;
    *outn = *used = 0;
    if (!g) return AA_TLS_RX_FALLBACK;
    while (n - o >= REC_HDR) {
        const unsigned char *r = in + o;
        size_t len = ((size_t)r[3] << 8) | r[4], plen;
        unsigned char nonce[12], aad[13];
        int i, rc;
        /* Anything but a whole application-data record goes to mbedTLS
         * (alerts, renegotiation, a record split across USB frames). */
        if (r[0] != MBEDTLS_SSL_MSG_APPLICATION_DATA || r[1] != 3 || r[2] != 3) break;
        if (len < EXPLICIT_IV + TAG + 1 || len > MBEDTLS_SSL_IN_CONTENT_LEN + 256) break;
        if (n - o < REC_HDR + len) break;
        plen = len - EXPLICIT_IV - TAG;
        if (plen > cap - w) return AA_TLS_RX_OVERFLOW;
        memcpy(nonce, ssl->transform_in->iv_dec, 4);
        memcpy(nonce + 4, r + REC_HDR, EXPLICIT_IV);
        memcpy(aad, ssl->in_ctr, 8);
        aad[8] = r[0]; aad[9] = r[1]; aad[10] = r[2];
        aad[11] = (unsigned char)(plen >> 8); aad[12] = (unsigned char)plen;
        if (fast)
            rc = aa_gcm_fast_decrypt(g, nonce, aad, 13, r + REC_HDR + EXPLICIT_IV, plen,
                                     r + REC_HDR + EXPLICIT_IV + plen, out + w);
        else
            rc = mbedtls_gcm_auth_decrypt(g, plen, nonce, 12, aad, 13,
                                          r + REC_HDR + EXPLICIT_IV + plen, TAG,
                                          r + REC_HDR + EXPLICIT_IV, out + w);
        if (rc && second_try(ssl, g, r, n - o, plen, nonce, aad, out + w)) {
            aa_tls_rx_last.off = (unsigned)o;
            *outn = w; *used = o;
            return AA_TLS_RX_BAD_MAC;
        }
        for (i = 8; i > 0; i--) if (++ssl->in_ctr[i - 1]) break;
        w += plen;
        o += REC_HDR + len;
    }
    *outn = w;
    *used = o;
    return 0;
}

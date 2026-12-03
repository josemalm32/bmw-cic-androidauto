/* nbt_carplay: the car's Apple authentication chip (ACP 2.0B on I2C bus 0, dev-i2c node below).
 * SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Valentin Radu
 *
 * Car 2026-11-23 (nbt_carplay_probe acp): registers are read by writing the register number and reading after a
 * pause (an immediate read fails with EIO while the chip wakes up); version 03 = 2.0B, protocol 2.0, RSA-1024 /
 * SHA-1, certificate 908 bytes; a signature takes about 1.5 s. Used by iAP2 (authentication) and AirPlay
 * (auth-setup), one at a time.
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <devctl.h>
#include "mbedtls/asn1.h"
#include "mbedtls/base64.h"
#include "mbedtls/md.h"
#include "mbedtls/pk.h"
#include "mbedtls/sha1.h"
#include "mbedtls/sha256.h"
#include "cp.h"

/* CIC: io-fs-media is started for 05ac:12ff with acp=i2c:path=/dev/i2c0 (etc/config/umass-enum-en5-in-car.cfg,
 * also inside vdev-medialaunch): the chip is on the CIC's own I2C master /dev/i2c0, a plain QNX i2c resource
 * manager (libi2c-hbfpga.so, 400 kHz) driven by devctl, not a per-device dev-i2c node as on the NBT. The QNX 6.3
 * SDK has no <hw/i2c.h> (it ships with the DDK), so its ABI is declared here. */
#ifndef ACP_NODE
#define ACP_NODE "/dev/i2c0"
#endif
#define NBT_ACP_NODE "/dev/i2c/i2c_0/acp"

typedef struct { uint32_t addr, fmt; } acp_i2c_addr_t;
typedef struct { acp_i2c_addr_t slave; uint32_t len, stop; } acp_i2c_xfer_t;
typedef struct { acp_i2c_addr_t slave; uint32_t send_len, recv_len, stop; } acp_i2c_sendrecv_t;
/* Values as used by the stock iofs-i2c-ipod.so (Combox CBX36 9257165A, F3S image 1): default address 0x10,
 * 7-bit format 2, SEND 0x80100505, SENDRECV 0xc0140507 (one register byte, repeated start, stop), LOCK 0x508,
 * UNLOCK 0x509, SET_BUS_SPEED 0x80040502 only when "speed=" is given. */
#define ACP_I2C_ADDRFMT_7BIT 0x0002
#define ACP_DCMD_I2C_SEND __DIOT(_DCMD_MISC, 5, acp_i2c_xfer_t)
#define ACP_DCMD_I2C_SENDRECV __DIOTF(_DCMD_MISC, 7, acp_i2c_sendrecv_t)
#define ACP_DCMD_I2C_LOCK __DION(_DCMD_MISC, 8)
#define ACP_DCMD_I2C_UNLOCK __DION(_DCMD_MISC, 9)

static int g_fd = -1;
static int g_master;        /* 1: QNX i2c master (devctl), 0: dev-i2c node (read / write) */
static unsigned g_addr;     /* 7-bit slave address when g_master */
static pthread_mutex_t g_m = PTHREAD_MUTEX_INITIALIZER;
static unsigned char g_cert[1280];
static unsigned g_certn;
static unsigned char g_version[4];

static int xfer(int send, unsigned char* data, unsigned n)
{
    unsigned char b[sizeof(acp_i2c_xfer_t) + 1280];
    acp_i2c_xfer_t* h = (acp_i2c_xfer_t*)b;
    int e;
    if (!g_master)
        return (send ? write(g_fd, data, n) : read(g_fd, data, n)) == (ssize_t)n ? 0 : -1;
    if (n > sizeof(b) - sizeof(*h))
        return -1;
    memset(h, 0, sizeof(*h));
    h->slave.addr = g_addr;
    h->slave.fmt = ACP_I2C_ADDRFMT_7BIT;
    h->len = n;
    h->stop = 1;
    if (send)
        memcpy(b + sizeof(*h), data, n);
    if (!send)
        return -1;      /* reads go through master_read() */
    e = devctl(g_fd, ACP_DCMD_I2C_SEND, b, sizeof(*h) + n, NULL);
    if (e != EOK) {
        errno = e;
        return -1;
    }
    return 0;
}

/* register read on the QNX master as the stock driver does it: register number, repeated start, data */
static int master_read(unsigned reg, unsigned char* out, unsigned n)
{
    unsigned char b[sizeof(acp_i2c_sendrecv_t) + 1280];
    acp_i2c_sendrecv_t* h = (acp_i2c_sendrecv_t*)b;
    int e;
    if (n > sizeof(b) - sizeof(*h))
        return -1;
    memset(h, 0, sizeof(*h));
    h->slave.addr = g_addr;
    h->slave.fmt = ACP_I2C_ADDRFMT_7BIT;
    h->send_len = 1;
    h->recv_len = n;
    h->stop = 1;
    b[sizeof(*h)] = (unsigned char)reg;
    e = devctl(g_fd, ACP_DCMD_I2C_SENDRECV, b, sizeof(*h) + (n > 1 ? n : 1), NULL);
    if (e != EOK) {
        errno = e;
        return -1;
    }
    memcpy(out, b + sizeof(*h), n);
    return 0;
}

static int raw_write(const unsigned char* data, unsigned n)
{
    int tries;
    for (tries = 0; tries < 50; ++tries) {
        if (xfer(1, (unsigned char*)data, n) == 0)
            return 0;
        usleep(1000);
    }
    say("acp: write of register 0x%02x failed: %s", data[0], strerror(errno));
    return -1;
}

static int reg_read(unsigned reg, unsigned char* out, unsigned n)
{
    const unsigned char r = (unsigned char)reg;
    int tries, k;
    if (g_master) {
        /* the chip does not acknowledge while it wakes up: retried */
        for (tries = 0; tries < 100; ++tries) {
            if (master_read(reg, out, n) == 0)
                return 0;
            usleep(1000);
        }
        say("acp: read of register 0x%02x (%u bytes) failed: %s", reg, n, strerror(errno));
        return -1;
    }
    for (tries = 0; tries < 5; ++tries) {
        if (raw_write(&r, 1))
            return -1;
        for (k = 0; k < 20; ++k) {
            usleep(1000);
            if (xfer(0, out, n) == 0)
                return 0;
        }
    }
    say("acp: read of register 0x%02x (%u bytes) failed: %s", reg, n, strerror(errno));
    return -1;
}

static int reg_write(unsigned reg, const unsigned char* data, unsigned n)
{
    unsigned char b[1 + 128];
    if (n > 128)
        return -1;
    b[0] = (unsigned char)reg;
    memcpy(b + 1, data, n);
    return raw_write(b, n + 1);
}

/* The bus is shared with the stock iPod stack: held for one register access sequence at a time. */
static void bus_lock(int on)
{
    if (g_master)
        devctl(g_fd, on ? ACP_DCMD_I2C_LOCK : ACP_DCMD_I2C_UNLOCK, NULL, 0, NULL);
}

static int read_version(void)
{
    int tries;
    /* the first answer after a pause can be ff ff ff ff (NBT car 2026-11-23): asked again */
    for (tries = 0; tries < 3; ++tries)
        if (!reg_read(0x00, g_version, 4) && g_version[0] != 0xff)
            return 0;
    return -1;
}

static int open_node(const char* node)
{
    const char* a = getenv("CIC_CARPLAY_ACP_ADDR");
    /* 0x10 is the stock iofs-i2c-ipod.so default (no addr= in the CIC's acp=i2c:path=/dev/i2c0); 0x11 is the
     * other strap of the CP 2.0B/2.0C */
    static const unsigned addrs[] = {0x10, 0x11};
    unsigned i;
    g_fd = open(node, O_RDWR);
    if (g_fd < 0) {
        say("acp: %s: %s", node, strerror(errno));
        return -1;
    }
    g_master = strcmp(node, NBT_ACP_NODE) != 0 && !(getenv("CIC_CARPLAY_ACP_RAW") && *getenv("CIC_CARPLAY_ACP_RAW") == '1');
    if (!g_master)
        return read_version();
    if (a && *a) {
        g_addr = (unsigned)strtoul(a, 0, 0) & 0x7f;
        say("acp: %s address 0x%02x (CIC_CARPLAY_ACP_ADDR)", node, g_addr);
        return read_version();
    }
    for (i = 0; i < sizeof(addrs) / sizeof(addrs[0]); ++i) {
        g_addr = addrs[i];
        if (!read_version()) {
            say("acp: %s answers at address 0x%02x", node, g_addr);
            return 0;
        }
    }
    say("acp: no authentication chip at 0x10 / 0x11 on %s", node);
    return -1;
}

/* ---- software signer: the accessory's PKCS#7 certificate (.p7b) and PKCS#8 private key (.pk8) from files,
 * used in place of the chip (the CIC has no reachable chip). RSA keys behave as an ACP 2.0 (PKCS#1 v1.5 over
 * the given SHA-1 digest), EC P-256 keys as an ACP 3.0 (ECDSA over SHA-256, raw r|s). ---- */
static int g_soft;
static mbedtls_pk_context g_key;

static int soft_rng(void* ctx, unsigned char* out, size_t n)
{
    (void)ctx;
    cp_random(out, n);
    return 0;
}

static unsigned char* read_all(const char* path, size_t* n)
{
    FILE* f = fopen(path, "rb");
    unsigned char* b;
    long sz;
    if (!f) {
        say("acp: %s: %s", path, strerror(errno));
        return 0;
    }
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    b = sz > 0 && sz < 65536 ? (unsigned char*)malloc((size_t)sz + 1) : 0;
    if (b && fread(b, 1, (size_t)sz, f) != (size_t)sz) {
        free(b);
        b = 0;
    }
    fclose(f);
    if (!b) {
        say("acp: cannot read %s", path);
        return 0;
    }
    b[sz] = 0;
    *n = (size_t)sz;
    return b;
}

/* DER as is; PEM ("-----BEGIN PKCS7-----" or any BEGIN line) decoded from base64. */
static int load_cert(const char* path)
{
    size_t n, out = 0;
    unsigned char* b = read_all(path, &n);
    const char *beg, *end;
    int r = -1;
    if (!b)
        return -1;
    if (n && b[0] == 0x30) {
        if (n <= sizeof(g_cert)) {
            memcpy(g_cert, b, n);
            g_certn = (unsigned)n;
            r = 0;
        }
    } else if ((beg = strstr((char*)b, "-----BEGIN")) && (beg = strchr(beg + 10, '\n')) &&
               (end = strstr(beg, "-----END"))) {
        if (!mbedtls_base64_decode(g_cert, sizeof(g_cert), &out, (const unsigned char*)beg + 1,
                                   (size_t)(end - beg - 1)) && out) {
            g_certn = (unsigned)out;
            r = 0;
        }
    }
    free(b);
    if (r)
        say("acp: %s is not a DER/PEM PKCS#7 certificate of at most %u bytes", path, (unsigned)sizeof(g_cert));
    return r;
}

int acp_use_files(const char* cert_path, const char* key_path)
{
    size_t n;
    unsigned char* b;
    int e;
    if (load_cert(cert_path))
        return -1;
    if (!(b = read_all(key_path, &n)))
        return -1;
    mbedtls_pk_init(&g_key);
    /* PEM needs the terminating NUL counted */
    e = mbedtls_pk_parse_key(&g_key, b, b[0] == 0x30 ? n : n + 1, 0, 0, soft_rng, 0);
    memset(b, 0, n);
    free(b);
    if (e) {
        say("acp: %s: not a PKCS#8 private key (-0x%04x)", key_path, (unsigned)-e);
        mbedtls_pk_free(&g_key);
        return -1;
    }
    if (mbedtls_pk_can_do(&g_key, MBEDTLS_PK_RSA)) {
        g_version[0] = 0x03;
        g_version[2] = 2;
    } else if (mbedtls_pk_can_do(&g_key, MBEDTLS_PK_ECKEY)) {
        g_version[0] = 0x07;
        g_version[2] = 3;
    } else {
        say("acp: %s: key is neither RSA nor EC", key_path);
        mbedtls_pk_free(&g_key);
        return -1;
    }
    g_soft = 1;
    say("acp: software signer, %s key %u bits, certificate %u bytes (no chip)",
        g_version[2] == 2 ? "RSA" : "EC", (unsigned)mbedtls_pk_get_bitlen(&g_key), g_certn);
    return 0;
}

static int soft_sign(const unsigned char* challenge, unsigned clen, unsigned char* sig, unsigned* slen)
{
    unsigned char h[32], der[MBEDTLS_PK_SIGNATURE_MAX_SIZE];
    size_t n = 0;
    mbedtls_md_type_t md;
    unsigned hn;
    int e;
    if (g_version[2] == 2) {
        /* ACP 2.0 signs the 20-byte SHA-1 digest it is given */
        md = MBEDTLS_MD_SHA1;
        hn = 20;
        if (clen == 20)
            memcpy(h, challenge, 20);
        else
            mbedtls_sha1(challenge, clen, h);
    } else {
        md = MBEDTLS_MD_SHA256;
        hn = 32;
        if (clen == 32)
            memcpy(h, challenge, 32);
        else
            mbedtls_sha256(challenge, clen, h, 0);
    }
    e = mbedtls_pk_sign(&g_key, md, h, hn, der, sizeof(der), &n, soft_rng, 0);
    if (e) {
        say("acp: software signing failed (-0x%04x)", (unsigned)-e);
        return -1;
    }
    if (g_version[2] == 2) {
        if (n > 128)
            return -1;
        memcpy(sig, der, n);
        *slen = (unsigned)n;
        return 0;
    } else {
        /* ECDSA-Sig-Value DER -> raw r|s, 32 bytes each, as the 3.0 chip returns it */
        unsigned char* p = der;
        const unsigned char* end = der + n;
        size_t len;
        int k;
        if (mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE))
            return -1;
        for (k = 0; k < 2; ++k) {
            if (mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_INTEGER))
                return -1;
            while (len > 32 && !*p) {
                ++p;
                --len;
            }
            if (len > 32)
                return -1;
            memset(sig + 32 * k, 0, 32 - len);
            memcpy(sig + 32 * k + 32 - len, p, len);
            p += len;
        }
        *slen = 64;
        return 0;
    }
}

int acp_open(void)
{
    unsigned char n[2];
    const char* node = getenv("CIC_CARPLAY_ACP_NODE");
    unsigned i;
    int ok;
    if (g_soft)
        return 0;
    pthread_mutex_lock(&g_m);
    if (g_fd >= 0) {
        pthread_mutex_unlock(&g_m);
        return 0;
    }
    if (!node || !*node)
        node = ACP_NODE;
    if (open_node(node))
        goto fail;
    if (g_version[2] != 2 && g_version[2] != 3) {
        say("acp: no supported authentication protocol (%02x %02x %02x %02x)",
            g_version[0], g_version[1], g_version[2], g_version[3]);
        goto fail;
    }
    say("acp: version 0x%02x (%s), protocol %u.%u", g_version[0],
        g_version[0] == 0x03 ? "2.0B" : g_version[0] == 0x05 ? "2.0C" : g_version[0] == 0x07 ? "3.0" : "?",
        g_version[2], g_version[3]);
    bus_lock(1);
    ok = !reg_read(0x30, n, 2);
    g_certn = ok ? get16(n) : 0;
    if (ok && (!g_certn || g_certn > sizeof(g_cert))) {
        say("acp: certificate length %u", g_certn);
        ok = 0;
    }
    for (i = 0; ok && i * 128 < g_certn; ++i)
        ok = !reg_read(0x31 + i, g_cert + i * 128, g_certn - i * 128 < 128 ? g_certn - i * 128 : 128);
    bus_lock(0);
    if (!ok)
        goto fail;
    say("acp: certificate %u bytes", g_certn);
    pthread_mutex_unlock(&g_m);
    return 0;
fail:
    if (g_fd >= 0)
        close(g_fd);
    g_fd = -1;
    pthread_mutex_unlock(&g_m);
    return -1;
}

int acp_cert(const unsigned char** cert, unsigned* n)
{
    if (acp_open())
        return -1;
    *cert = g_cert;
    *n = g_certn;
    return 0;
}

int acp_major(void)
{
    return g_version[2] ? g_version[2] : 2;
}

/* challenge length, challenge, start; the status polled until "signature ready" (0x10), up to 5 s */
int acp_sign(const unsigned char* challenge, unsigned clen, unsigned char* sig, unsigned* slen)
{
    unsigned char b[2];
    unsigned i, status = 0, n;
    const long long t0 = ms_now();
    int r = -1;
    if (clen == 0 || clen > 128 || acp_open())
        return -1;
    if (g_soft) {
        pthread_mutex_lock(&g_m);
        r = soft_sign(challenge, clen, sig, slen);
        pthread_mutex_unlock(&g_m);
        if (!r)
            say("acp: signed %u bytes in software in %lld ms", clen, ms_now() - t0);
        return r;
    }
    pthread_mutex_lock(&g_m);
    bus_lock(1);
    put16(b, clen);
    if (reg_write(0x20, b, 2) || reg_write(0x21, challenge, clen))
        goto out;
    b[0] = 1;
    if (reg_write(0x10, b, 1))
        goto out;
    for (i = 0; i < 250; ++i) {
        usleep(20000);
        if (reg_read(0x10, b, 1) == 0) {
            status = b[0];
            if ((status & 0x70) == 0x10 || (status & 0x80))
                break;
        }
    }
    if ((status & 0x70) != 0x10) {
        say("acp: signing ended with status 0x%02x after %lld ms", status, ms_now() - t0);
        if (reg_read(0x05, b, 1) == 0)
            say("acp: error code 0x%02x", b[0]);
        goto out;
    }
    if (reg_read(0x11, b, 2))
        goto out;
    n = get16(b);
    if (n == 0 || n > 128 || reg_read(0x12, sig, n))
        goto out;
    *slen = n;
    say("acp: signed %u bytes in %lld ms", clen, ms_now() - t0);
    r = 0;
out:
    bus_lock(0);
    pthread_mutex_unlock(&g_m);
    return r;
}

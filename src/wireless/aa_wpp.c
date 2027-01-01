/*
 * The wireless projection protocol (WPP). See aa_wpp.h for the format.
 *
 * The head unit sends three messages and answers one:
 *
 *   1. WifiVersionRequest   when the RFCOMM connection is up
 *   2. WifiSetupInfo        when the phone has said something: the credentials
 *                           of the access point and the address of the
 *                           projection endpoint
 *   3. WifiStartRequest     the same endpoint, in the message the phone reads
 *                           after the credentials
 *   4. WifiPingResponse     for every ping of the phone
 *
 * The messages are protocol buffers. The code below writes the few fields that
 * are needed; there is no protobuf library in the CIC build, and there is no
 * need for one: the head unit only sends, and reads three numbers back.
 */
#include "aa_wpp.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "wl_log.h"

#define TAG "wpp"

/* ---- a small protocol buffer writer ---- */

struct pb {
    uint8_t *b;
    size_t n;
    size_t cap;
    int err;
};

static void pb_free(struct pb *p)
{
    free(p->b);
    p->b = NULL;
    p->n = 0;
    p->cap = 0;
}

static int pb_room(struct pb *p, size_t need)
{
    size_t cap;
    uint8_t *b;
    if (p->err != 0) {
        return -1;
    }
    if ((p->n + need) <= p->cap) {
        return 0;
    }
    cap = p->cap ? p->cap : 64;
    while (cap < (p->n + need)) {
        cap *= 2;
    }
    b = realloc(p->b, cap);
    if (!b) {
        p->err = 1;
        return -1;
    }
    p->b = b;
    p->cap = cap;
    return 0;
}

static void pb_raw(struct pb *p, const void *d, size_t n)
{
    if (pb_room(p, n) != 0) {
        return;
    }
    memcpy(p->b + p->n, d, n);
    p->n += n;
}

static void pb_byte(struct pb *p, uint8_t v)
{
    pb_raw(p, &v, 1);
}

/* A variable length integer, as the protocol buffers use. */
static void pb_varint(struct pb *p, uint64_t value)
{
    uint64_t v = value;
    do {
        uint8_t b = (uint8_t)(v & 0x7fu);
        v >>= 7;
        if (v != 0) {
            b |= 0x80u;
        }
        pb_byte(p, b);
    } while (v != 0);
}

/* The key of a field: the field number and the wire type. */
static void pb_key(struct pb *p, uint32_t field, uint32_t wire)
{
    pb_varint(p, ((uint64_t)field << 3) | wire);
}

static void pb_int32(struct pb *p, uint32_t field, int32_t v)
{
    pb_key(p, field, 0);
    pb_varint(p, (uint64_t)(int64_t)v);
}

static void pb_uint32(struct pb *p, uint32_t field, uint32_t v)
{
    pb_key(p, field, 0);
    pb_varint(p, v);
}

/* A 64 bit number. The protocol buffers hold it as a varint, which is what a
 * 32 bit field would hold as well: a timestamp that does not fit in 32 bits
 * must not be cut in half. */
static void pb_uint64(struct pb *p, uint32_t field, uint64_t v)
{
    pb_key(p, field, 0);
    pb_varint(p, v);
}

static void pb_bytes(struct pb *p, uint32_t field, const void *d, size_t n)
{
    pb_key(p, field, 2);
    pb_varint(p, n);
    pb_raw(p, d, n);
}

static void pb_string(struct pb *p, uint32_t field, const char *s)
{
    pb_bytes(p, field, s, strlen(s));
}

/* A nested message: its length is known only when it is written. */
static void pb_msg(struct pb *p, uint32_t field, const struct pb *sub)
{
    pb_key(p, field, 2);
    pb_varint(p, sub->n);
    pb_raw(p, sub->b, sub->n);
}

/* ---- a small protocol buffer reader ---- */

struct pbr {
    const uint8_t *b;
    size_t n;
    size_t o;
    uint64_t val;       /* the value of a varint field */
    const uint8_t *data; /* the bytes of a length delimited field */
    size_t len;
};

/* The next field: 1 when there is one, 0 when the message ends, -1 when it is
 * malformed. The value is in r->val for a varint field, and in r->data and
 * r->len for a length delimited one. */
static int pbr_next(struct pbr *r, uint32_t *field, uint32_t *wire)
{
    uint64_t key = 0;
    unsigned shift = 0;
    r->val = 0;
    r->data = NULL;
    r->len = 0;
    if (r->o >= r->n) {
        return 0;
    }
    /* the key */
    while (r->o < r->n) {
        uint8_t b = r->b[r->o];
        uint64_t byte = b;
        r->o++;
        key |= (byte & 0x7fu) << shift;
        shift += 7;
        if (!(b & 0x80u)) {
            break;
        }
        if (shift > 63) {
            return -1;
        }
    }
    *field = (uint32_t)(key >> 3);
    *wire = (uint32_t)(key & 7u);
    switch (*wire) {
    case 0: /* varint */
    {
        uint64_t v = 0;
        shift = 0;
        while (r->o < r->n) {
            uint8_t b = r->b[r->o];
            uint64_t byte = b;
            r->o++;
            v |= (byte & 0x7fu) << shift;
            shift += 7;
            if ((b & 0x80u) == 0) {
                break;
            }
            if (shift > 63) {
                return -1;
            }
        }
        r->val = v;
        return 1;
    }
    case 2: /* length delimited */
    {
        uint64_t len = 0;
        shift = 0;
        while (r->o < r->n) {
            uint8_t b = r->b[r->o];
            uint64_t byte = b;
            r->o++;
            len |= (byte & 0x7fu) << shift;
            shift += 7;
            if (!(b & 0x80u)) {
                break;
            }
            if (shift > 63) {
                return -1;
            }
        }
        if ((r->o + len) > r->n) {
            return -1;
        }
        r->data = r->b + r->o;
        r->len = (size_t)len;
        r->o += len;
        return 1;
    }
    case 5: /* 32 bit */
        if ((r->o + 4) > r->n) {
            return -1;
        }
        r->data = r->b + r->o;
        r->len = 4;
        r->o += 4;
        return 1;
    case 1: /* 64 bit */
        if ((r->o + 8) > r->n) {
            return -1;
        }
        r->data = r->b + r->o;
        r->len = 8;
        r->o += 8;
        return 1;
    default:
        return -1;
    }
}

/* ---- the protocol ---- */

enum { WPP_STATE_IDLE, WPP_STATE_VERSION_SENT, WPP_STATE_SETUP_SENT, WPP_STATE_READY };

/* The room for the bytes of a frame that did not fit in one read. */
#define WPP_RX_MAX 1024u

/* The longest payload the parser takes. A frame that says more is not a frame
 * this parser can hold: the stream is broken and cannot be put back in step. */
#define WPP_MAX_PAYLOAD (WPP_RX_MAX - 4u)

struct aa_wpp {
    struct aa_wpp_cfg cfg;
    int state;
    uint8_t rx[WPP_RX_MAX]; /* the bytes of a frame that did not fit in one read */
    size_t rx_n;
    int version_status;   /* what the phone answered: 0 is success */
    int64_t deadline;     /* when the phone should have said something, in ms */
};

struct aa_wpp *aa_wpp_create(const struct aa_wpp_cfg *cfg)
{
    struct aa_wpp *w;
    if (!cfg) {
        return 0;
    }
    w = calloc(1, sizeof(*w));
    if (!w) {
        return 0;
    }
    w->cfg = *cfg;
    w->state = WPP_STATE_IDLE;
    return w;
}

void aa_wpp_destroy(struct aa_wpp *w)
{
    free(w);
}

int aa_wpp_is_ready(const struct aa_wpp *w)
{
    return (w != NULL) && (w->state == WPP_STATE_READY);
}

/* The clock of the protocol, in milliseconds. */
static int64_t mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Sends one frame: the length, the type and the payload. The whole frame goes
 * out in one write; the transport may carry it in several packets, and the
 * reader puts them back together. The phone reads the length and the type from
 * the stream, not from the packet. */
static int wpp_send(struct aa_wpp *w, uint16_t type, const struct pb *msg)
{
    uint8_t frame[WPP_MAX_PAYLOAD + 4];
    size_t total;
    int rc;
    if (!w->cfg.send) {
        return -1;
    }
    if (msg->n > WPP_MAX_PAYLOAD) {
        /* Too long for the reader to hold: it would not be read back either. */
        LOGE(TAG, "the message of type %u is too long: %u bytes", (unsigned)type, (unsigned)msg->n);
        return -1;
    }
    total = 4u + msg->n;
    frame[0] = (uint8_t)(msg->n >> 8);
    frame[1] = (uint8_t)msg->n;
    frame[2] = (uint8_t)(type >> 8);
    frame[3] = (uint8_t)type;
    if (msg->n > 0) {
        memcpy(frame + 4, msg->b, msg->n);
    }
    rc = w->cfg.send(w->cfg.user, frame, total);
    if ((rc < 0) || ((size_t)rc != total)) {
        LOGE(TAG, "cannot send the message of type %u", (unsigned)type);
        return -1;
    }
    return 0;
}

/* The version request: what the head unit speaks and on which channels.
 *
 * The message carries the version and the channel the access point runs on,
 * in MHz. The phone matches that against its own Wi-Fi and answers -8 (no
 * supported channels) when it cannot.
 *
 * The band is not named in a field of its own: the two analyses of the
 * protocol number that field differently, so a value we send can mean one
 * band to one phone and something else to another. The channel in MHz says
 * the same thing without the ambiguity, and the head unit that works in the
 * field sends it that way too. */
static int wpp_send_version_request(struct aa_wpp *w)
{
    struct pb msg;
    int rc;
    memset(&msg, 0, sizeof msg);
    pb_int32(&msg, 1, WPP_VERSION_MAJOR); /* major version */
    pb_int32(&msg, 2, WPP_VERSION_MINOR); /* minor version */
    /* The channel we offer, in MHz. */
    if (w->cfg.channel > 0) {
        uint32_t mhz = 5000u + 5u * (uint32_t)w->cfg.channel;
        pb_int32(&msg, 4, (int32_t)mhz);
    }
    rc = wpp_send(w, WPP_WIFI_VERSION_REQUEST, &msg);
    pb_free(&msg);
    return rc;
}

/* The start request: the same endpoint, for the older phone versions. */
static int wpp_send_start_request(struct aa_wpp *w)
{
    struct pb msg;
    int rc;
    memset(&msg, 0, sizeof msg);
    if (w->cfg.ip_address != NULL) {
        pb_string(&msg, 1, w->cfg.ip_address);
    }
    pb_uint32(&msg, 2, w->cfg.port ? w->cfg.port : WPP_PROJECTION_PORT);
    rc = wpp_send(w, WPP_WIFI_START_REQUEST, &msg);
    pb_free(&msg);
    return rc;
}

/* The legacy path: the phone asks for the credentials of the network and we
 * answer with them. The setup information is the newer way of saying the same,
 * and a phone may use either. */
static int wpp_send_info_response(struct aa_wpp *w)
{
    struct pb msg;
    int rc;
    memset(&msg, 0, sizeof msg);
    if (w->cfg.ssid != NULL) {
        pb_string(&msg, 1, w->cfg.ssid);
    }
    if (w->cfg.passphrase != NULL) {
        pb_string(&msg, 2, w->cfg.passphrase);
    }
    if (w->cfg.bssid != NULL) {
        pb_string(&msg, 3, w->cfg.bssid);
    }
    pb_int32(&msg, 4, WPP_SECURITY_WPA2_PERSONAL);
    pb_int32(&msg, 5, 0);                 /* the access point is ours: static */
    rc = wpp_send(w, WPP_WIFI_INFO_RESPONSE, &msg);
    pb_free(&msg);
    return rc;
}

/* The setup information: the credentials of the network and the endpoint of
 * the projection, in one message. This is the newer way of saying it: the
 * phone waits for it instead of asking for the credentials.
 *
 * The fields are the ones the phone of the 17.3 generation reads:
 *   1 major version, 2 minor version, 3 the setup token, 4 the endpoint
 *   (1 the address, 2 the port), 5 the network (1 the name, 2 the address
 *   of the access point, 3 the passphrase, 4 the security mode, 6 the
 *   channels we support).
 *
 * The phone of the 16.x generation reads the network in the other message
 * (the info response), which we send as well, so that both find what they
 * expect. */
static int wpp_send_setup_info(struct aa_wpp *w)
{
    struct pb msg;
    struct pb net;
    struct pb ep;
    int rc;
    memset(&msg, 0, sizeof msg);
    memset(&net, 0, sizeof net);
    memset(&ep, 0, sizeof ep);
    pb_int32(&msg, 1, WPP_VERSION_MAJOR);
    pb_int32(&msg, 2, WPP_VERSION_MINOR);
    if (w->cfg.ip_address != NULL) {
        pb_string(&ep, 1, w->cfg.ip_address);
    }
    pb_int32(&ep, 2, (int32_t)(w->cfg.port ? w->cfg.port : WPP_PROJECTION_PORT));
    pb_msg(&msg, 4, &ep);
    if (w->cfg.ssid != NULL) {
        pb_string(&net, 1, w->cfg.ssid);
    }
    if (w->cfg.bssid != NULL) {
        pb_string(&net, 2, w->cfg.bssid);
    }
    if (w->cfg.passphrase != NULL) {
        pb_string(&net, 3, w->cfg.passphrase);
    }
    pb_int32(&net, 4, WPP_SECURITY_WPA2_PERSONAL);
    if (w->cfg.channel > 0) {
        uint32_t mhz = 5000u + 5u * (uint32_t)w->cfg.channel;
        pb_int32(&net, 6, (int32_t)mhz);
    }
    pb_msg(&msg, 5, &net);
    rc = wpp_send(w, WPP_WIFI_SETUP_INFO, &msg);
    pb_free(&net);
    pb_free(&ep);
    pb_free(&msg);
    return rc;
}

/* The start response: the endpoint the phone has to dial and the state. The
 * head unit sends it; the phone may send one too, and may send an empty start
 * request instead of waiting for ours. */
static int wpp_send_start_response(struct aa_wpp *w)
{
    struct pb msg;
    int rc;
    memset(&msg, 0, sizeof msg);
    if (w->cfg.ip_address != NULL) {
        pb_string(&msg, 1, w->cfg.ip_address);
    }
    pb_int32(&msg, 2, w->cfg.port ? w->cfg.port : WPP_PROJECTION_PORT);
    pb_int32(&msg, 3, WPP_STATUS_SUCCESS);
    rc = wpp_send(w, WPP_WIFI_START_RESPONSE, &msg);
    pb_free(&msg);
    return rc;
}

/* The answer to a ping: the same timestamp, in the field the phone used. The
 * two analyses of the protocol disagree about the number of that field, so the
 * answer echoes the request as it came in. */
static int wpp_send_ping_response(struct aa_wpp *w, const uint8_t *payload, size_t len)
{
    struct pb msg;
    int rc;
    memset(&msg, 0, sizeof msg);
    pb_raw(&msg, payload, len);
    rc = wpp_send(w, WPP_WIFI_PING_RESPONSE, &msg);
    pb_free(&msg);
    return rc;
}

/* What the phone said. */
/* The endpoint and the credentials go out: the phone has to know where to
 * dial and which network to join. They wait for the phone to say something,
 * because the phone reads them in the order of its own phases: the version
 * exchange comes first, the credentials and the endpoint after it. A phone that
 * stays quiet does not get them for ever: the tick sends them when the wait
 * is over. */
static void wpp_send_setup(struct aa_wpp *w)
{
    if (w->state != WPP_STATE_VERSION_SENT) {
        return;
    }
    if (wpp_send_setup_info(w) != 0) {
        LOGW(TAG, "the setup information could not be sent");
    }
    if (wpp_send_start_request(w) != 0) {
        LOGW(TAG, "the start request could not be sent");
    }
    w->state = WPP_STATE_SETUP_SENT;
}

static void wpp_on_message(struct aa_wpp *w, uint16_t type, const uint8_t *payload, size_t len)
{
    struct pbr r;
    uint32_t field, wire;
    unsigned major = 0, minor = 0;

    r.b = payload;
    r.n = len;
    r.o = 0;
    while (pbr_next(&r, &field, &wire) == 1) {
        switch (type) {
        case WPP_WIFI_VERSION_RESPONSE:
            if (field == 1) {
                major = (unsigned)r.val;    /* the number of the field differs */
            }
            else if (field == 2) {
                minor = (unsigned)r.val;
            } else if (field == 3) {
                LOGI(TAG, "the phone serial is %.*s", (int)r.len, (const char *)r.data);
            } else if (field == 4) {
                w->version_status = (int)r.val;
                LOGI(TAG, "the phone version status is %u", (unsigned)r.val);
            }
            else if (field == 7) {
                LOGI(TAG, "the phone gave a setup token of %u bytes", (unsigned)r.len);
            } else {
                /* a field the head unit does not know: ignore it */
            }
            break;
        case WPP_WIFI_START_RESPONSE:
            if (field == 3) {
                LOGI(TAG, "the phone answered the start request: status %u", (unsigned)r.val);
            }
            break;
        case WPP_WIFI_PING_REQUEST:
            break;         /* answered once, after the fields are read */
        case WPP_WIFI_START_REQUEST:
            break;         /* answered once, after the fields are read */
        case WPP_WIFI_INFO_REQUEST:
            break;         /* answered once, after the fields are read */
        case WPP_WIFI_CONNECTION_REJECTION:
            if (field == 1) {
                LOGW(TAG, "the phone refused the connection: reason %u", (unsigned)r.val);
            }
            if (w->cfg.on_rejected != NULL) {
                w->cfg.on_rejected(w->cfg.user, (field == 1) ? (int)r.val : 0);
            }
            break;
        default:
            break;
        }
    }

    if (type == WPP_WIFI_VERSION_RESPONSE) {
        LOGI(TAG, "the phone speaks WPP version %u.%u", major, minor);
    } else if (type == WPP_WIFI_INFO_REQUEST) {
        /* The phone asks for the credentials of the network. */
        LOGI(TAG, "the phone asked for the credentials of the network");
        if (wpp_send_info_response(w) != 0) {
            LOGW(TAG, "the credentials could not be sent");
        }
    } else if (type == WPP_WIFI_START_REQUEST) {
        /* The phone starts the projection itself: it sends the request when the
         * head unit did not, and waits for the answer. */
        LOGI(TAG, "the phone asked to start the projection");
        if (wpp_send_start_response(w) != 0) {
            LOGW(TAG, "the start answer could not be sent");
        }
    } else if (type == WPP_WIFI_PING_REQUEST) {
        /* The answer carries the timestamp in the field the phone used: the two
         * analyses of the protocol disagree about the number of that field. */
        LOGD(TAG, "a ping from the phone");
        if (wpp_send_ping_response(w, payload, len) != 0) {
            LOGW(TAG, "the ping could not be answered");
        }
    }

    /* What to answer next.
     *
     * The order the head units that work in the field agree on: the version
     * request goes out first, and the endpoint and the credentials follow when
     * the phone has said something. The phone asks for the credentials (the
     * older phones) or waits for them in the setup information (the newer
     * ones); we send both, so either phone finds what it expects. */
    if ((type == WPP_WIFI_VERSION_RESPONSE) && (w->state == WPP_STATE_VERSION_SENT)) {
        if (w->version_status != 0) {
            LOGW(TAG, "the phone does not accept this version: status %d", w->version_status);
        }
        wpp_send_setup(w);
    } else if ((type == WPP_WIFI_START_RESPONSE) && (w->state != WPP_STATE_READY)) {
        LOGI(TAG, "the phone is ready");
        w->state = WPP_STATE_READY;
        if (w->cfg.on_ready != NULL) {
            w->cfg.on_ready(w->cfg.user);
        }
    } else {
        /* The phone has said something else: it is there, so the endpoint and
         * the credentials can go out. */
        wpp_send_setup(w);
    }
}

int aa_wpp_start(struct aa_wpp *w)
{
    if ((w == NULL) || (w->state != WPP_STATE_IDLE)) {
        return -1;
    }
    LOGI(TAG, "the phone is on the Bluetooth link: asking its version");
    if (wpp_send_version_request(w) != 0) {
        return -1;
    }
    w->state = WPP_STATE_VERSION_SENT;
    w->deadline = mono_ms() + WPP_VERSION_TIMEOUT_MS;
    return 0;
}

void aa_wpp_tick(struct aa_wpp *w)
{
    if ((w == NULL) || (w->state != WPP_STATE_VERSION_SENT)) {
        return;
    }
    if (mono_ms() < w->deadline) {
        return;
    }
    LOGW(TAG, "the phone says nothing about the version: sending the setup anyway");
    wpp_send_setup(w);
}

int aa_wpp_feed(struct aa_wpp *w, const uint8_t *b, size_t n)
{
    size_t o = 0;
    if (!w) {
        return -1;
    }
    /* Whatever is left of the last frame first. */
    if (w->rx_n != 0) {
        size_t take = sizeof w->rx - w->rx_n;
        if (take > n) {
            take = n;
        }
        memcpy(w->rx + w->rx_n, b, take);
        w->rx_n += take;
        o = take;
        if (w->rx_n < 4) {
            return (int)o;
        }
        /* a whole frame? */
        {
            size_t flen = ((size_t)w->rx[0] << 8) | w->rx[1];
            if (flen > WPP_MAX_PAYLOAD) {
                LOGE(TAG, "the phone sent a frame of %u bytes: too long", (unsigned)flen);
                return -1;
            }
            if (w->rx_n < (4 + flen)) {
                return (int)o;
            }
            wpp_on_message(w, (uint16_t)(((size_t)w->rx[2] << 8) | w->rx[3]), w->rx + 4, flen);
            memmove(w->rx, w->rx + 4 + flen, w->rx_n - 4 - flen);
            w->rx_n -= 4 + flen;
        }
    }
    while ((o + 4) <= n) {
        size_t flen = ((size_t)b[o] << 8) | b[o + 1];
        uint16_t type = (uint16_t)(((size_t)b[o + 2] << 8) | b[o + 3]);
        if (flen > WPP_MAX_PAYLOAD) {
            LOGE(TAG, "the phone sent a frame of %u bytes: too long", (unsigned)flen);
            return -1;
        }
        if ((o + 4 + flen) > n) {
            break; /* the rest comes with the next read */
        }
        wpp_on_message(w, type, b + o + 4, flen);
        o += 4 + flen;
    }
    /* The rest is a frame that is not complete yet. */
    if (o < n) {
        size_t left = n - o;
        if (left > sizeof w->rx) {
            LOGE(TAG, "the phone sent more than one frame's worth of bytes");
            return -1;
        }
        memcpy(w->rx, b + o, left);
        w->rx_n = left;
    }
    return (int)n;
}

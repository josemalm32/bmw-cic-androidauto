/*
 * Minimal Bluetooth SDP server for Android Auto and the hands-free profile.
 */
#include "bt_sdp.h"

#include <string.h>

#define SDP_ERROR_RSP 0x01u
#define SDP_SERVICE_SEARCH_REQ 0x02u
#define SDP_SERVICE_SEARCH_RSP 0x03u
#define SDP_SERVICE_ATTR_REQ 0x04u
#define SDP_SERVICE_ATTR_RSP 0x05u
#define SDP_SERVICE_SEARCH_ATTR_REQ 0x06u
#define SDP_SERVICE_SEARCH_ATTR_RSP 0x07u

/* 4de17a00-52cb-11e6-bdf4-0800200c9a66. The tail is Microsoft's base, not the
 * Bluetooth one, so the UUID cannot be shortened to 0x4de17a00: a search for it
 * arrives as the full 128 bits, which is what the record holds. */
const uint8_t BT_UUID_AA_ACCESSORY[16] = {
    0x4d, 0xe1, 0x7a, 0x00, 0x52, 0xcb, 0x11, 0xe6,
    0xbd, 0xf4, 0x08, 0x00, 0x20, 0x0c, 0x9a, 0x66,
};

static void put_be16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static uint16_t get_be16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

/* ---- Data elements ---- */

struct elem {
    uint8_t type; /* 1 uint, 3 UUID, 6 sequence, ... */
    const uint8_t *data;
    size_t len;
};

/* Reads the element at p; returns the bytes it takes, 0 if it does not fit. */
static size_t elem_read(const uint8_t *p, size_t avail, struct elem *e)
{
    size_t h = 1;
    if (avail < 1)
        return 0;
    e->type = p[0] >> 3;
    switch (p[0] & 0x07u) {
    case 5:
        if (avail < 2)
            return 0;
        e->len = p[1];
        h = 2;
        break;
    case 6:
        if (avail < 3)
            return 0;
        e->len = get_be16(p + 1);
        h = 3;
        break;
    case 7:
        return 0; /* 32-bit lengths: nothing we exchange needs one */
    default:
        /* The size index gives the length of the value: 1, 2, 4, 8 or 16 bytes
         * for the fixed sizes. A UUID uses the same sizes: 16, 32, 64 or 128
         * bits. The phone's stack accepts only the 16 and 32 bit ones and the
         * 128 bit one, and refuses a request over any other length, so the
         * others are not read here either. */
        if (e->type == 3 && (p[0] & 0x07u) != 1u && (p[0] & 0x07u) != 2u &&
            (p[0] & 0x07u) != 4u)
            return 0;
        e->len = e->type == 0 ? 0 : (size_t)1 << (p[0] & 0x07u);
        break;
    }
    if (h + e->len > avail)
        return 0;
    e->data = p + h;
    return h + e->len;
}

/* ---- Our records: Android Auto, the hands-free profile and Device ID ---- */

#define PNP_RECORD_HANDLE 0x00010002u
#define AA_RECORD_HANDLE 0x00010003u
#define HFP_RECORD_HANDLE 0x00010004u
#define RECORDS 3
static const uint32_t HANDLES[RECORDS] = {PNP_RECORD_HANDLE, AA_RECORD_HANDLE, HFP_RECORD_HANDLE};

/* Attribute values, each one whole data element. */
/* The Android Auto service class: the 128 bit UUID of the service, and only
 * it. The phone's stack compares the UUIDs of a record by their length, and a
 * 16 bit one beside the 128 bit one makes it lose the record: the serial port
 * UUID belongs in the profile descriptor list, where the head unit that works
 * in the field has it. */
static const uint8_t A_AA_CLASS[] = {0x35, 17, 0x1c, 0x4d, 0xe1, 0x7a, 0x00, 0x52, 0xcb, 0x11,
                                     0xe6, 0xbd, 0xf4, 0x08, 0x00, 0x20, 0x0c, 0x9a, 0x66};
/* The Android Auto service runs over RFCOMM: the protocol descriptor list names
 * L2CAP and then RFCOMM with the channel. */
static const uint8_t A_AA_PROTO[] = {0x35, 12, 0x35, 3, 0x19, 0x01, 0x00, /* L2CAP */
                                     0x35, 5, 0x19, 0x00, 0x03, 0x08, BT_SDP_AA_SERVER_CH};
/* The hands-free service: the phone pairs it, and the Android Auto app of the
 * phone watches the state of the profile. A head unit that offers nothing else
 * is passed over. The head unit is the hands-free side here: the phone is the
 * audio gateway (0x111f) and the head unit connects to it, so the head unit
 * publishes the hands-free class (0x111e) with the generic audio one, the way
 * the phone's own hands-free client does. */
static const uint8_t A_HFP_CLASS[] = {0x35, 6, 0x19, 0x11, 0x1e, /* Hands-Free */
                                      0x19, 0x12, 0x03}; /* Generic Audio */
static const uint8_t A_HFP_PROTO[] = {0x35, 12, 0x35, 3, 0x19, 0x01, 0x00, /* L2CAP */
                                      0x35, 5, 0x19, 0x00, 0x03, 0x08, BT_SDP_HFP_SERVER_CH};
static const uint8_t A_HFP_PROFILE[] = {0x35, 8, 0x35, 6, 0x19, 0x11, 0x1e, 0x09, 0x01, 0x08};
/* The features of the hands-free side, in the attribute the phone asks for: the
 * voice recognition, the remote volume and the wide band. */
static const uint8_t A_HFP_FEATURES[] = {0x09, 0x00, 0x9c};
static const uint8_t A_HFP_NAME[] = {0x25, 10, 'H', 'a', 'n', 'd', 's', '-', 'F', 'r', 'e', 'e'};
static const uint8_t A_BROWSE[] = {0x35, 3, 0x19, 0x10, 0x02};
static const uint8_t A_AVAIL[] = {0x08, 0xff};
static const uint8_t A_AA_PROFILE[] = {0x35, 8, 0x35, 6, 0x19, 0x11, 0x01, 0x09, 0x01, 0x02};
static const uint8_t A_AA_NAME[] = {0x25, 12, 'A', 'n', 'd', 'r', 'o', 'i', 'd', ' ', 'A', 'u', 't', 'o'};
static const uint8_t A_PNP_CLASS[] = {0x35, 3, 0x19, 0x12, 0x00};
static const uint8_t A_PNP_PROFILE[] = {0x35, 8, 0x35, 6, 0x19, 0x12, 0x00, 0x09, 0x01, 0x03};
static const uint8_t A_PNP_SPEC[] = {0x09, 0x01, 0x03};    /* Device ID 1.3 */
static const uint8_t A_PNP_VENDOR[] = {0x09, 0x0b, 0xda};  /* the adapter's own USB ids: Realtek, */
static const uint8_t A_PNP_PRODUCT[] = {0x09, 0xc8, 0x20}; /* RTL8821CU */
static const uint8_t A_PNP_VERSION[] = {0x09, 0x01, 0x00};
static const uint8_t A_PNP_PRIMARY[] = {0x28, 0x01};
static const uint8_t A_PNP_SOURCE[] = {0x09, 0x00, 0x02};  /* vendor id from the USB Implementers Forum */

struct attr {
    uint16_t id;
    const uint8_t *val;
    size_t len;
};
#define A(id, v) {id, v, sizeof(v)}
static const struct attr PNP_ATTRS[] = {
    A(0x0001, A_PNP_CLASS),   A(0x0005, A_BROWSE),      A(0x0009, A_PNP_PROFILE),
    A(0x0200, A_PNP_SPEC),    A(0x0201, A_PNP_VENDOR),  A(0x0202, A_PNP_PRODUCT),
    A(0x0203, A_PNP_VERSION), A(0x0204, A_PNP_PRIMARY), A(0x0205, A_PNP_SOURCE),
};
static const struct attr AA_ATTRS[] = {
    A(0x0001, A_AA_CLASS), A(0x0004, A_AA_PROTO),   A(0x0005, A_BROWSE),
    A(0x0008, A_AVAIL),    A(0x0009, A_AA_PROFILE), A(0x0100, A_AA_NAME),
};
static const struct attr HFP_ATTRS[] = {
    A(0x0001, A_HFP_CLASS), A(0x0004, A_HFP_PROTO),   A(0x0005, A_BROWSE),
    A(0x0008, A_AVAIL),    A(0x0009, A_HFP_PROFILE), A(0x0100, A_HFP_NAME),
    A(0x0311, A_HFP_FEATURES),
};

/* Is attribute id in the request's AttributeIDList (uint16 ids and uint32 ranges)? */
static int attr_wanted(const struct elem *ids, uint16_t id)
{
    size_t o = 0, n;
    struct elem e;
    while ((n = elem_read(ids->data + o, ids->len - o, &e)) != 0) {
        if (e.type == 1 && e.len == 2 && get_be16(e.data) == id)
            return 1;
        if (e.type == 1 && e.len == 4 && id >= get_be16(e.data) && id <= get_be16(e.data + 2))
            return 1;
        o += n;
    }
    return 0;
}

/* The attributes of every record, and how many there are. */
static const struct attr *const TABLES[RECORDS] = {PNP_ATTRS, AA_ATTRS, HFP_ATTRS};
static const size_t COUNTS[RECORDS] = {
    sizeof(PNP_ATTRS) / sizeof(PNP_ATTRS[0]),
    sizeof(AA_ATTRS) / sizeof(AA_ATTRS[0]),
    sizeof(HFP_ATTRS) / sizeof(HFP_ATTRS[0]),
};

/* The wanted attributes of record r as one sequence. All records are under 256 bytes. */
static size_t build_record(int r, const struct elem *ids, uint8_t *out)
{
    const struct attr *a = TABLES[r];
    size_t n = COUNTS[r];
    size_t o = 2;
    if (attr_wanted(ids, 0x0000)) { /* ServiceRecordHandle */
        static const uint8_t h[4] = {0x09, 0x00, 0x00, 0x0a}; /* id 0x0000, then a uint32 */
        memcpy(out + o, h, 4);
        put_be32(out + o + 4, HANDLES[r]);
        o += 8;
    }
    for (size_t i = 0; i < n; i++) {
        if (!attr_wanted(ids, a[i].id))
            continue;
        out[o++] = 0x09;
        put_be16(out + o, a[i].id);
        memcpy(out + o + 2, a[i].val, a[i].len);
        o += 2 + a[i].len;
    }
    out[0] = 0x35;
    out[1] = (uint8_t)(o - 2);
    return o;
}

/* A record matches a search pattern when it contains every UUID of it. The
 * phone looks for a UUID anywhere in the record, the sequences included, so the
 * search descends into them. The UUIDs are compared in their 128 bit form, the
 * way the phone's stack does it: a 16 or 32 bit UUID is the base UUID with the
 * value in the first bytes. */

/* The Bluetooth base UUID: 00000000-0000-1000-8000-00805f9b34fb. */
static const uint8_t BASE_UUID[16] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
                                       0x80, 0x00, 0x00, 0x80, 0x5f, 0x9b, 0x34, 0xfb};

/* The 128 bit form of a UUID of 2, 4 or 16 bytes. Any other length is not a
 * UUID at all, and the phone's stack refuses the request over it. The 16 and
 * 32 bit UUIDs are the base one with the value in the first bytes, the way the
 * phone's stack builds them. */
static int uuid_expand(uint8_t *out, const uint8_t *uuid, size_t len)
{
    int ok = 0;

    memcpy(out, BASE_UUID, 16);
    if (len == 2u) {
        out[2] = uuid[0];
        out[3] = uuid[1];
        ok = 1;
    } else if (len == 4u) {
        memcpy(out, uuid, 4);
        ok = 1;
    } else if (len == 16u) {
        memcpy(out, uuid, 16);
        ok = 1;
    } else {
        ok = 0; /* not a UUID the phone's stack would accept */
    }
    return ok;
}

/* Does the range of elements hold this UUID? The walk goes into the nested
 * sequences, the way the phone's stack does it, but it does not call itself:
 * the ranges to look at are kept in a stack of their own. */
#define UUID_SCAN_MAX_DEPTH 3

static int scan_uuid(const uint8_t *p, size_t len, const uint8_t *want)
{
    struct range {
        const uint8_t *p;
        size_t len;
        size_t off;
        int depth;
    } stack[UUID_SCAN_MAX_DEPTH + 1];
    int top = 0;
    int found = 0;

    stack[0].p = p;
    stack[0].len = len;
    stack[0].off = 0;
    stack[0].depth = 0;

    while ((top >= 0) && (found == 0)) {
        struct range *r = &stack[top];
        size_t n;
        struct elem e;
        int descended = 0;

        while ((r->off < r->len) && (descended == 0) && (found == 0)) {
            n = elem_read(r->p + r->off, r->len - r->off, &e);
            if (n == 0) {
                break;
            }
            r->off += n;
            if (e.type == 3) { /* a UUID */
                uint8_t c[16];
                if ((uuid_expand(c, e.data, e.len) != 0) && (memcmp(c, want, 16) == 0)) {
                    found = 1;
                }
            } else if ((e.type == 6) && (r->depth < UUID_SCAN_MAX_DEPTH)) { /* a sequence */
                stack[top + 1].p = e.data;
                stack[top + 1].len = e.len;
                stack[top + 1].off = 0;
                stack[top + 1].depth = r->depth + 1;
                top++;
                descended = 1;
            }
        }
        if (descended == 0) {
            top--; /* this range is done: back to the one that holds it */
        }
    }
    return found;
}

/* Does the record carry this UUID? */
static int record_has_uuid(int r, const uint8_t *want)
{
    int found = 0;
    size_t i = 0;

    while ((i < COUNTS[r]) && (found == 0)) {
        if (scan_uuid(TABLES[r][i].val, TABLES[r][i].len, want) != 0) {
            found = 1;
        }
        i++;
    }
    return found;
}

/* The pattern of a search is a list of UUIDs. The phone's stack accepts only
 * the 2, 4 and 16 byte ones, and refuses the whole request over any other
 * length; elem_read does the same, so a pattern we cannot read comes back
 * short. Ours refuses the request as well, so that a phone which asks with a
 * UUID we cannot read is told the request was wrong, and does not take an
 * empty answer for "there is no such service". */
static int pattern_ok(const struct elem *pattern)
{
    size_t o = 0, n;
    struct elem e;
    int ok = 1;

    while ((ok != 0) && (o < pattern->len)) {
        n = elem_read(pattern->data + o, pattern->len - o, &e);
        if (n == 0) {
            ok = 0; /* an element the phone's stack would refuse */
        } else {
            o += n;
            if (e.type != 3) {
                ok = 0; /* only a UUID can be in a pattern */
            }
        }
    }
    return ok;
}

/* A record matches a search pattern when it contains every UUID of it. */
static int record_matches(int r, const struct elem *pattern)
{
    size_t o = 0;
    int uuids = 0;
    int matched = 1;

    while (matched != 0) {
        struct elem e;
        size_t n = elem_read(pattern->data + o, pattern->len - o, &e);
        if (n == 0) {
            break;
        }
        o += n;
        matched = 0;
        if (e.type == 3) { /* only a UUID can be in a pattern */
            uint8_t want[16];
            if ((uuid_expand(want, e.data, e.len) != 0) && (record_has_uuid(r, want) != 0)) {
                matched = 1;
            }
        }
        if (matched != 0) {
            uuids++;
        }
    }
    return (matched != 0) && (uuids > 0);
}

static size_t sdp_error(uint8_t *out, uint16_t tid, uint16_t code)
{
    out[0] = SDP_ERROR_RSP;
    put_be16(out + 1, tid);
    put_be16(out + 3, 2);
    put_be16(out + 5, code);
    return 7;
}

size_t bt_sdp_server_handle(const uint8_t *req, size_t req_len, uint8_t *out, size_t out_cap)
{
    struct elem pattern = {0, NULL, 0}, ids = {0, NULL, 0};
    uint8_t list[640];
    size_t list_len = 0, o = 0, n;

    if (!req || !out || req_len < 5 || out_cap < 64)
        return 0;
    uint8_t pdu = req[0];
    uint16_t tid = get_be16(req + 1);
    size_t plen = get_be16(req + 3);
    const uint8_t *p = req + 5;
    if (plen + 5u > req_len)
        return sdp_error(out, tid, 0x0004); /* invalid PDU size */

    if (pdu != SDP_SERVICE_SEARCH_REQ && pdu != SDP_SERVICE_ATTR_REQ && pdu != SDP_SERVICE_SEARCH_ATTR_REQ)
        return sdp_error(out, tid, 0x0003); /* invalid request syntax */
    int only = -1;
    if (pdu == SDP_SERVICE_ATTR_REQ) {
        if (plen < 4)
            return sdp_error(out, tid, 0x0003);
        uint32_t h = ((uint32_t)get_be16(p) << 16) | get_be16(p + 2);
        for (int r = 0; r < RECORDS; r++)
            if (HANDLES[r] == h)
                only = r;
        if (only < 0)
            return sdp_error(out, tid, 0x0002); /* invalid service record handle */
        o = 4;
    } else {
        if (!(n = elem_read(p, plen, &pattern)) || pattern.type != 6)
            return sdp_error(out, tid, 0x0003);
        if (!pattern_ok(&pattern))
            return sdp_error(out, tid, 0x0003); /* a UUID the phone's stack refuses */
        o = n;
    }
    if (o + 2 > plen)
        return sdp_error(out, tid, 0x0003);
    size_t max = get_be16(p + o); /* MaximumServiceRecordCount or MaximumAttributeByteCount */
    o += 2;

    if (pdu == SDP_SERVICE_SEARCH_REQ) {
        unsigned count = 0;
        for (int r = 0; r < RECORDS; r++) {
            if (count < max && record_matches(r, &pattern)) {
                put_be32(out + 9 + 4 * count, HANDLES[r]);
                count++;
            }
        }
        put_be16(out + 5, (uint16_t)count);
        put_be16(out + 7, (uint16_t)count);
        o = 9 + 4 * count;
        out[o++] = 0; /* no continuation */
        out[0] = SDP_SERVICE_SEARCH_RSP;
        put_be16(out + 1, tid);
        put_be16(out + 3, (uint16_t)(o - 5));
        return o;
    }

    if (!(n = elem_read(p + o, plen - o, &ids)) || ids.type != 6 || max < 7)
        return sdp_error(out, tid, 0x0003);
    o += n;
    /* Continuation state: ours is the 2-byte offset into the list, which is the same each time it is built. */
    size_t from = 0;
    if (o < plen && p[o] == 2 && o + 3 <= plen)
        from = get_be16(p + o + 1);
    else if (o < plen && p[o] != 0)
        return sdp_error(out, tid, 0x0005); /* invalid continuation state */

    if (only >= 0) {
        list_len = build_record(only, &ids, list);
    } else {
        list_len = 3; /* a sequence with a 16-bit length: two records can pass 255 bytes */
        for (int r = 0; r < RECORDS; r++)
            if (record_matches(r, &pattern))
                list_len += build_record(r, &ids, list + list_len);
        list[0] = 0x36;
        put_be16(list + 1, (uint16_t)(list_len - 3));
    }
    if (from > list_len)
        return sdp_error(out, tid, 0x0005);
    size_t part = list_len - from;
    if (part > max)
        part = max;
    if (part > out_cap - 10)
        part = out_cap - 10;
    out[0] = pdu == SDP_SERVICE_ATTR_REQ ? SDP_SERVICE_ATTR_RSP : SDP_SERVICE_SEARCH_ATTR_RSP;
    put_be16(out + 1, tid);
    put_be16(out + 5, (uint16_t)part);
    memcpy(out + 7, list + from, part);
    o = 7 + part;
    if (from + part < list_len) {
        out[o++] = 2;
        put_be16(out + o, (uint16_t)(from + part));
        o += 2;
    } else {
        out[o++] = 0;
    }
    put_be16(out + 3, (uint16_t)(o - 5));
    return o;
}


/* Recursively scans SDP Data Elements for DES { UUID16(0x0003), uint8(ch) }. */
static int scan_rfcomm_ch(const uint8_t *p, size_t len)
{
    size_t i = 0;
    while (i < len) {
        uint8_t hdr = p[i++];
        uint8_t type = hdr >> 3;
        uint8_t sz_idx = hdr & 0x07u;
        size_t elen = 0;

        if (type == 0)
            continue;
        if (sz_idx <= 4) {
            elen = (size_t)1u << sz_idx;
        } else if (sz_idx == 5) {
            if (i + 1 > len)
                return -1;
            elen = p[i++];
        } else if (sz_idx == 6) {
            if (i + 2 > len)
                return -1;
            elen = get_be16(p + i);
            i += 2;
        } else {
            if (i + 4 > len)
                return -1;
            elen = ((size_t)p[i] << 24) | ((size_t)p[i + 1] << 16) | ((size_t)p[i + 2] << 8) |
                   p[i + 3];
            i += 4;
        }
        if (i + elen > len)
            return -1;

        /* DES (type 6): check if it is { UUID16(0x0003), uint8(ch) } or recurse. */
        if (type == 6) {
            if (elen >= 5 && p[i] == 0x19 && get_be16(p + i + 1) == 0x0003u && p[i + 3] == 0x08) {
                int ch = p[i + 4];
                if (ch >= 1 && ch <= 30)
                    return ch;
            }
            int nested = scan_rfcomm_ch(p + i, elen);
            if (nested > 0)
                return nested;
        }
        i += elen;
    }
    return -1;
}

int bt_sdp_client_parse_rfcomm_ch(const uint8_t *rsp, size_t rsp_len)
{
    if (!rsp || rsp_len < 7 || rsp[0] != SDP_SERVICE_SEARCH_ATTR_RSP)
        return -1;
    uint16_t plen = get_be16(rsp + 3);
    if ((size_t)plen + 5u > rsp_len || plen < 3)
        return -1;
    uint16_t list_bytes = get_be16(rsp + 5);
    if ((size_t)list_bytes + 2u > plen)
        return -1;
    return scan_rfcomm_ch(rsp + 7, list_bytes);
}

"""The Bluetooth SDP server must answer the query the phone sends to find a head unit.

The phone looks for the Android Auto accessory UUID 4de17a00-52cb-11e6-bdf4-0800200c9a66
in the SDP records of the devices around it. If the server does not answer with that
record, the phone never asks for the RFCOMM channel and the head unit stays invisible.

The test builds the requests a phone sends (a service search and a service search
with attributes), runs them through the real server and checks the answers. The
requests are the ones the phone sent to the car that got the log this test came from.
"""
from pathlib import Path
import subprocess
import tempfile

src = Path(__file__).resolve().parents[1] / "src"

code = r"""
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <assert.h>
#include "bt_sdp.h"

/* The Android Auto accessory UUID, as it goes on the wire. */
static const uint8_t AA_UUID[16] = {
    0x4d, 0xe1, 0x7a, 0x00, 0x52, 0xcb, 0x11, 0xe6,
    0xbd, 0xf4, 0x08, 0x00, 0x20, 0x0c, 0x9a, 0x66,
};
static const uint8_t IAP2_UUID[16] = {
    0x00, 0x00, 0x00, 0x00, 0xde, 0xca, 0xfa, 0xde,
    0xde, 0xca, 0xde, 0xaf, 0xde, 0xca, 0xca, 0xff,
};
#define AA_HANDLE 0x00010003u
#define IAP2_HANDLE 0x00010001u
#define HFP_HANDLE 0x00010004u
#define PNP_HANDLE 0x00010002u

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }

/* A service search request for one 128 bit UUID. */
static size_t build_search(uint8_t *out, const uint8_t uuid[16], uint16_t tid)
{
    size_t o = 0;
    out[o++] = 0x02; /* SDP_SERVICE_SEARCH_REQ */
    put16(out + o, tid); o += 2;
    size_t plen_at = o;
    o += 2;
    out[o++] = 0x35; out[o++] = 17;      /* a sequence with one element */
    out[o++] = 0x1c;                     /* a 128 bit UUID */
    memcpy(out + o, uuid, 16); o += 16;
    put16(out + o, 16); o += 2;            /* max 16 records, a raw uint16 */
    put16(out + plen_at, (uint16_t)(o - plen_at - 2));
    return o;
}

/* A service search request for one 16 bit UUID. */
static size_t build_search_u16(uint8_t *out, uint16_t uuid, uint16_t tid)
{
    size_t o = 0;
    out[o++] = 0x02; /* SDP_SERVICE_SEARCH_REQ */
    put16(out + o, tid); o += 2;
    size_t plen_at = o;
    o += 2;
    out[o++] = 0x35; out[o++] = 3;       /* a sequence with one element */
    out[o++] = 0x19;                     /* a 16 bit UUID */
    put16(out + o, uuid); o += 2;
    put16(out + o, 16); o += 2;            /* max 16 records, a raw uint16 */
    put16(out + plen_at, (uint16_t)(o - plen_at - 2));
    return o;
}

/* A service search with attributes: the UUID plus the class and protocol lists. */
static size_t build_search_attr(uint8_t *out, const uint8_t uuid[16], uint16_t tid)
{
    size_t o = 0;
    out[o++] = 0x06; /* SDP_SERVICE_SEARCH_ATTR_REQ */
    put16(out + o, tid); o += 2;
    size_t plen_at = o;
    o += 2;
    out[o++] = 0x35; out[o++] = 17;
    out[o++] = 0x1c;
    memcpy(out + o, uuid, 16); o += 16;
    put16(out + o, 512); o += 2;           /* max bytes, a raw uint16 */
    out[o++] = 0x35; out[o++] = 6;                    /* two attribute ids */
    out[o++] = 0x09; put16(out + o, 0x0001); o += 2;  /* ServiceClassIDList */
    out[o++] = 0x09; put16(out + o, 0x0004); o += 2;  /* ProtocolDescriptorList */
    out[o++] = 0;                            /* continuation state: none */
    put16(out + plen_at, (uint16_t)(o - plen_at - 2));
    return o;
}

static int has_bytes(const uint8_t *hay, size_t n, const uint8_t *needle, size_t nl)
{
    for (size_t i = 0; i + nl <= n; i++)
        if (!memcmp(hay + i, needle, nl))
            return 1;
    return 0;
}

/* The phone reads the answer the way its own stack does: the attribute lists
 * are a sequence, every record in them is a sequence, every attribute is an
 * id followed by its value, and the value of the class list is a sequence of
 * UUIDs. This walks the answer that way and finds the first UUID of the class
 * list of a record. */

/* The bytes the element takes, header and value together. */
static size_t elem_len(const uint8_t *p, size_t avail)
{
    switch (p[0] & 0x07u) {
    case 0: return avail >= 2 ? 2 : 0;
    case 1: return avail >= 3 ? 3 : 0;
    case 2: return avail >= 5 ? 5 : 0;
    case 3: return avail >= 9 ? 9 : 0;
    case 4: return avail >= 17 ? 17 : 0;
    case 5: return avail >= 2 ? 2 + p[1] : 0;
    case 6: return avail >= 3 ? 3 + ((size_t)p[1] << 8) + p[2] : 0;
    default: return avail >= 5 ? 5 + ((size_t)p[1] << 24) + ((size_t)p[2] << 16) +
                                      ((size_t)p[3] << 8) + p[4] : 0;
    }
}

/* The bytes of the header of an element: the descriptor and its length. */
static size_t elem_header(const uint8_t *p)
{
    switch (p[0] & 0x07u) {
    case 0: case 1: case 2: case 3: case 4: return 1;
    case 5: return 2;
    case 6: return 3;
    default: return 5;
    }
}

/* The first UUID inside a sequence of elements. */
static int first_uuid(const uint8_t *p, size_t len, const uint8_t **uuid, size_t *uuid_len)
{
    size_t o = 0;
    while (o < len) {
        size_t k = elem_len(p + o, len - o);
        if (k == 0 || o + k > len)
            return 0;
        if ((p[o] >> 3) == 3) { /* a UUID */
            *uuid = p + o + 1;
            *uuid_len = k - 1;
            return 1;
        }
        o += k;
    }
    return 0;
}

/* The first UUID of the class list of one record, the way the phone takes it:
 * the first one it finds. */
static int record_class_uuid(const uint8_t *rec, size_t rec_len, const uint8_t **uuid,
                             size_t *uuid_len)
{
    size_t ro = 0;
    while (ro < rec_len) {
        size_t m = elem_len(rec + ro, rec_len - ro);
        if (m == 0 || ro + m > rec_len)
            return 0;
        if ((rec[ro] >> 3) == 1 && (rec[ro] & 0x07u) == 1 && m == 3) {
            uint16_t id = (uint16_t)((rec[ro + 1] << 8) | rec[ro + 2]);
            if (id == 0x0001) { /* the class list */
                const uint8_t *v = rec + ro + 3;
                size_t vl = rec_len - ro - 3;
                size_t vo = 0;
                while (vo < vl) {
                    size_t k = elem_len(v + vo, vl - vo);
                    if (k == 0 || vo + k > vl)
                        return 0;
                    if ((v[vo] >> 3) == 6) /* the class list is a sequence */
                        return first_uuid(v + vo + elem_header(v + vo),
                                          k - elem_header(v + vo), uuid, uuid_len);
                    vo += k;
                }
                return 0;
            }
        }
        ro += m;
    }
    return 0;
}

/* The records of an answer: the attribute lists are a sequence of sequences, so
 * the outer sequence holds one sequence per record. */
static int count_records(const uint8_t *p, size_t len)
{
    int n = 0;
    size_t o, k;
    if (len == 0)
        return 0;
    k = elem_len(p, len);
    if (k == 0 || k > len || (p[0] >> 3) != 6)
        return 0;
    o = elem_header(p); /* inside the outer sequence */
    while (o < k) {
        size_t m = elem_len(p + o, k - o);
        if (m == 0 || o + m > k)
            break;
        if ((p[o] >> 3) == 6)
            n++;
        o += m;
    }
    return n;
}

/* How many UUIDs the class list of one record holds. The phone's stack
 * compares the UUIDs of a record by their length, so a 16 bit one beside the
 * 128 bit one of the Android Auto service makes it lose the record. */
static int record_class_uuids(const uint8_t *rec, size_t rec_len)
{
    size_t ro = 0;
    while (ro < rec_len) {
        size_t m = elem_len(rec + ro, rec_len - ro);
        if (m == 0 || ro + m > rec_len)
            return 0;
        if ((rec[ro] >> 3) == 1 && (rec[ro] & 0x07u) == 1 && m == 3) {
            uint16_t id = (uint16_t)((rec[ro + 1] << 8) | rec[ro + 2]);
            if (id == 0x0001) { /* the class list */
                const uint8_t *v = rec + ro + 3;
                size_t vl = rec_len - ro - 3;
                size_t vo = 0;
                while (vo < vl) {
                    size_t k = elem_len(v + vo, vl - vo);
                    if (k == 0 || vo + k > vl)
                        return 0;
                    if ((v[vo] >> 3) == 6) { /* the class list is a sequence */
                        const uint8_t *in = v + vo + elem_header(v + vo);
                        size_t inl = k - elem_header(v + vo);
                        size_t io = 0;
                        int n = 0;
                        while (io < inl) {
                            size_t ik = elem_len(in + io, inl - io);
                            if (ik == 0 || io + ik > inl)
                                break;
                            if ((in[io] >> 3) == 3)
                                n++;
                            io += ik;
                        }
                        return n;
                    }
                    vo += k;
                }
                return 0;
            }
        }
        ro += m;
    }
    return 0;
}

/* The class UUID of the record with the given index. */
static int class_uuid_of_record(const uint8_t *p, size_t len, int index, const uint8_t **uuid,
                                size_t *uuid_len)
{
    int n = 0;
    size_t o, k;
    if (len == 0)
        return 0;
    k = elem_len(p, len);
    if (k == 0 || k > len || (p[0] >> 3) != 6)
        return 0;
    o = elem_header(p);
    while (o < k) {
        size_t m = elem_len(p + o, k - o);
        if (m == 0 || o + m > k)
            break;
        if ((p[o] >> 3) == 6) {
            if (n == index)
                return record_class_uuid(p + o + elem_header(p + o), m - elem_header(p + o),
                                        uuid, uuid_len);
            n++;
        }
        o += m;
    }
    return 0;
}

/* How many UUIDs the class list of the record with the given index holds. */
static int class_uuids_of_record(const uint8_t *p, size_t len, int index)
{
    int n = 0;
    size_t o, k;
    if (len == 0)
        return 0;
    k = elem_len(p, len);
    if (k == 0 || k > len || (p[0] >> 3) != 6)
        return 0;
    o = elem_header(p);
    while (o < k) {
        size_t m = elem_len(p + o, k - o);
        if (m == 0 || o + m > k)
            break;
        if ((p[o] >> 3) == 6) {
            if (n == index)
                return record_class_uuids(p + o + elem_header(p + o), m - elem_header(p + o));
            n++;
        }
        o += m;
    }
    return 0;
}

/* The handles the answer carries, one per record. */
static uint32_t handles_in(const uint8_t *rsp, size_t rl, uint32_t *out, int max)
{
    uint32_t n = 0;
    if (rl < 9 || rsp[0] != 0x03)
        return 0;
    uint16_t count = (uint16_t)((rsp[5] << 8) | rsp[6]);
    for (uint16_t i = 0; i < count && (int)n < max; i++) {
        const uint8_t *h = rsp + 9 + 4 * i;
        if (h + 4 > rsp + rl)
            break;
        out[n++] = ((uint32_t)h[0] << 24) | ((uint32_t)h[1] << 16) | ((uint32_t)h[2] << 8) | h[3];
    }
    return n;
}

int main(void)
{
    uint8_t req[128], rsp[1024];
    size_t n, rl;
    uint32_t handles[8];

    /* 1. The phone searches for the Android Auto UUID. The answer must name our record. */
    n = build_search(req, AA_UUID, 0x0001);
    rl = bt_sdp_server_handle(req, n, rsp, sizeof rsp);
    assert(rl > 0);
    assert(rsp[0] == 0x03); /* SDP_SERVICE_SEARCH_RSP */
    uint32_t nh = handles_in(rsp, rl, handles, 8);
    assert(nh >= 1);
    int found = 0;
    for (uint32_t i = 0; i < nh; i++)
        if (handles[i] == AA_HANDLE)
            found = 1;
    assert(found); /* the Android Auto record must be in the answer */

    /* 2. The phone asks for the class and the protocol of that record. */
    n = build_search_attr(req, AA_UUID, 0x0002);
    rl = bt_sdp_server_handle(req, n, rsp, sizeof rsp);
    assert(rl > 0);
    assert(rsp[0] == 0x07); /* SDP_SERVICE_SEARCH_ATTR_RSP */
    assert(has_bytes(rsp, rl, AA_UUID, 16)); /* the class list carries the UUID */
    /* The protocol list: L2CAP and then RFCOMM with the channel. The channel must
     * be the one the radio listens on: a phone that reads another one connects
     * nowhere and says "couldn't connect". */
    static const uint8_t want_proto[] = {0x19, 0x00, 0x03, 0x08, BT_SDP_AA_SERVER_CH};
    assert(has_bytes(rsp, rl, want_proto, sizeof want_proto));
    static const uint8_t want_l2cap[] = {0x19, 0x01, 0x00};
    assert(has_bytes(rsp, rl, want_l2cap, sizeof want_l2cap));

    /* 3. The iAP2 record must not be found: the head unit is an Android Auto
     *    accessory, and an iPhone that pairs with it must not find a CarPlay
     *    accessory on a channel where nothing answers. */
    n = build_search(req, IAP2_UUID, 0x0003);
    rl = bt_sdp_server_handle(req, n, rsp, sizeof rsp);
    assert(rl > 0);
    nh = handles_in(rsp, rl, handles, 8);
    found = 0;
    for (uint32_t i = 0; i < nh; i++)
        if (handles[i] == IAP2_HANDLE)
            found = 1;
    assert(!found);

    /* 4. A search for the Android Auto UUID must not return the iAP2 record: the
     *    phone would then connect to a service that speaks iAP2, not Android Auto. */
    n = build_search(req, AA_UUID, 0x0004);
    rl = bt_sdp_server_handle(req, n, rsp, sizeof rsp);
    nh = handles_in(rsp, rl, handles, 8);
    for (uint32_t i = 0; i < nh; i++)
        assert(handles[i] != IAP2_HANDLE);

    /* 5. The hands-free record: the phone pairs it, and the Android Auto app
     *    of the phone watches the state of the profile. The head unit is the
     *    hands-free side, so the class is the hands-free one with the generic
     *    audio one. */
    n = build_search_u16(req, 0x111eu, 0x0005);
    rl = bt_sdp_server_handle(req, n, rsp, sizeof rsp);
    assert(rl > 0);
    assert(rsp[0] == 0x03); /* SDP_SERVICE_SEARCH_RSP */
    nh = handles_in(rsp, rl, handles, 8);
    found = 0;
    for (uint32_t i = 0; i < nh; i++)
        if (handles[i] == HFP_HANDLE)
            found = 1;
    assert(found); /* the hands-free record must be in the answer */

    /* The generic audio class is in the same record. */
    n = build_search_u16(req, 0x1203u, 0x0006);
    rl = bt_sdp_server_handle(req, n, rsp, sizeof rsp);
    nh = handles_in(rsp, rl, handles, 8);
    found = 0;
    for (uint32_t i = 0; i < nh; i++)
        if (handles[i] == HFP_HANDLE)
            found = 1;
    assert(found);

    /* 7. The requests the phone sent to the car that produced the log. Each one
     *    asks for every attribute of the records that carry a given UUID. The
     *    answer must carry the record, or the phone learns nothing about us.
     *
     *    06 00 00 00 0f 35 03 19 12 00 03 f0 35 05 0a 00 00 ff ff 00
     *      search for the device information record (0x1200), all attributes */
    {
        static const uint8_t inquiry[] = {
            0x06, 0x00, 0x00, 0x00, 0x0f, 0x35, 0x03, 0x19, 0x12, 0x00,
            0x03, 0xf0, 0x35, 0x05, 0x0a, 0x00, 0x00, 0xff, 0xff, 0x00,
        };
        rl = bt_sdp_server_handle(inquiry, sizeof inquiry, rsp, sizeof rsp);
        assert(rl > 0);
        assert(rsp[0] == 0x07); /* SDP_SERVICE_SEARCH_ATTR_RSP */
        /* the device information record must be in the answer */
        assert(has_bytes(rsp, rl, (const uint8_t[]){0x19, 0x12, 0x00}, 3));
        assert(has_bytes(rsp, rl, (const uint8_t[]){0x19, 0x10, 0x02}, 3));
    }

    /*    the same inquiry for L2CAP (0x0100): every record with a protocol
     *    descriptor list matches, so the Android Auto record comes with it */
    {
        static const uint8_t inquiry[] = {
            0x06, 0x00, 0x00, 0x00, 0x0f, 0x35, 0x03, 0x19, 0x01, 0x00,
            0x03, 0xf0, 0x35, 0x05, 0x0a, 0x00, 0x00, 0xff, 0xff, 0x00,
        };
        rl = bt_sdp_server_handle(inquiry, sizeof inquiry, rsp, sizeof rsp);
        assert(rl > 0);
        assert(rsp[0] == 0x07);
        /* the Android Auto record: its class list carries the 128 bit UUID */
        assert(has_bytes(rsp, rl, AA_UUID, 16));
        /* and the hands-free record comes along */
        assert(has_bytes(rsp, rl, (const uint8_t[]){0x19, 0x11, 0x1e}, 3));
    }

    /*    and the one for the phone book profile (0x112e): nothing here has it,
     *    so the answer is an empty list, but it must still be a valid answer */
    {
        static const uint8_t inquiry[] = {
            0x06, 0x00, 0x00, 0x00, 0x0f, 0x35, 0x03, 0x19, 0x11, 0x2e,
            0x03, 0xf0, 0x35, 0x05, 0x0a, 0x00, 0x00, 0xff, 0xff, 0x00,
        };
        rl = bt_sdp_server_handle(inquiry, sizeof inquiry, rsp, sizeof rsp);
        assert(rl > 0);
        assert(rsp[0] == 0x07);
        assert(!has_bytes(rsp, rl, AA_UUID, 16));
    }

    /* 8. The answer the phone gets for the inquiry must be one it can parse:
     *    the attribute lists are a sequence, and every attribute of a record
     *    is an id followed by its value. */
    {
        static const uint8_t inquiry[] = {
            0x06, 0x00, 0x00, 0x00, 0x0f, 0x35, 0x03, 0x19, 0x01, 0x00,
            0x03, 0xf0, 0x35, 0x05, 0x0a, 0x00, 0x00, 0xff, 0xff, 0x00,
        };
        rl = bt_sdp_server_handle(inquiry, sizeof inquiry, rsp, sizeof rsp);
        assert(rl > 0);
        /* the byte count of the attribute lists comes before them */
        uint16_t lists = (uint16_t)((rsp[5] << 8) | rsp[6]);
        assert(lists > 0);
        assert(7u + lists + 1u <= rl);
        /* the lists are a sequence */
        assert((rsp[7] >> 3) == 6);
        /* and the last byte is the continuation state */
        assert(rsp[rl - 1] == 0);
    }

    /* 9. The answer must give the phone the class of the record in the form it
     *    reads it: the first UUID of the class list, 128 bits, in the order of
     *    the canonical string. This is what the phone turns into the UUID it
     *    knows the head unit by. */
    {
        static const uint8_t inquiry[] = {
            0x06, 0x00, 0x00, 0x00, 0x0f, 0x35, 0x03, 0x19, 0x01, 0x00,
            0x03, 0xf0, 0x35, 0x05, 0x0a, 0x00, 0x00, 0xff, 0xff, 0x00,
        };
        rl = bt_sdp_server_handle(inquiry, sizeof inquiry, rsp, sizeof rsp);
        assert(rl > 0);
        uint16_t lists = (uint16_t)((rsp[5] << 8) | rsp[6]);
        assert(lists > 0);
        int records = count_records(rsp + 7, lists);
        assert(records >= 2);
        int seen_aa = 0;
        for (int i = 0; i < records; i++) {
            const uint8_t *uuid = NULL;
            size_t uuid_len = 0;
            assert(class_uuid_of_record(rsp + 7, lists, i, &uuid, &uuid_len));
            if (uuid_len == 16 && !memcmp(uuid, AA_UUID, 16)) {
                seen_aa = 1;
                /* and the class list of that record holds the 128 bit UUID and
                 *    nothing else: the phone's stack compares the UUIDs of a
                 *    record by their length, and a 16 bit one beside it makes
                 *    it lose the record */
                assert(class_uuids_of_record(rsp + 7, lists, i) == 1);
            }
        }
        /* one of the records is the Android Auto one, and the phone finds it
         *    by the 128 bit UUID of its class list */
        assert(seen_aa);
    }

    /* 10. A 32 bit UUID is the base one with the value in the first bytes. The
     *     phone may search with one, and the tail of the base UUID must be
     *     there for the comparison to hold. A search for the RFCOMM UUID
     *     (0x0003) must find the Android Auto record, whose protocol list
     *     names RFCOMM. */
    {
        static const uint8_t inquiry[] = {
            0x06, 0x00, 0x00, 0x00, 0x11, 0x35, 0x05, 0x1a, 0x00, 0x00, 0x00,
            0x03, 0x03, 0xf0, 0x35, 0x05, 0x0a, 0x00, 0x00, 0xff, 0xff, 0x00,
        };
        rl = bt_sdp_server_handle(inquiry, sizeof inquiry, rsp, sizeof rsp);
        assert(rl > 0);
        assert(rsp[0] == 0x07);
        /* the Android Auto record carries RFCOMM in its protocol list */
        assert(has_bytes(rsp, rl, AA_UUID, 16));
    }

    /* 11. A UUID of a length the phone's stack does not accept (here 8 bytes)
     *     is not a UUID. The phone's stack refuses such a request, and ours
     *     must refuse it too: an empty answer would tell the phone that there
     *     is no such service. */
    {
        static const uint8_t inquiry[] = {
            0x06, 0x00, 0x00, 0x00, 0x13, 0x35, 0x09, 0x1b, 0x00, 0x00, 0x00,
            0x03, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
            0x03, 0xf0, 0x35, 0x05, 0x0a, 0x00, 0x00, 0xff, 0xff, 0x00,
        };
        rl = bt_sdp_server_handle(inquiry, sizeof inquiry, rsp, sizeof rsp);
        assert(rl > 0);
        assert(rsp[0] == 0x01); /* SDP_ERROR_RSP */
        assert(((rsp[5] << 8) | rsp[6]) == 0x0003); /* invalid syntax */
    }

    printf("bt_sdp: android auto record found, class and channel correct\n");
    return 0;
}
"""


def main():
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        (td / "main.c").write_text(code, encoding="utf-8")
        exe = td / "t"
        r = subprocess.run(
            ["gcc", "-std=gnu99", "-Wall", "-Wextra", "-g", "-O1",
             "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
             "-fno-sanitize-recover=all",
             "-o", str(exe), str(td / "main.c"),
             str(src / "bt" / "bt_sdp.c"), "-I", str(src / "bt")],
            capture_output=True, text=True)
        if r.returncode:
            print(r.stderr)
            return 1
        r = subprocess.run([str(exe)], capture_output=True, text=True,
                           env={"ASAN_OPTIONS": "detect_leaks=1", "PATH": "/usr/bin:/bin"})
        sys_out = r.stdout + r.stderr
        print(sys_out.strip())
        return r.returncode


if __name__ == "__main__":
    raise SystemExit(main())

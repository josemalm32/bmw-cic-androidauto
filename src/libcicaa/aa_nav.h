/* Android Auto Navigation Status (ENUM). The phone sends maneuver, side, street
 * and distance only after this service is announced and InstrumentClusterStart
 * is sent. This file logs those events. It does not write MOST, and it does not
 * draw the F01 HUD or cluster: HUD_Terminal payloads stay unconfirmed until a
 * native F01 guidance capture. Channel 8 is unused by input/sensor/video/audio/mic. */
#ifndef AA_NAV_H
#define AA_NAV_H

enum { CH_NAV = 8 };
enum { NAV_START = 0x8001, NAV_STOP = 0x8002, NAV_STATUS = 0x8003,
       NAV_TURN = 0x8004, NAV_DIST = 0x8005, NAV_STATE = 0x8006, NAV_POS = 0x8007 };

static struct {
    int status, event, side, turn_number, turn_angle;
    int dist_m, time_s, dist_e3, dist_unit;
    int have_status, have_turn, have_dist, hud_noted;
    char road[96];
} g_nav;

static void nav_reset(void)
{
    memset(&g_nav, 0, sizeof g_nav);
    g_nav.status = -1;
}

/* Protobuf varint. Lengths and unsigned fields use the low 32 bits.
 * Signed int32 values may arrive as a 10-byte sign-extended varint; the low
 * 32 bits are the value. unsigned long is 32-bit on the CIC. */
static int nav_var(const unsigned char *b, size_t n, size_t *o, unsigned long *v)
{
    unsigned i, shift = 0;
    unsigned long x = 0;
    for (i = 0; i < 10; ++i) {
        unsigned c;
        if (*o >= n) return -1;
        c = b[(*o)++];
        if (shift < 32) x |= (unsigned long)(c & 0x7f) << shift;
        shift += 7;
        if (!(c & 0x80)) { *v = x; return 0; }
    }
    return -1;
}

static int nav_skip(const unsigned char *b, size_t n, size_t *o, unsigned wire)
{
    unsigned long x;
    if (wire == 0) return nav_var(b, n, o, &x);
    if (wire == 1) { if (n - *o < 8) return -1; *o += 8; return 0; }
    if (wire == 5) { if (n - *o < 4) return -1; *o += 4; return 0; }
    if (wire == 2) {
        if (nav_var(b, n, o, &x) || x > n - *o) return -1;
        *o += (size_t)x;
        return 0;
    }
    return -1;
}

static void nav_copy_road(const unsigned char *s, size_t n)
{
    size_t i, w = 0;
    for (i = 0; i < n && w + 1 < sizeof g_nav.road; ++i) {
        unsigned char c = s[i];
        g_nav.road[w++] = (c >= 32 && c < 127) ? (char)c : '?';
    }
    g_nav.road[w] = 0;
}

static const char *nav_status_name(int s)
{
    switch (s) {
    case 0: return "UNAVAILABLE";
    case 1: return "ACTIVE";
    case 2: return "INACTIVE";
    case 3: return "REROUTING";
    default: return "?";
    }
}

static void nav_log_state(aa_t *a, const char *why)
{
    a->lg("AA nav %s status=%d(%s) event=%d side=%d turn=%d angle=%d dist_m=%d time_s=%d dist_e3=%d unit=%d road=%s",
          why, g_nav.status, nav_status_name(g_nav.status), g_nav.event, g_nav.side,
          g_nav.turn_number, g_nav.turn_angle, g_nav.dist_m, g_nav.time_s,
          g_nav.dist_e3, g_nav.dist_unit, g_nav.road[0] ? g_nav.road : "-");
    if (!g_nav.hud_noted) {
        g_nav.hud_noted = 1;
        a->lg("HUD guidance deferred: native F01 HUD_Terminal capture required before any MOST write");
    }
}

static void nav_discovery(pb_t *sd)
{
    pb_t ch, nav;
    memset(&ch, 0, sizeof ch);
    memset(&nav, 0, sizeof nav);
    pb_u(&nav, 1, 750);          /* minimum_interval_ms, inside 500-1000 */
    pb_u(&nav, 2, 2);            /* InstrumentClusterType ENUM */
    pb_u(&ch, 1, CH_NAV);
    pb_msg(&ch, 8, &nav);        /* Service.navigation_status_service */
    pb_msg(sd, 1, &ch);
}

static void nav_opened(aa_t *a)
{
    nav_reset();
    if (send_msg(a, CH_NAV, 0, NAV_START, 0, 0))
        a->lg("AA nav InstrumentClusterStart send failed");
    else
        a->lg("AA nav InstrumentClusterStart 0x8001; HUD MOST write deferred until native capture");
}

static int nav_parse_status(const unsigned char *b, size_t n)
{
    size_t o = 0;
    int seen = 0;
    while (o < n) {
        unsigned long key, val;
        if (nav_var(b, n, &o, &key) || !(key >> 3)) return -1;
        if ((key & 7) == 0) {
            if (nav_var(b, n, &o, &val)) return -1;
            if ((key >> 3) == 1) { g_nav.status = (int)val; g_nav.have_status = 1; seen = 1; }
        } else if (nav_skip(b, n, &o, (unsigned)(key & 7))) return -1;
    }
    return seen ? 0 : -1;
}

static int nav_parse_turn(const unsigned char *b, size_t n)
{
    size_t o = 0;
    g_nav.event = 0;
    g_nav.side = 0;
    g_nav.turn_number = 0;
    g_nav.turn_angle = 0;
    g_nav.road[0] = 0;
    while (o < n) {
        unsigned long key, val;
        if (nav_var(b, n, &o, &key) || !(key >> 3)) return -1;
        if ((key & 7) == 0) {
            if (nav_var(b, n, &o, &val)) return -1;
            if ((key >> 3) == 2) g_nav.side = (int)val;
            else if ((key >> 3) == 3) g_nav.event = (int)val;
            else if ((key >> 3) == 5) g_nav.turn_number = (int)val;
            else if ((key >> 3) == 6) g_nav.turn_angle = (int)(val & 0xffffffffUL);
        } else if ((key & 7) == 2) {
            if (nav_var(b, n, &o, &val) || val > n - o) return -1;
            if ((key >> 3) == 1) nav_copy_road(b + o, (size_t)val);
            o += (size_t)val;   /* field 4 image is skipped */
        } else if (nav_skip(b, n, &o, (unsigned)(key & 7))) return -1;
    }
    g_nav.have_turn = 1;
    return 0;
}

static int nav_parse_dist(const unsigned char *b, size_t n)
{
    size_t o = 0;
    int seen = 0;
    while (o < n) {
        unsigned long key, val;
        if (nav_var(b, n, &o, &key) || !(key >> 3)) return -1;
        if ((key & 7) == 0) {
            if (nav_var(b, n, &o, &val)) return -1;
            if ((key >> 3) == 1) { g_nav.dist_m = (int)(val & 0xffffffffUL); seen = 1; }
            else if ((key >> 3) == 2) g_nav.time_s = (int)(val & 0xffffffffUL);
            else if ((key >> 3) == 3) g_nav.dist_e3 = (int)(val & 0xffffffffUL);
            else if ((key >> 3) == 4) g_nav.dist_unit = (int)val;
        } else if (nav_skip(b, n, &o, (unsigned)(key & 7))) return -1;
    }
    if (!seen) return -1;
    g_nav.have_dist = 1;
    return 0;
}

static int nav_dispatch(aa_t *a, int id, const unsigned char *b, size_t n)
{
    if (id == NAV_STATUS) {
        if (nav_parse_status(b, n)) { a->lg("AA nav status 0x8003 unparsed len=%u", (unsigned)n); return 0; }
        nav_log_state(a, "status");
        return 0;
    }
    if (id == NAV_TURN) {
        if (nav_parse_turn(b, n)) { a->lg("AA nav turn 0x8004 unparsed len=%u", (unsigned)n); return 0; }
        nav_log_state(a, "turn");
        return 0;
    }
    if (id == NAV_DIST) {
        if (nav_parse_dist(b, n)) { a->lg("AA nav distance 0x8005 unparsed len=%u", (unsigned)n); return 0; }
        nav_log_state(a, "distance");
        return 0;
    }
    if (id == NAV_STOP) { a->lg("AA nav stop 0x8002"); return 0; }
    a->lg("AA nav unhandled msg=0x%04x len=%u (HUD path not written)", id, (unsigned)n);
    return 0;
}

#endif

/* hud_send.h - Android Auto guidance -> BMW CIC factory HUD (HUD_Terminal, FBlock 0x82).
 * Pure C++ (no HmiMain calls here), host-testable via tools/test_hud_nav.py.
 *
 * Protocol summary (FBlock 0x82, OpType 6, big-endian, 12-byte MTP gateway header subtype 1):
 *   0x204 SetVisibility(area, 0|1)
 *   0x20E SwitchVisibility(old_area, new_area)
 *   0x210 TextareaSetText(area, 0x00, UTF-16BE chars..., 0x0000)
 *   0x21B FillColor(area, colour=2)
 *   0x21D ImageAddPolygon(area, item_id u16, style=3, n_pts u8, n*(x u16, y u16))
 *   0x220 ImageRemoveAllItems(area)
 *
 * Credits:
 *   - HUD_Terminal FktIDs & RE: upstream research/hud-nav-guidance,
 *     seriyodessit/bmw-cic-androidauto (Issue #168, PolyForm Noncommercial 1.0.0).
 *   - Protocol documentation: Pedro98XX/bmw-cic-hud-carplay (docs/PROTOCOL.md),
 *     m-zeb (bmw-cic-mmi PR 36), JayJay3071/nbt-android-auto.
 *     Only protocol descriptions used; no GPL code copied. */
#ifndef AAP_HUD_SEND_H
#define AAP_HUD_SEND_H

/* ---- HmiMain build profile for HUD_Terminal + RG_GuidanceActive ---- */
struct HudFp { unsigned long at; unsigned len, fnv; };
enum {
    HF_TERM, HF_MAKE, HF_CREATE, HF_ADD16, HF_ADD8, HF_SEND, HF_MSG_END,
    HF_INCOMING, HF_NAV, HF_GATE, HF_CH_OPEN, HF_CH_WRITE,
    HF_UNKNOWN, HF_SINK, HF_VALID, HF_N
};

struct HudAreas { unsigned char frame, road, dist, a, b; };
struct HudBox { unsigned char cx, cy, half; };

struct HudProfile {
    const char* name;
    HudFp fp[HF_N];
    unsigned long vt_term, slot_unknown, slot_gate, vt_selection, vt_rg, ret_unknown;
    unsigned px_sink, px_device, px_block, px_state, px_state_ready;
    unsigned px_selection, rg_guidance_off, hb_channel;
    /* ABI flags: 0947B uses create(&out), send frees msg, reply msg in r8, wait_ack=1.
     * CIC_L6_1107 (e.g. F30 1123S) uses stack msg[40] + make(msg, -1) + create(fn, msg, 6)
     * + send(fn, msg) + msg_end(msg), reply msg in r11, default areas {1,2,3,5,6} (area 4 is
     * L6 Unit), default box {63,16,16}, and wait_ack=0 (gateway routes subtype 1 replies to nav). */
    int create_allocs, add_minmax, send_frees, msg_in_r11, wait_ack;
    HudAreas def_ar;
    HudBox def_box;
};

static unsigned hud_fnv(const unsigned char* p, unsigned n)
{
    unsigned h = 2166136261u;
    for (unsigned i = 0; i < n; ++i) h = (h ^ p[i]) * 16777619u;
    return h;
}

/* Verified HmiMain profiles:
 *  - B1107-501-1123S (F30 CIC_L6_1107 Build 46): verified from F30 HmiMain ELF dump.
 *  - B1003-500-0947B (E61 CIC 4.6.11 Build 51): proven on-car in Issue #168. */
static const HudProfile kHudProfiles[] = {
    {
        "B1107-501-1123S",
        {
            {0x08ce7ce4UL, 0x3a,  0xf3ddadc0u}, /* CPxyHUD_Terminal* getInstance(inst) */
            {0x08d1fcccUL, 0x2a,  0x8bc69e75u}, /* CSvcMessage::CSvcMessage(msg, -1) */
            {0x08d1b770UL, 0xc4,  0xa35e3a25u}, /* CSvcFunctionProxy::address(fn, msg, op) */
            {0x08d1f378UL, 0x60,  0xcd368bcfu}, /* CSvcMessage::add16(msg, v, min, max) */
            {0x08d1f228UL, 0x60,  0x7ea45abbu}, /* CSvcMessage::add8(msg, v, min, max) */
            {0x08d1b858UL, 0xa8,  0x9744cbd9u}, /* CSvcFunctionProxy::sendMsg(fn, msg) */
            {0x0820cc80UL, 0x14,  0xed2848d2u}, /* CSvcMessage::~CSvcMessage(msg) */
            {0x08d17194UL, 0xec,  0x6c86bac1u}, /* CSvcBase reply dispatch (msg in r11) */
            {0x08c11640UL, 0x3a,  0xc10c1b1eu}, /* CPxyNavigation* getInstance(inst) */
            {0x08d094d0UL, 0x390, 0x0f4f81eeu}, /* CSvcPlatformHB::sendMessageToPlatform */
            {0x08d08428UL, 0x50,  0x3938da44u}, /* CSvcMTPChannel::isOpen(ch) */
            {0x08d08484UL, 0x90,  0x0e9fcb70u}, /* CSvcMTPChannel::write(ch, data, len) */
            {0x08d0dd28UL, 0x80,  0xe910acf4u}, /* CPxyHUD_Terminal vtable slot 9 */
            {0x08d172b0UL, 0x50,  0x3fb97936u}, /* CSvcBase sink dispatch */
            {0x08d1b26cUL, 0x10,  0xecff3ccbu}, /* CSvcFunctionProxy::isValid */
        },
        0x09228854UL, 0x09228878UL, 0x0922a71cUL, 0x092287f8UL, 0x0921a094UL, 0x08d171d0UL,
        52u, 56u, 58u, 88u, 2u,
        0x6c8u, 0x14c0u, 0x910u,
        0, 1, 0, 1, 0,
        {1, 2, 3, 5, 6},
        {63, 16, 16}
    },
    {
        "B1003-500-0947B",
        {
            {0x08a473f0UL, 0x3a,  0xf3ddadc0u}, /* CPxyHUD_Terminal* getInstance(inst) */
            {0x08a71770UL, 0x2a,  0x8bc69e75u}, /* message ctor */
            {0x08a6d494UL, 0x128, 0xe5b9368bu}, /* create(fn, Msg** out, u8 op) */
            {0x08a70e70UL, 0x74,  0x4a2e34fdu}, /* add16(msg, v, min, max) */
            {0x08a70d10UL, 0x74,  0x74ad2b60u}, /* add8(msg, v, min, max) */
            {0x08a6d5bcUL, 0xe0,  0x3d4b013fu}, /* send(fn, msg) (frees msg) */
            {0x08299764UL, 0x14,  0x0532397bu}, /* message dtor */
            {0x08a69230UL, 0xcc,  0xf7c0cbeau}, /* reply dispatch (msg in r8) */
            {0x0898a85cUL, 0x3a,  0xc10c1b1eu}, /* CPxyNavigation* getInstance(inst) */
            {0x08a5bd4cUL, 0x3ac, 0x9202ccb9u}, /* CSvcPlatformHB::sendMessageToPlatform */
            {0x08a5aa60UL, 0x52,  0xd9eec5fau}, /* channel isOpen */
            {0x08a5aabcUL, 0x90,  0x0e9fcb70u}, /* channel write */
            {0x08a603ccUL, 0x8c,  0xaa2557bau}, /* CPxyHUD_Terminal vtable slot 11 */
            {0x08a692fcUL, 0x50,  0x3fb97936u}, /* CSvcBase sink dispatch */
            {0x08a6cf90UL, 0x10,  0xecff3ccbu}, /* property valid? */
        },
        0x08d3a194UL, 0x08d3a1b8UL, 0x08d3b994UL, 0x08d3a138UL, 0x08d2d5fcUL, 0x08a6928cUL,
        52u, 56u, 58u, 88u, 1u,
        0x6c0u, 0x14b8u, 0xa8cu,
        1, 1, 1, 0, 1,
        {1, 2, 3, 4, 5},
        {63, 63, 31}
    }
};
enum { HUD_PROFILE_COUNT = (int)(sizeof(kHudProfiles) / sizeof(kHudProfiles[0])) };

/* ---- hud.txt mode parser (shared semantics with aa_hud.h) ---- */
enum { HM_OFF = 0, HM_TEST_LOOK, HM_TEST_SEND, HM_ON_SEND, HM_ON_SEND_BG };

static int hud_str_has(const char* s, const char* needle)
{
    for (; *s; ++s) {
        const char* a = s;
        const char* b = needle;
        while (*b && *a == *b) { ++a; ++b; }
        if (!*b) return 1;
    }
    return 0;
}

static int hud_parse_mode(const char* b)
{
    if (!b) return HM_OFF;
    while (*b == ' ' || *b == '\t' || *b == '\r' || *b == '\n') ++b;
    if (b[0] == 't' && b[1] == 'e' && b[2] == 's' && b[3] == 't') {
        if (hud_str_has(b, " send")) return HM_TEST_SEND;
        if (hud_str_has(b, " look")) return HM_TEST_LOOK;
        return HM_OFF;
    }
    if (b[0] == 'o' && b[1] == 'n' &&
        (b[2] == 0 || b[2] == ' ' || b[2] == '\t' || b[2] == '\r' || b[2] == '\n')) {
        if (!hud_str_has(b, " send")) return HM_OFF;
        if (hud_str_has(b, " bg") || hud_str_has(b, "fg=any")) return HM_ON_SEND_BG;
        return HM_ON_SEND;
    }
    return HM_OFF;
}

/* ---- HUD_Terminal areas & command queue ---- */
/* Optional "areas=F,R,D,A,B" override in hud.txt; returns 1 if overridden, 0 if default. */
static int hud_parse_areas(const char* b, HudAreas* ar, const HudAreas* def = 0)
{
    if (def) *ar = *def;
    else { ar->frame = 1; ar->road = 2; ar->dist = 3; ar->a = 4; ar->b = 5; }
    if (!b) return 0;
    const char* p = 0;
    for (const char* s = b; *s; ++s) {
        if (s[0] == 'a' && s[1] == 'r' && s[2] == 'e' && s[3] == 'a' && s[4] == 's' && s[5] == '=') {
            p = s + 6;
            break;
        }
    }
    if (!p) return 0;
    unsigned v[5] = {0, 0, 0, 0, 0};
    for (int i = 0; i < 5; ++i) {
        if (*p < '0' || *p > '9') return 0;
        unsigned x = 0;
        while (*p >= '0' && *p <= '9') { x = x * 10 + (unsigned)(*p++ - '0'); if (x > 255) return 0; }
        v[i] = x;
        if (i < 4) { if (*p != ',') return 0; ++p; }
    }
    ar->frame = (unsigned char)v[0]; ar->road = (unsigned char)v[1];
    ar->dist = (unsigned char)v[2]; ar->a = (unsigned char)v[3]; ar->b = (unsigned char)v[4];
    return 1;
}

/* Optional "box=CX,CY,R" override in hud.txt; returns 1 if overridden, 0 if default. */
static int hud_parse_box(const char* b, HudBox* bx, const HudBox* def = 0)
{
    if (def) *bx = *def;
    else { bx->cx = 63; bx->cy = 63; bx->half = 31; }
    if (!b) return 0;
    const char* p = 0;
    for (const char* s = b; *s; ++s) {
        if (s[0] == 'b' && s[1] == 'o' && s[2] == 'x' && s[3] == '=') {
            p = s + 4;
            break;
        }
    }
    if (!p) return 0;
    unsigned v[3] = {0, 0, 0};
    for (int i = 0; i < 3; ++i) {
        if (*p < '0' || *p > '9') return 0;
        unsigned x = 0;
        while (*p >= '0' && *p <= '9') { x = x * 10 + (unsigned)(*p++ - '0'); if (x > 255) return 0; }
        v[i] = x;
        if (i < 2) { if (*p != ',') return 0; ++p; }
    }
    if (v[2] < 8 || v[2] > 120) return 0;
    bx->cx = (unsigned char)v[0]; bx->cy = (unsigned char)v[1]; bx->half = (unsigned char)v[2];
    return 1;
}

enum { HUD_DATA_MAX = 40, HUD_HEAD = 12, HUD_QMAX = 40 };
struct HudCmd { unsigned short fkt; unsigned char len, d[HUD_DATA_MAX]; };
struct HudQ {
    int n, at, bad, ack, one, one_n;
    HudCmd c[HUD_QMAX];
};

static HudCmd* hq_new(HudQ* q, unsigned fkt, unsigned area)
{
    static HudCmd sink;
    HudCmd* c = &sink;
    if (q->n < HUD_QMAX) c = &q->c[q->n++];
    else q->bad = 1;
    c->fkt = (unsigned short)fkt;
    c->len = 2;
    c->d[0] = 0;
    c->d[1] = (unsigned char)area;
    return c;
}

static void hq_8(HudQ* q, HudCmd* c, int v)
{
    if (c->len < HUD_DATA_MAX) c->d[c->len++] = (unsigned char)(v & 255);
    else q->bad = 1;
}

static void hq_16(HudQ* q, HudCmd* c, int v)
{
    hq_8(q, c, (v >> 8) & 255);
    hq_8(q, c, v & 255);
}

static void hq_show(HudQ* q, unsigned area, int on)
{
    hq_8(q, hq_new(q, 0x204, area), on ? 1 : 0);
}

static void hq_empty(HudQ* q, unsigned area)
{
    hq_new(q, 0x220, area);
}

static void hq_text(HudQ* q, unsigned area, const char* s)
{
    HudCmd* c = hq_new(q, 0x210, area);
    hq_8(q, c, 0);
    while (*s) hq_16(q, c, (unsigned char)*s++);
    hq_16(q, c, 0);
}

/* Filter used by the gateway wrapper: only our 6 HUD_Terminal drawing FktIDs (OpType 6). */
static int hud_ours(unsigned block, unsigned fkt, unsigned op)
{
    return block == 0x82 && op == 6 &&
           (fkt == 0x204 || fkt == 0x20e || fkt == 0x210 ||
            fkt == 0x21b || fkt == 0x21d || fkt == 0x220);
}

/* 12-byte MTP gateway header with subtype 1 (prevents CicHigh from rewriting area IDs). */
static unsigned hud_wire(unsigned char* o, unsigned device, unsigned inst,
                         unsigned fkt, const unsigned char* d, unsigned len)
{
    if (!d || len < 2 || len > HUD_DATA_MAX) return 0;
    unsigned all = HUD_HEAD + len;
    const unsigned h[HUD_HEAD] = {
        all >> 8, all, 2, 1,
        device >> 8, device, 0x82, inst,
        fkt >> 8, fkt, 6, 1
    };
    for (unsigned i = 0; i < HUD_HEAD; ++i) o[i] = (unsigned char)h[i];
    for (unsigned i = 0; i < len; ++i) o[HUD_HEAD + i] = d[i];
    return all;
}

/* ---- Convex polygon vector arrows on 126x126 HUD canvas (origin = 63,63, y down) ---- */
enum { HUD_MID = 63, HUD_HALF = 31 };
enum {
    HP_NONE = 0, HP_STRAIGHT, HP_SLIGHT, HP_TURN, HP_SHARP,
    HP_UTURN, HP_ROUND, HP_DEST, HP_START
};

struct HudFrame {
    int icon, left, exitno, angle;
    char dist[12], unit[4];
};

struct HudPen { HudQ* q; unsigned area; int item, mirror; HudBox box; };

static int hud_sin1024(int deg)
{
    static const short s[7] = {0, 265, 512, 724, 887, 989, 1024};
    deg = (deg % 360 + 360) % 360;
    int k = (deg % 180) / 15;
    int v = k <= 6 ? s[k] : s[12 - k];
    return deg < 180 ? v : -v;
}

static int hud_round1024(int v) { return (v + (v < 0 ? -512 : 512)) / 1024; }

static void pen_pt(HudQ* q, HudCmd* m, const HudBox* b, int x, int y)
{
    int sx = (x * (int)b->half + (x < 0 ? -(HUD_HALF / 2) : (HUD_HALF / 2))) / HUD_HALF;
    int sy = (y * (int)b->half + (y < 0 ? -(HUD_HALF / 2) : (HUD_HALF / 2))) / HUD_HALF;
    int ox = (int)b->cx + sx;
    int oy = (int)b->cy + sy;
    if (ox < 0) ox = 0;
    if (oy < 0) oy = 0;
    hq_16(q, m, ox);
    hq_16(q, m, oy);
}

/* Emit one convex polygon along heading deg (clockwise, 0 = up) from (x,y). */
static void pen_piece(HudPen* p, int x, int y, int deg, int from, int to, int w0, int w1)
{
    int s = hud_sin1024(deg), c = hud_sin1024(deg + 90), n = w1 ? 4 : 3;
    const int al[4] = {from, from, to, to}, sd[4] = {w0, -w0, -w1, w1};
    HudCmd* m = hq_new(p->q, 0x21d, p->area);
    hq_16(p->q, m, ++p->item);
    hq_8(p->q, m, 3);
    hq_8(p->q, m, n);
    for (int i = 0; i < n; ++i) {
        int px = x + hud_round1024(al[i] * s + sd[i] * c);
        int py = y + hud_round1024(sd[i] * s - al[i] * c);
        px = px < -HUD_HALF ? -HUD_HALF : px > HUD_HALF ? HUD_HALF : px;
        py = py < -HUD_HALF ? -HUD_HALF : py > HUD_HALF ? HUD_HALF : py;
        pen_pt(p->q, m, &p->box, p->mirror ? -px : px, py);
    }
}

static void pen_ring(HudPen* p, int x, int y, int in_r, int out_r)
{
    for (int a = 0; a < 360; a += 45) {
        const int r[4] = {in_r, out_r, out_r, in_r};
        const int d[4] = {a, a, a + 45, a + 45};
        HudCmd* m = hq_new(p->q, 0x21d, p->area);
        hq_16(p->q, m, ++p->item);
        hq_8(p->q, m, 3);
        hq_8(p->q, m, 4);
        for (int i = 0; i < 4; ++i) {
            int rx = x + hud_round1024(r[i] * hud_sin1024(d[i]));
            int ry = y - hud_round1024(r[i] * hud_sin1024(d[i] + 90));
            pen_pt(p->q, m, &p->box, rx, ry);
        }
    }
}

static void hud_picture(HudQ* q, unsigned area, const HudFrame* f, const HudBox* box)
{
    HudPen p;
    int deg;
    p.q = q; p.area = area; p.item = 0; p.mirror = f->left;
    if (box) p.box = *box;
    else { p.box.cx = HUD_MID; p.box.cy = HUD_MID; p.box.half = HUD_HALF; }
    switch (f->icon) {
    case HP_STRAIGHT:
        pen_piece(&p, 0, 31, 0, 0, 38, 5, 5);
        pen_piece(&p, 0, 31, 0, 36, 62, 15, 0);
        break;
    case HP_SLIGHT:
    case HP_TURN:
    case HP_SHARP: {
        int y = f->icon == HP_SHARP ? -12 : 4;
        int x = f->icon == HP_SLIGHT ? -6 : -10;
        deg = f->icon == HP_SLIGHT ? 45 : f->icon == HP_TURN ? 90 : 135;
        pen_piece(&p, x, 31, 0, 0, 31 - y, 5, 5);
        pen_piece(&p, x, y, deg, -5, 22, 5, 5);
        pen_piece(&p, x, y, deg, 20, 41, 14, 0);
        break;
    }
    case HP_UTURN:
        pen_piece(&p, -12, 31, 0, 0, 50, 5, 5);
        pen_piece(&p, -17, -19, 90, 0, 34, 5, 5);
        pen_piece(&p, 12, -19, 180, 0, 25, 5, 5);
        pen_piece(&p, 12, -19, 180, 23, 45, 14, 0);
        break;
    case HP_ROUND:
        pen_ring(&p, 0, 0, 8, 13);
        pen_piece(&p, 0, 31, 0, 0, 19, 4, 4);
        if (!f->angle) break;
        deg = (180 - f->angle + 720 + 7) / 15 * 15;
        pen_piece(&p, 0, 0, deg, 12, 20, 4, 4);
        pen_piece(&p, 0, 0, deg, 18, 31, 10, 0);
        break;
    case HP_DEST:
        pen_ring(&p, 0, 0, 20, 27);
        pen_piece(&p, 0, 0, 0, -9, 9, 9, 9);
        break;
    case HP_START:
        pen_piece(&p, 0, 0, 0, -9, 9, 9, 9);
        break;
    default:
        break;
    }
}

/* ---- Incremental display state -> command queue ---- */
/* At rest our arrow lives in area `a` and `b` is empty, so BMW guidance switching
 * `a` off and `b` on does not expose a stale arrow. */
struct HudState { int shown; HudFrame f; };

static void hud_draw(HudQ* q, unsigned area, const HudFrame* f, const HudBox* box)
{
    hq_empty(q, area);
    hq_8(q, hq_new(q, 0x21b, area), 2);
    hud_picture(q, area, f, box);
}

static void hud_switch(HudQ* q, unsigned from, unsigned to)
{
    hq_16(q, hq_new(q, 0x20e, from), (int)to);
}

static int hud_str_eq(const char* a, const char* b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

/* Queue the commands to transition from `s` to `f` (f == 0 clears everything). */
static void hud_update(HudQ* q, HudState* s, const HudAreas* ar, const HudFrame* f, const HudBox* box = 0)
{
    int first = !s->shown;
    int pic = first || !f || f->icon != s->f.icon || f->left != s->f.left || f->angle != s->f.angle;
    q->n = q->at = q->bad = q->ack = q->one_n = 0;
    if (!f) {
        if (first) return;
        hq_empty(q, ar->a);
        hq_empty(q, ar->b);
        hq_text(q, ar->dist, "");
        hq_text(q, ar->road, "");
        hq_show(q, ar->frame, 0);
        q->ack = q->n;
        s->shown = 0;
        return;
    }
    if (first) {
        hq_empty(q, ar->a);
        hq_empty(q, ar->b);
        hq_text(q, ar->dist, "");
        hq_text(q, ar->road, "");
        hq_show(q, ar->a, 0);
        hq_show(q, ar->b, 0);
        hq_show(q, ar->dist, 1);
        hq_show(q, ar->road, 1);
        hud_draw(q, ar->a, f, box);
        hq_show(q, ar->a, 1);
        s->shown = 1;
    } else if (pic) {
        hud_draw(q, ar->b, f, box);
        hud_switch(q, ar->a, ar->b);
    }
    q->one = q->n - 1;
    if (first || !hud_str_eq(f->dist, s->f.dist) || !hud_str_eq(f->unit, s->f.unit)) {
        char t[17];
        int n = 0;
        for (const char* p = f->dist; *p && n < 11; ++p) t[n++] = *p;
        if (n && f->unit[0]) t[n++] = ' ';
        for (const char* p = f->unit; n && *p && n < 16; ++p) t[n++] = *p;
        t[n] = 0;
        hq_text(q, ar->dist, t);
    }
    if (first || f->exitno != s->f.exitno) {
        char t[3] = {0, 0, 0};
        int e = f->exitno;
        if (e > 0 && e < 100) {
            if (e > 9) { t[0] = (char)('0' + e / 10); t[1] = (char)('0' + e % 10); }
            else t[0] = (char)('0' + e);
        }
        hq_text(q, ar->road, t);
    }
    if (pic && !first) q->one_n = q->n - q->one;
    if (first) hq_show(q, ar->frame, 1);
    else if (pic) { hud_draw(q, ar->a, f, box); hud_switch(q, ar->b, ar->a); }
    if (pic) { hq_empty(q, ar->b); q->ack = 1; }
    s->f = *f;
}

#endif

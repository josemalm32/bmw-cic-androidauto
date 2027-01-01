/* aa_hud.h - Android Auto turn-by-turn maneuver state for factory HUD / KOMBI.
 * Included by aa_core.c after aa_nav.h.
 *
 * OPT-IN via /mnt/hbdebug/aap/hud.txt (read at every phone connection):
 *   absent / "off"  -> disabled (SD response and nav logging unchanged)
 *   "test [send]"   -> static test frame (straight arrow + "123 m")
 *   "on [send] [bg|fg=any] [gap=N]" -> maps AA channel 8 (0x8003/4/5) to HUD frames
 *     send    expose frame to AAPlugin via cicaa_hud()
 *     bg / fg=any  keep updating HUD even when AA is in the background
 *     gap=N   minimum ms between dry-run log lines (300..10000, default 1000)
 *
 * Based on seriyodessit/bmw-cic-androidauto (Issue #168, PolyForm Noncommercial 1.0.0). */
#ifndef AA_HUD_H
#define AA_HUD_H

enum { HUD_OFF = 0, HUD_TEST = 1, HUD_ON = 2 };
static int g_hud, g_hud_fgany, g_hud_gap = 1000, g_hud_navforced, g_hud_send;

enum {
    HI_NONE = 0, HI_STRAIGHT, HI_SLIGHT, HI_TURN, HI_SHARP,
    HI_UTURN, HI_ROUND, HI_DEST, HI_START, HI_N
};
static const char *const kHudIcon[HI_N] = {
    "none", "straight", "slight", "turn", "sharp",
    "uturn", "roundabout", "destination", "start"
};

typedef struct {
    int icon, left, exitno, angle;   /* left: 1 = mirror (left turn / clockwise roundabout) */
    char dist[12], unit[4];          /* e.g. "260" "m", "1.5" "km"; dist[0]==0 -> none */
} hud_frame_t;

static hud_frame_t g_hf, g_hf_turn, g_hf_shown;
static int g_hf_have, g_hf_visible, g_hud_navst = -1;
static unsigned long long g_hud_t0, g_hud_last;
static unsigned g_hud_frames, g_hud_supp, g_hud_clears;

/* Shared with AAPlugin (HMI thread reads via cicaa_hud()). */
static pthread_mutex_t g_hudmu = PTHREAD_MUTEX_INITIALIZER;
static hud_frame_t g_hud_out;
static unsigned long long g_hud_out_t, g_hud_rx;
enum { HUD_STALE_US = 10000000 }; /* 10 s: Google sends every ~1 s, Waze every 1..5 s */

static void hud_give(const hud_frame_t *f, unsigned long long t)
{
    if (!g_hud_send) return;
    pthread_mutex_lock(&g_hudmu);
    if (f) g_hud_out = *f;
    g_hud_out_t = f ? t : 0;
    pthread_mutex_unlock(&g_hudmu);
}

/* Plugin poll: v = {icon (HI_*), left, roundabout exit, angle}; dist[12], unit[4].
 * Returns 1 when a fresh frame is available, 0 when HUD should be cleared/idle. */
int cicaa_hud(int *v, char *dist, char *unit)
{
    int ok;
    pthread_mutex_lock(&g_hudmu);
    ok = g_hud_out_t && mono_us() - g_hud_out_t < HUD_STALE_US;
    if (ok) {
        v[0] = g_hud_out.icon; v[1] = g_hud_out.left;
        v[2] = g_hud_out.exitno; v[3] = g_hud_out.angle;
        memcpy(dist, g_hud_out.dist, sizeof g_hud_out.dist);
        memcpy(unit, g_hud_out.unit, sizeof g_hud_out.unit);
    }
    pthread_mutex_unlock(&g_hudmu);
    return ok;
}

static void hud_cfg(aa_t *a)
{
    char b[96];
    const char *p = b;
    g_hud = 0; g_hud_navforced = 0; g_hf_have = 0; g_hf_visible = 0; g_hud_navst = -1;
    g_hud_frames = g_hud_supp = g_hud_clears = 0; g_hud_t0 = 0; g_hud_last = 0;
    memset(&g_hf, 0, sizeof g_hf);
    memset(&g_hf_turn, 0, sizeof g_hf_turn);
    memset(&g_hf_shown, 0, sizeof g_hf_shown);
    hud_give(0, 0); g_hud_send = 0; g_hud_rx = 0;
    if (!read_small(AAP_HUD_TXT, b, sizeof b)) return;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    if (p[0] == 't' && p[1] == 'e' && p[2] == 's' && p[3] == 't') g_hud = HUD_TEST;
    else if (p[0] == 'o' && p[1] == 'n' &&
             (p[2] == 0 || p[2] == ' ' || p[2] == '\t' || p[2] == '\r' || p[2] == '\n'))
        g_hud = HUD_ON;
    else return;
    g_hud_fgany = strstr(p, "fg=any") != 0 || strstr(p, " bg") != 0;
    g_hud_send = strstr(p, " send") != 0;
    g_hud_gap = nav_num(p, "gap=", 300, 10000, 1000);
    if (!g_nav_on) {
        g_nav_on = 1; g_nav_img = 0; g_nav_ms = 500; g_nav_w = 64; g_nav_h = 64; g_nav_type = -1;
        g_hud_navforced = 1;
    }
    a->lg("HUD cfg: %s fg=%s gap=%d ms, ch8 %s, %s",
          g_hud == HUD_TEST ? "test" : "on", g_hud_fgany ? "any" : "AA-only", g_hud_gap,
          g_hud_navforced ? "ENUM 500 ms" : "from nav.txt",
          g_hud_send ? "send" : "dry-run");
}

/* AA NavigationNextTurnEvent: side 1=LEFT, 2=RIGHT, 3=UNSPECIFIED.
 * Roundabouts report side = travel direction in the ring, angle = exit angle (deg). */
static void hud_map_turn(hud_frame_t *f, unsigned long side, unsigned long ev,
                         unsigned long exitno, unsigned long angle)
{
    int lr = side == 1 || side == 2;
    memset(f, 0, sizeof *f);
    switch (ev) {
    case 1: f->icon = HI_START; break;
    case 2: case 14: f->icon = HI_STRAIGHT; break;
    case 10: f->icon = lr ? HI_SLIGHT : side == 3 ? HI_STRAIGHT : HI_NONE; break;
    case 3: case 7: case 8: case 9: if (lr) f->icon = HI_SLIGHT; break;
    case 4: if (lr) f->icon = HI_TURN; break;
    case 5: if (lr) f->icon = HI_SHARP; break;
    case 6: if (lr) f->icon = HI_UTURN; break;
    case 11: case 12: case 13:
        f->icon = HI_ROUND;
        f->exitno = (int)(exitno < 100 ? exitno : 0);
        f->angle = (int)(lr && angle <= 360 ? angle : 0);
        break;
    case 19: f->icon = HI_DEST; break;
    default: break;
    }
    if (f->icon == HI_STRAIGHT && angle && angle != 180) f->icon = HI_NONE;
    if (f->icon != HI_NONE && f->icon != HI_STRAIGHT &&
        f->icon != HI_START && f->icon != HI_DEST)
        f->left = side == 1;
}

/* DISTANCE_EVENT: field 3 display_distance_e3, field 4 display_distance_unit
 * (1=METERS, 2=KM, 3=KM_P1, 4=MILES, 5=MILES_P1, 6=FEET, 7=YARDS). */
static void hud_map_dist(hud_frame_t *f, unsigned long e3, unsigned long unit)
{
    static const char *const ku[8] = {"", "m", "km", "km", "mi", "mi", "ft", "yd"};
    unsigned long whole = e3 / 1000, tenth = (e3 % 1000) / 100;
    if (unit < 1 || unit > 7 || whole > 99999) { f->dist[0] = 0; f->unit[0] = 0; return; }
    if (unit == 3 || unit == 5 || (tenth && (unit == 2 || unit == 4)))
        snprintf(f->dist, sizeof f->dist, "%lu.%lu", whole, tenth);
    else
        snprintf(f->dist, sizeof f->dist, "%lu", whole);
    snprintf(f->unit, sizeof f->unit, "%s", ku[unit]);
}

static void hud_fields(const unsigned char *b, size_t n, unsigned long *v, int *have)
{
    const unsigned char *p = b, *e = b + n;
    unsigned long key, x;
    while (p < e) {
        if (nav_var(&p, e, &key)) return;
        switch (key & 7) {
        case 0:
            if (nav_var(&p, e, &x)) return;
            if ((key >> 3) < 8) { v[key >> 3] = x; have[key >> 3] = 1; }
            break;
        case 2:
            if (nav_var(&p, e, &x) || x > (unsigned long)(e - p)) return;
            p += x;
            break;
        case 5: if (e - p < 4) return; p += 4; break;
        case 1: if (e - p < 8) return; p += 8; break;
        default: return;
        }
    }
}

static void hud_emit(aa_t *a, const hud_frame_t *f, const char *why)
{
    char o[256];
    int k;
    k = snprintf(o, sizeof o, "HUD #%u (%s): %s%s", ++g_hud_frames, why, kHudIcon[f->icon],
                 f->icon == HI_NONE || f->icon == HI_STRAIGHT || f->icon == HI_DEST ||
                 f->icon == HI_ROUND || f->icon == HI_START ? "" : f->left ? "-left" : "-right");
    if (f->icon == HI_ROUND)
        k += snprintf(o + k, sizeof o - k, " exit=%d angle=%d %s",
                      f->exitno, f->angle, f->left ? "cw" : "ccw");
    snprintf(o + k, sizeof o - k, " dist=\"%s\" unit=\"%s\" [%s]",
             f->dist, f->unit, g_hud_send ? "send" : "dry");
    a->lg("%s", o);
    g_hf_shown = *f; g_hf_visible = 1; g_hud_last = mono_us();
}

static void hud_clear(aa_t *a, const char *why)
{
    if (!g_hf_visible) return;
    g_hf_visible = 0; ++g_hud_clears;
    a->lg("HUD clear (%s) [%s]", why, g_hud_send ? "send" : "dry");
}

static int hud_same(const hud_frame_t *x, const hud_frame_t *y)
{
    return x->icon == y->icon && x->left == y->left && x->exitno == y->exitno &&
           x->angle == y->angle && !strcmp(x->dist, y->dist) && !strcmp(x->unit, y->unit);
}

static int hud_shown_now(void) { return g_proj || g_hud_fgany; }

static void hud_nav(aa_t *a, int id, const unsigned char *b, size_t n)
{
    unsigned long v[8];
    int have[8];
    if (g_hud != HUD_ON) return;
    memset(v, 0, sizeof v); memset(have, 0, sizeof have);
    hud_fields(b, n, v, have);
    if (id == 0x8003) {
        g_hud_navst = have[1] ? (int)v[1] : 0;
        if (g_hud_navst != 1) { g_hf_have = 0; hud_give(0, 0); hud_clear(a, "AA navigation stopped"); }
        return;
    }
    if (g_hud_navst != 1 && g_hud_navst != -1) return;
    /* Pair each turn with its own subsequent distance event (never show a new arrow with stale distance). */
    if (id == 0x8004) { hud_map_turn(&g_hf_turn, v[2], v[3], v[5], v[6]); g_hf_have |= 1; return; }
    if (id != 0x8005 || !(g_hf_have & 1)) return;
    g_hf = g_hf_turn;
    hud_map_dist(&g_hf, have[3] ? v[3] : (unsigned long)-1, v[4]);
    g_hf_have = 3;
    g_hud_rx = mono_us();
    if (!hud_shown_now()) return;
    hud_give(&g_hf, g_hud_rx);
    if (g_hf_visible && hud_same(&g_hf, &g_hf_shown)) return;
    if (g_hf_visible && mono_us() - g_hud_last < (unsigned long long)g_hud_gap * 1000ULL) {
        ++g_hud_supp;
        return;
    }
    hud_emit(a, &g_hf, g_hf_visible ? "update" : "show");
}

static void hud_tick(aa_t *a)
{
    unsigned long long now;
    if (!g_hud) return;
    now = mono_us();
    if (!g_hud_t0) g_hud_t0 = now;
    if (!hud_shown_now()) { hud_give(0, 0); hud_clear(a, "AA left foreground"); return; }
    if (g_hud == HUD_TEST) {
        hud_frame_t t;
        if (now - g_hud_t0 < 1000000ULL) return;
        memset(&t, 0, sizeof t); t.icon = HI_STRAIGHT; strcpy(t.dist, "123"); strcpy(t.unit, "m");
        if (g_hud_send) hud_give(&t, now);
        if (!g_hf_visible || now - g_hud_last >= 30000000ULL)
            hud_emit(a, &t, "test pattern");
        return;
    }
    if (g_hud_send) hud_give(g_hf_have == 3 ? &g_hf : 0, g_hud_rx);
    if (g_hf_have == 3 &&
        (!g_hf_visible || (!hud_same(&g_hf, &g_hf_shown) &&
                           now - g_hud_last >= (unsigned long long)g_hud_gap * 1000ULL)))
        hud_emit(a, &g_hf, g_hf_visible ? "update" : "show");
}

static void hud_end(aa_t *a)
{
    if (!g_hud) return;
    hud_give(0, 0);
    hud_clear(a, "AA disconnected");
    a->lg("HUD summary: %u frames, %u clears, %u rate-limited (%s)",
          g_hud_frames, g_hud_clears, g_hud_supp, g_hud_send ? "send" : "dry");
    g_hud = 0;
}

#endif

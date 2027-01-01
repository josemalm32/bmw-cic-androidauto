/* aa_nav.h - Android Auto NavigationStatus channel (channel 8).
 * Included by aa_core.c right before send_sd_response().
 *
 * OPT-IN: only active when nav.txt starts with "on" (or when hud.txt enables it).
 * When disabled, nothing is declared and the Service Discovery response is unchanged.
 *
 *   nav.txt: on [img] [ms=N] [w=N] [h=N] [type=N]
 *     on     declare channel 8 = NavigationStatusService (ChannelDescriptor field 8)
 *     img    instrument_cluster_type IMAGE (1); default is ENUM (2)
 *     ms=N   minimum_interval_ms (100..10000, default 500)
 *     w/h    image size for img (16..256, default 64x64), colour depth 16
 *     type=N raw enum override (0..15)
 *
 * Based on the protocol findings in docs/research/hud-nav-research.md and
 * seriyodessit/bmw-cic-androidauto (Issue #168, PolyForm Noncommercial 1.0.0). */
#ifndef AA_NAV_H
#define AA_NAV_H

enum { CH_NAV = 8 };
static int g_nav_on, g_nav_img, g_nav_ms = 500, g_nav_w = 64, g_nav_h = 64, g_nav_type = -1;
static unsigned g_nav_pngs, g_nav_msgs;

static int nav_num(const char *b, const char *key, int lo, int hi, int def)
{
    const char *p = strstr(b, key);
    int v = 0, any = 0;
    if (!p) return def;
    p += strlen(key);
    while (*p >= '0' && *p <= '9') {
        v = v * 10 + (*p++ - '0');
        any = 1;
        if (v > 100000) break;
    }
    return (any && v >= lo && v <= hi) ? v : def;
}

static void nav_cfg(aa_t *a)
{
    char b[96];
    const char *p = b;
    g_nav_on = 0; g_nav_pngs = 0; g_nav_msgs = 0;
    if (!read_small(AAP_NAV_TXT, b, sizeof b)) return;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    if (!(p[0] == 'o' && p[1] == 'n' &&
          (p[2] == 0 || p[2] == ' ' || p[2] == '\t' || p[2] == '\r' || p[2] == '\n')))
        return;
    g_nav_on = 1;
    g_nav_img = strstr(p, "img") != 0;
    g_nav_ms = nav_num(p, "ms=", 100, 10000, 500);
    g_nav_w = nav_num(p, "w=", 16, 256, 64);
    g_nav_h = nav_num(p, "h=", 16, 256, 64);
    g_nav_type = nav_num(p, "type=", 0, 15, -1);
    a->lg("NAV cfg: on %s ms=%d img %dx%d type=%d", g_nav_img ? "IMAGE" : "ENUM", g_nav_ms,
          g_nav_w, g_nav_h, g_nav_type);
}

/* ChannelDescriptor { 1 channel_id = 8, 8 navigation_channel { 1 minimum_interval_ms,
 *   2 type (IMAGE = 1, ENUM = 2), 3 image_options { 1 w, 2 h, 3 depth } } } */
static void nav_discovery(pb_t *sd)
{
    pb_t ch, sub, img;
    int type;
    if (!g_nav_on) return;
    type = g_nav_type >= 0 ? g_nav_type : g_nav_img ? 1 : 2;
    memset(&ch, 0, sizeof ch); memset(&sub, 0, sizeof sub); memset(&img, 0, sizeof img);
    pb_u(&sub, 1, (unsigned long)g_nav_ms);
    pb_u(&sub, 2, (unsigned long)type);
    pb_u(&img, 1, (unsigned long)g_nav_w);
    pb_u(&img, 2, (unsigned long)g_nav_h);
    pb_u(&img, 3, 16);
    pb_msg(&sub, 3, &img);
    pb_u(&ch, 1, CH_NAV);
    pb_msg(&ch, 8, &sub);
    pb_msg(sd, 1, &ch);
}

static void nav_save_png(aa_t *a, const unsigned char *p, size_t n)
{
    char path[160];
    int fd;
    if (g_nav_pngs >= 40 || access(AAP_LOGDIR, 0) != 0) return;
    snprintf(path, sizeof path, AAP_LOGDIR "/nav%03u.png", g_nav_pngs++);
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    if (write(fd, p, n) != (int)n) a->lg("NAV png write short");
    close(fd);
    a->lg("NAV image %u bytes -> %s", (unsigned)n, path);
}

/* Varint decoder: keeps low 32 bits safely on 32-bit SH4 (no shift >= 32 UB). */
static int nav_var(const unsigned char **pp, const unsigned char *e, unsigned long *v)
{
    const unsigned char *p = *pp;
    unsigned long r = 0;
    int s = 0;
    while (p < e && s < 70) {
        if (s < 32) r |= (unsigned long)(*p & 0x7f) << s;
        s += 7;
        if (!(*p++ & 0x80)) { *v = r; *pp = p; return 0; }
    }
    return -1;
}

static int nav_ok(const unsigned char *p, const unsigned char *e)
{
    unsigned long key, v;
    while (p < e) {
        if (nav_var(&p, e, &key) || (key >> 3) == 0) return 0;
        switch (key & 7) {
        case 0: if (nav_var(&p, e, &v)) return 0; break;
        case 2: if (nav_var(&p, e, &v) || v > (unsigned long)(e - p)) return 0; p += v; break;
        case 5: if (e - p < 4) return 0; p += 4; break;
        case 1: if (e - p < 8) return 0; p += 8; break;
        default: return 0;
        }
    }
    return 1;
}

/* Privacy-safe generic protobuf dump (street names/strings logged as str[N]). */
static void nav_dump(aa_t *a, const unsigned char *b, size_t n, char *o, size_t on, int depth)
{
    const unsigned char *p = b, *e = b + n;
    size_t k = strlen(o);
    while (p < e && k + 40 < on) {
        unsigned long key, v, i;
        int f, wt, txt;
        if (nav_var(&p, e, &key)) break;
        f = (int)(key >> 3); wt = (int)(key & 7);
        if (wt == 0) {
            if (nav_var(&p, e, &v)) break;
            k += (size_t)snprintf(o + k, on - k, " %d=%lu", f, v);
        } else if (wt == 2) {
            if (nav_var(&p, e, &v) || v > (unsigned long)(e - p)) break;
            if (v >= 8 && p[0] == 0x89 && p[1] == 'P' && p[2] == 'N' && p[3] == 'G') {
                k += (size_t)snprintf(o + k, on - k, " %d=PNG[%lu]", f, v);
                nav_save_png(a, p, (size_t)v);
            } else {
                for (txt = 1, i = 0; i < v; ++i)
                    if (p[i] < 0x20 && p[i] != '\t') { txt = 0; break; }
                if (txt) k += (size_t)snprintf(o + k, on - k, " %d=str[%lu]", f, v);
                else if (depth < 2 && v && nav_ok(p, p + v)) {
                    k += (size_t)snprintf(o + k, on - k, " %d={", f);
                    o[k] = 0;
                    nav_dump(a, p, (size_t)v, o, on, depth + 1);
                    k = strlen(o);
                    k += (size_t)snprintf(o + k, on - k, " }");
                } else k += (size_t)snprintf(o + k, on - k, " %d=bytes[%lu]", f, v);
            }
            p += v;
        } else if (wt == 5 && e - p >= 4) {
            k += (size_t)snprintf(o + k, on - k, " %d=f32", f);
            p += 4;
        } else if (wt == 1 && e - p >= 8) {
            k += (size_t)snprintf(o + k, on - k, " %d=f64", f);
            p += 8;
        } else {
            k += (size_t)snprintf(o + k, on - k, " ?wt%d", wt);
            break;
        }
    }
    if (k >= on) k = on - 1;
    o[k] = 0;
}

static const char *nav_name(int id)
{
    switch (id) {
    case 0x8001: return "NAV_START";
    case 0x8002: return "NAV_STOP";
    case 0x8003: return "STATUS";
    case 0x8004: return "TURN_EVENT";
    case 0x8005: return "DISTANCE_EVENT";
    case 0x8006: return "NAV_STATE";
    case 0x8007: return "CURRENT_POSITION";
    default: return "?";
    }
}

static int nav_dispatch(aa_t *a, int id, const unsigned char *b, size_t n)
{
    char o[600];
    o[0] = 0;
    ++g_nav_msgs;
    nav_dump(a, b, n, o, sizeof o, 0);
    a->lg("NAV rx #%u id=0x%04x %s len=%u:%s", g_nav_msgs, id, nav_name(id), (unsigned)n, o);
    return 0; /* never ends the AA session */
}

#endif

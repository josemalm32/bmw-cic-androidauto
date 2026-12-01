/* aapsplash: installer progress screen for the CIC, independent of the HMI.
 *
 * Uses its own hardware layer of the QNX Graphics Framework (libgf.so.1 on the
 * car) with its own surface, so it never fights the HMI for a framebuffer.
 * Car 2026-12-01: display 1280x480, 8 layers, HMI on layer 2 (main) with sid 3 as
 * its framebuffer; drawing into sid 3 flickered because the HMI repaints it.
 * The first free layer from 7 down to 3 is taken (exclusive attach), filled and
 * enabled; it is disabled and released on exit, so the HMI shows again.
 *
 * Usage: aapsplash [layer]   (default: first free of 7..3)
 * Progress comes from /tmp/aap_progress, one line: "<pct> <text>"
 *   pct 0..100 -> bar; "ERR <text>" -> red error; "EXIT" -> quit now.
 * After 100 or ERR it stays HOLD_S seconds, then quits; hard limit MAX_S.
 * Log (once): /tmp/aap_splash.log (the installer copies it to the stick).
 *
 * No QNX gf headers in the 6.3 SH SDK: the few declarations below follow
 * gf/gf.h (packed structs, <_pack1.h>), only pointers/ints are passed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>

typedef unsigned gf_sid_t;
typedef unsigned gf_color_t;
typedef struct _gf_dev *gf_dev_t;
typedef struct _gf_display *gf_display_t;
typedef struct _gf_layer *gf_layer_t;
typedef struct _gf_surface *gf_surface_t;
typedef struct _gf_context *gf_context_t;

#pragma pack(1)
typedef struct { unsigned ndisplays, flags; const char *description; unsigned vendor_id, device_id;
                 int index; long reserved[3]; } gf_dev_info_t;
typedef struct { unsigned nlayers, main_layer_index; unsigned short xres, yres; unsigned format;
                 int refresh; long reserved[6]; } gf_display_info_t;
typedef struct { gf_sid_t sid; int w, h; unsigned format, stride; unsigned char *vaddr;
                 unsigned long long paddr; int ncolors; void *colors; unsigned flags;
                 long reserved[6]; } gf_surface_info_t;
#pragma pack()

#define GF_ERR_OK 0
#define GF_DEVICE_INDEX(n) ((const char *)(n))
#define GF_LAYER_ATTACH_PASSIVE 1
#define GF_SURFACE_CREATE_2D_ACCESSIBLE 1

extern int gf_dev_attach(gf_dev_t *, const char *, gf_dev_info_t *);
extern int gf_display_attach(gf_display_t *, gf_dev_t, unsigned, gf_display_info_t *);
extern int gf_layer_attach(gf_layer_t *, gf_display_t, unsigned, unsigned);
extern void gf_layer_detach(gf_layer_t);
extern void gf_layer_enable(gf_layer_t);
extern void gf_layer_disable(gf_layer_t);
extern void gf_layer_set_surfaces(gf_layer_t, gf_surface_t *, unsigned);
extern void gf_layer_set_src_viewport(gf_layer_t, int, int, int, int);
extern void gf_layer_set_dst_viewport(gf_layer_t, int, int, int, int);
extern int gf_layer_update(gf_layer_t, unsigned);
extern int gf_surface_create_layer(gf_surface_t *, gf_layer_t *, int, int, int, int, unsigned, const void *, unsigned);
extern void gf_surface_free(gf_surface_t);
extern gf_surface_info_t *gf_surface_get_info(gf_surface_t, gf_surface_info_t *);
extern int gf_context_create(gf_context_t *);
extern int gf_context_set_surface(gf_context_t, gf_surface_t);
extern gf_color_t gf_context_set_fgcolor(gf_context_t, gf_color_t);
extern int gf_draw_begin(gf_context_t);
extern void gf_draw_end(gf_context_t);
extern int gf_draw_rect(gf_context_t, int, int, int, int);
extern int gf_draw_flush(gf_context_t);

#define PROGRESS "/tmp/aap_progress"
#define LOGF "/tmp/aap_splash.log"
#define HOLD_S 8
#define MAX_S 240
#define PERIOD_US 200000

#define C_BG 0x101418
#define C_FG 0xffffff
#define C_DIM 0x8a96a3
#define C_BAR 0x2f8f4e
#define C_BARBG 0x2a3038
#define C_ERR 0xd23c3c

/* 5x7 font, bit 4 = left column. Unknown characters draw as space. */
static const char kChars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.,:-%/()_>!";
static const unsigned char kGlyph[][7] = {
    {14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{14,17,16,16,16,17,14},{30,17,17,17,17,17,30},
    {31,16,16,30,16,16,31},{31,16,16,30,16,16,16},{14,17,16,23,17,17,15},{17,17,17,31,17,17,17},
    {14,4,4,4,4,4,14},{7,2,2,2,2,18,12},{17,18,20,24,20,18,17},{16,16,16,16,16,16,31},
    {17,27,21,21,17,17,17},{17,17,25,21,19,17,17},{14,17,17,17,17,17,14},{30,17,17,30,16,16,16},
    {14,17,17,17,21,18,13},{30,17,17,30,20,18,17},{15,16,16,14,1,1,30},{31,4,4,4,4,4,4},
    {17,17,17,17,17,17,14},{17,17,17,17,17,10,4},{17,17,17,21,21,21,10},{17,17,10,4,10,17,17},
    {17,17,10,4,4,4,4},{31,1,2,4,8,16,31},
    {14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},{31,2,4,2,1,17,14},
    {2,6,10,18,31,2,2},{31,16,30,1,1,17,14},{6,8,16,30,17,17,14},{31,1,2,4,8,8,8},
    {14,17,17,14,17,17,14},{14,17,17,15,1,2,12},
    {0,0,0,0,0,12,12},{0,0,0,0,12,4,8},{0,12,12,0,12,12,0},{0,0,0,31,0,0,0},
    {24,25,2,4,8,19,3},{1,1,2,4,8,16,16},{2,4,8,8,8,4,2},{8,4,2,2,2,4,8},
    {0,0,0,0,0,0,31},{8,4,2,1,2,4,8},{4,4,4,4,4,0,4}};

static gf_context_t g_ctx;

static void rect(int x, int y, int w, int h, gf_color_t c) {
    if (w <= 0 || h <= 0) return;
    gf_context_set_fgcolor(g_ctx, c);
    gf_draw_rect(g_ctx, x, y, x + w - 1, y + h - 1);
}

static int text_w(const char *s, int sc) { return (int)strlen(s) * 6 * sc - sc; }

static void text(int x, int y, const char *s, int sc, gf_color_t c) {
    gf_context_set_fgcolor(g_ctx, c);
    for (; *s; ++s, x += 6 * sc) {
        int ch = *s >= 'a' && *s <= 'z' ? *s - 32 : *s;
        const char *p = ch == ' ' ? 0 : strchr(kChars, ch);
        if (!p) continue;
        const unsigned char *g = kGlyph[p - kChars];
        for (int r = 0; r < 7; ++r)
            for (int col = 0; col < 5; ++col)
                if (g[r] & (16 >> col))
                    gf_draw_rect(g_ctx, x + col * sc, y + r * sc, x + col * sc + sc - 1, y + r * sc + sc - 1);
    }
}

static void paint(int w, int h, int pct, int err, const char *msg) {
    rect(0, 0, w, h, C_BG);
    const char *t1 = "ANDROID AUTO";
    text((w - text_w(t1, 6)) / 2, h / 5, t1, 6, C_FG);
    const char *t2 = err ? "INSTALL FAILED" : pct >= 100 ? "INSTALLED" : "INSTALLING...";
    text((w - text_w(t2, 3)) / 2, h / 5 + 62, t2, 3, err ? C_ERR : C_DIM);
    int bx = w / 8, bw = w - 2 * bx, by = h / 2 + 20, bh = 28;
    rect(bx, by, bw, bh, C_BARBG);
    rect(bx, by, err ? bw : bw * pct / 100, bh, err ? C_ERR : C_BAR);
    char m[48];
    strncpy(m, msg, sizeof m - 1); m[sizeof m - 1] = 0;
    while (text_w(m, 3) > w - 20 && strlen(m) > 1) m[strlen(m) - 1] = 0;
    text((w - text_w(m, 3)) / 2, by + bh + 24, m, 3, C_FG);
}

/* "<pct> <text>" | "ERR <text>" | "EXIT". Returns -1 to exit. */
static int read_progress(int *pct, int *err, char *msg, int n) {
    FILE *f = fopen(PROGRESS, "r");
    if (!f) return 0;
    char line[96] = "";
    if (!fgets(line, sizeof line, f)) line[0] = 0;
    fclose(f);
    line[strcspn(line, "\r\n")] = 0;
    if (!strncmp(line, "EXIT", 4)) return -1;
    char *sp = strchr(line, ' ');
    const char *t = sp ? sp + 1 : "";
    if (!strncmp(line, "ERR", 3)) { *err = 1; }
    else { *err = 0; *pct = atoi(line); if (*pct < 0) *pct = 0; if (*pct > 100) *pct = 100; }
    strncpy(msg, t, n - 1); msg[n - 1] = 0;
    return 0;
}

int main(int argc, char **argv) {
    int first = 7, last = 3;
    if (argc >= 2) first = last = atoi(argv[1]);
    FILE *log = fopen(LOGF, "w");
#define L(...) do { if (log) { fprintf(log, __VA_ARGS__); fflush(log); } } while (0)
    gf_dev_t dev; gf_display_t disp; gf_layer_t lay = 0; gf_surface_t surf = 0;
    gf_dev_info_t di; gf_display_info_t dpi; gf_surface_info_t si;
    memset(&di, 0, sizeof di); memset(&dpi, 0, sizeof dpi); memset(&si, 0, sizeof si);
    int rc, li;
    if ((rc = gf_dev_attach(&dev, GF_DEVICE_INDEX(0), &di)) != GF_ERR_OK) { L("dev_attach %d\n", rc); return 1; }
    L("dev ndisplays=%u desc=%s\n", di.ndisplays, di.description ? di.description : "-");
    if ((rc = gf_display_attach(&disp, dev, 0, &dpi)) != GF_ERR_OK) { L("display_attach %d\n", rc); return 1; }
    int w = dpi.xres, h = dpi.yres;
    L("display %dx%d nlayers=%u main=%u fmt=%x\n", w, h, dpi.nlayers, dpi.main_layer_index, dpi.format);
    if (first >= (int)dpi.nlayers) first = dpi.nlayers - 1;
    for (li = first; li >= last; --li) {
        if (li == (int)dpi.main_layer_index) continue;
        /* Car: exclusive attach fails with GF_ERR_IODISPLAY (2) on every layer (the CIC's
         * layermanager owns them); a passive attach may still take our own surface. */
        if ((rc = gf_layer_attach(&lay, disp, li, 0)) != GF_ERR_OK) {
            L("layer %d attach %d, trying passive\n", li, rc);
            if ((rc = gf_layer_attach(&lay, disp, li, GF_LAYER_ATTACH_PASSIVE)) != GF_ERR_OK) { L("layer %d passive %d\n", li, rc); lay = 0; continue; }
        }
        if ((rc = gf_surface_create_layer(&surf, &lay, 1, 0, w, h, dpi.format, 0, GF_SURFACE_CREATE_2D_ACCESSIBLE)) != GF_ERR_OK) {
            L("layer %d surface %d\n", li, rc); gf_layer_detach(lay); lay = 0; continue;
        }
        break;
    }
    if (!lay) { L("no free layer\n"); return 1; }
    gf_surface_get_info(surf, &si);
    L("layer %d surface sid=%u %dx%d fmt=%x stride=%u\n", li, si.sid, si.w, si.h, si.format, si.stride);
    if ((rc = gf_context_create(&g_ctx)) != GF_ERR_OK || gf_context_set_surface(g_ctx, surf) != GF_ERR_OK) {
        L("context %d\n", rc); gf_surface_free(surf); gf_layer_detach(lay); return 1;
    }

    int pct = -1, err = 0, shown = 0; char msg[64] = "PLEASE WAIT", last_msg[64] = "";
    int last_pct = -2, last_err = -1;
    time_t start = time(0), done = 0;
    for (;;) {
        int p = pct < 0 ? 0 : pct;
        if (read_progress(&p, &err, msg, sizeof msg) < 0) break;
        pct = p;
        time_t now = time(0);
        if ((err || pct >= 100) && !done) done = now;
        if (!(err || pct >= 100)) done = 0;
        if ((done && now - done >= HOLD_S) || now - start >= MAX_S) break;
        if (pct != last_pct || err != last_err || strcmp(msg, last_msg)) {   /* draw only on change */
            if (gf_draw_begin(g_ctx) == GF_ERR_OK) {
                paint(w, h, pct, err, msg);
                gf_draw_flush(g_ctx);
                gf_draw_end(g_ctx);
            }
            if (!shown) {
                gf_layer_set_surfaces(lay, &surf, 1);
                gf_layer_set_src_viewport(lay, 0, 0, w - 1, h - 1);
                gf_layer_set_dst_viewport(lay, 0, 0, w - 1, h - 1);
                gf_layer_enable(lay);
                rc = gf_layer_update(lay, 0);
                L("layer %d enabled, update %d\n", li, rc);
                shown = 1;
            }
            last_pct = pct; last_err = err; strcpy(last_msg, msg);
        }
        usleep(PERIOD_US);
    }
    gf_layer_disable(lay);
    gf_layer_update(lay, 0);
    gf_surface_free(surf);
    gf_layer_detach(lay);
    L("layer %d released\n", li);
    if (log) fclose(log);
    return 0;
}

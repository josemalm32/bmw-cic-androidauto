/*
 * A clock fine enough to time one bulk IN transfer's copy or one frame in lwIP, for the timing lines.
 *
 * On the CIC (QNX 6.3, SH7785) CLOCK_MONOTONIC moves once per tick (1 ms; the logs' times show it), and the thread
 * CPU clocks are no finer, so a 2 KB copy reads as 0 or 1 ms. wl_cycles_ns() reads TMU1, the counter
 * sys/neutrino.h's ClockCycles() reads (TCOR1 - TCNT1, mapped into every process at 0x7bff8000). Two cases:
 *
 * - TMU1 runs free (TCOR1 = 0xFFFFFFFF): a 32-bit count of Pck/4 since startup, wrapping every 2^32 counts. This is
 *   what the CIC's startup-sh7785 sets up (its init_qtime; TMU0 is the tick), and why ClockCycles() returns the count
 *   << 32 and qtime->cycles_per_sec is the rate << 32. The rate is cycles_per_sec >> 32. The count is made 64-bit with
 *   the tick time (qtime->nsec): of the counts with the read's low 32 bits, the one nearest the tick time's guess,
 *   which is anchored to TMU1 at the first read. Right while the tick time and TMU1 stay within 2^31 counts of each
 *   other (173 s at 12.4 MHz); ClockAdjust slewing the tick time for that long would break it.
 * - TMU1 reloads at each tick (any other TCOR1): the time of the tick (qtime->nsec) plus the count made in this
 *   tick, scaled by nsec_inc / (TCOR1 + 1). (Handled separately from TCOR1 = 0xFFFFFFFF so TCOR1 + 1 never overflows
 *   to 0.)
 *
 * Rates outside 0.5..200 MHz, a cycles_per_sec without the << 32, or a measured rate that disagrees with it
 * (wl_cycles_setup_line) make the clock invalid. wl_cycles_ns() then falls back to CLOCK_MONOTONIC,
 * wl_cycles_valid() is 0, and wl_cycles_per_byte_x10() gives 0. Wall time, not CPU time: a thread preempted
 * meanwhile counts the other thread's time too, which is why the timing lines also give a minimum. Only differences
 * of two readings mean anything (the origin is arbitrary).
 *
 * Elsewhere (the host tests): CLOCK_MONOTONIC. The conversion itself (wl_cycles_cal_*) is plain C, tested on the
 * host.
 *
 * Nanoseconds. WL_CYCLES_MHZ turns them into SH4 CPU cycles: the CIC's SH7785 runs at 594 MHz (from pidin info).
 * On the host the "cycles" are only nanoseconds scaled by that.
 */
#ifndef WL_CYCLES_H
#define WL_CYCLES_H

#include <stdint.h>
#include <stdio.h>
#include <time.h>

#define WL_CYCLES_MHZ 594

/* What a TMU can count at: Pck/4 (startup-sh7785's TCR = 0) or a coarser prescaler, Pck being tens of MHz. */
#define WL_CYCLES_HZ_MIN 500000u
#define WL_CYCLES_HZ_MAX 200000000u

enum { WL_CYCLES_UNSET, WL_CYCLES_FREE, WL_CYCLES_TICK, WL_CYCLES_INVALID };

struct wl_cycles_cal {
    volatile int mode;  /* written last: a reader seeing it sees the rest */
    uint32_t hz;        /* TMU1 counts per second */
    uint32_t npc_q16;   /* ns per count << 16 */
    uint32_t cpk_q16;   /* free: counts per 1024 ns << 16 */
    uint32_t per;       /* tick: counts per tick (TCOR1 + 1) */
    int32_t off;        /* free: TMU1's count minus the tick time's guess of it, at the first read */
    const char *why;    /* invalid: why */
};

static inline void wl_cycles_cal_publish(struct wl_cycles_cal *c, const struct wl_cycles_cal *k)
{
    c->hz = k->hz;
    c->npc_q16 = k->npc_q16;
    c->cpk_q16 = k->cpk_q16;
    c->per = k->per;
    c->off = k->off;
    c->why = k->why;
    __asm__ __volatile__("" ::: "memory");
    c->mode = k->mode;
}

/* Free: the count the tick time nsec stands for (before off), floor(nsec * hz / 1e9) to within one count. */
static inline uint64_t wl_cycles_cal_guess(const struct wl_cycles_cal *c, uint64_t nsec)
{
    uint64_t a = nsec >> 10;
    return (((a >> 32) * c->cpk_q16) << 16) + (((a & 0xffffffffu) * c->cpk_q16) >> 16);
}

/* count: TCOR1 - TCNT1 at the tick time nsec; tcor1, cps, nsec_inc: the raw values. */
static inline void wl_cycles_cal_init(struct wl_cycles_cal *c, uint32_t tcor1, uint64_t cps, uint32_t nsec_inc,
                                      uint64_t nsec, uint32_t count)
{
    struct wl_cycles_cal k;
    uint64_t hz;
    k.hz = k.npc_q16 = k.cpk_q16 = k.per = 0;
    k.off = 0;
    k.why = NULL;
    if (tcor1 == 0xffffffffu) {
        hz = (cps + 0x80000000ull) >> 32;
        if (hz < WL_CYCLES_HZ_MIN || hz > WL_CYCLES_HZ_MAX) {
            k.mode = WL_CYCLES_INVALID;
            k.why = "TMU1 runs free but cycles_per_sec >> 32 is no TMU rate";
        } else {
            k.mode = WL_CYCLES_FREE;
            k.hz = (uint32_t)hz;
            k.npc_q16 = (uint32_t)((1000000000ull << 16) / hz);
            k.cpk_q16 = (uint32_t)((hz << 26) / 1000000000ull);
            k.off = (int32_t)(count - (uint32_t)wl_cycles_cal_guess(&k, nsec));
        }
    } else {
        k.per = tcor1 + 1u;
        hz = nsec_inc ? (uint64_t)k.per * 1000000000ull / nsec_inc : 0;
        if (hz < WL_CYCLES_HZ_MIN || hz > WL_CYCLES_HZ_MAX) {
            k.mode = WL_CYCLES_INVALID;
            k.why = "TMU1 reloads but (TCOR1 + 1) per nsec_inc is no TMU rate";
        } else {
            k.mode = WL_CYCLES_TICK;
            k.hz = (uint32_t)hz;
            k.npc_q16 = (uint32_t)(((uint64_t)nsec_inc << 16) / k.per);
        }
    }
    wl_cycles_cal_publish(c, &k);
}

/* Free: ns of the count whose low 32 bits are count, nearest the tick time's guess. The guess is biased by 2^32 so
 * that it never goes below 0; the origin is arbitrary anyway. */
static inline uint64_t wl_cycles_cal_free_ns(const struct wl_cycles_cal *c, uint64_t nsec, uint32_t count)
{
    uint64_t guess = wl_cycles_cal_guess(c, nsec) + 0x100000000ull + (uint64_t)(int64_t)c->off;
    uint64_t full = guess + (uint64_t)(int64_t)(int32_t)(count - (uint32_t)guess);
    return (((full >> 32) * c->npc_q16) << 16) + (((full & 0xffffffffu) * c->npc_q16) >> 16);
}

/* Tick: the tick's time plus count counts into it. */
static inline uint64_t wl_cycles_cal_tick_ns(const struct wl_cycles_cal *c, uint64_t nsec, uint32_t count)
{
    return nsec + (((uint64_t)count * c->npc_q16) >> 16);
}

/* A window's cycle clock time against CLOCK_MONOTONIC's (1 ms steps): within 1 % + 3 ms. */
static inline int wl_cycles_window_ok(uint64_t cyc_ns, uint64_t mono_ns)
{
    uint64_t d = cyc_ns > mono_ns ? cyc_ns - mono_ns : mono_ns - cyc_ns;
    return d <= mono_ns / 100u + 3000000u;
}

/* t1 - t0, 0 if the clock went back. */
static inline uint64_t wl_cycles_diff(uint64_t t1, uint64_t t0)
{
    return t1 > t0 ? t1 - t0 : 0;
}

static inline uint64_t wl_cycles_mono_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}

#if defined(__QNX__) && defined(__SH4__)
#include <sys/syspage.h>

#define WL_CYCLES_TMU_PAGE 0x7bff8000u     /* __SH_VM_TIMERPAGE_ADDR: TOCR's page, 0xffd80000 */
#define WL_CYCLES_TMU32(off) (*(volatile const uint32_t *)(WL_CYCLES_TMU_PAGE + (off)))
#define WL_CYCLES_TMU16(off) (*(volatile const uint16_t *)(WL_CYCLES_TMU_PAGE + (off)))
#define WL_CYCLES_TMU8(off) (*(volatile const uint8_t *)(WL_CYCLES_TMU_PAGE + (off)))
#define WL_CYCLES_TSTR 0x04u
#define WL_CYCLES_TCOR0 0x08u
#define WL_CYCLES_TCNT0 0x0cu
#define WL_CYCLES_TCR0 0x10u
#define WL_CYCLES_TCOR1 0x14u
#define WL_CYCLES_TCNT1 0x18u
#define WL_CYCLES_TCR1 0x1cu

/* The tick time and TCNT1, read together (nsec is 64-bit: re-read until both halves agree around TCNT1). */
static __inline__ uint64_t wl_cycles_read(uint32_t *tcnt1)
{
    struct qtime_entry *qt = SYSPAGE_ENTRY(qtime);
    uint64_t t0, t1;
    uint32_t b;
    do {
        t0 = qt->nsec;
        b = WL_CYCLES_TMU32(WL_CYCLES_TCNT1);
        t1 = qt->nsec;
    } while (t0 != t1);
    *tcnt1 = b;
    return t0;
}

/* This file's calibration (one per translation unit; racing first reads agree but for off, by a few counts, which
 * does not change which count is nearest). */
static __inline__ struct wl_cycles_cal *wl_cycles_cal(void)
{
    static struct wl_cycles_cal cal;
    if (!cal.mode) {
        struct qtime_entry *qt = SYSPAGE_ENTRY(qtime);
        uint32_t tcor1 = WL_CYCLES_TMU32(WL_CYCLES_TCOR1), b;
        uint64_t nsec = wl_cycles_read(&b);
        wl_cycles_cal_init(&cal, tcor1, qt->cycles_per_sec, qt->nsec_inc, nsec, tcor1 - b);
    }
    return &cal;
}

static __inline__ uint64_t wl_cycles_ns(void)
{
    struct wl_cycles_cal *c = wl_cycles_cal();
    uint32_t a, b;
    uint64_t t0, t1;
    if (c->mode == WL_CYCLES_FREE) {
        t0 = wl_cycles_read(&b);
        return wl_cycles_cal_free_ns(c, t0, 0xffffffffu - b);
    }
    if (c->mode == WL_CYCLES_TICK) {
        struct qtime_entry *qt = SYSPAGE_ENTRY(qtime);
        volatile const uint32_t *tcnt = (volatile const uint32_t *)(WL_CYCLES_TMU_PAGE + WL_CYCLES_TCNT1);
        /* A reload between the reads (TCNT1 going up) or a tick update (nsec changing) reads again. */
        do {
            a = *tcnt;
            t0 = qt->nsec;
            b = *tcnt;
            t1 = qt->nsec;
        } while (b > a || t0 != t1);
        return wl_cycles_cal_tick_ns(c, t0, c->per - 1u - b);
    }
    return wl_cycles_mono_ns();
}

static __inline__ int wl_cycles_valid(void)
{
    int m = wl_cycles_cal()->mode;
    return m == WL_CYCLES_FREE || m == WL_CYCLES_TICK;
}

/* The first read after the tick time moves: its time and TMU1's count (TCOR1 - TCNT1). -1 if it does not move. */
static __inline__ int wl_cycles_edge(uint32_t tcor1, uint64_t *nsec, uint32_t *count)
{
    uint32_t b;
    uint64_t t0 = wl_cycles_read(&b), t;
    unsigned long i;
    for (i = 0; i < 2000000ul; i++) {
        t = wl_cycles_read(&b);
        if (t != t0) {
            *nsec = t;
            *count = tcor1 - b;
            return 0;
        }
    }
    return -1;
}

/* Once, at setup, in the thread whose timing lines use the clock (it sleeps 20 ms): the raw values, the mode, ns per
 * count, and TMU1's rate measured against the tick time over ~20 ms. A free-running TMU1 whose measured rate is more
 * than 2 % off cycles_per_sec's makes this file's clock invalid. */
static __inline__ void wl_cycles_setup_line(char *buf, size_t len)
{
    struct wl_cycles_cal *c = wl_cycles_cal();
    struct qtime_entry *qt = SYSPAGE_ENTRY(qtime);
    uint32_t tcor1 = WL_CYCLES_TMU32(WL_CYCLES_TCOR1), tcor0 = WL_CYCLES_TMU32(WL_CYCLES_TCOR0);
    uint32_t r1 = WL_CYCLES_TMU32(WL_CYCLES_TCNT1), r2 = WL_CYCLES_TMU32(WL_CYCLES_TCNT1);
    uint32_t r3 = WL_CYCLES_TMU32(WL_CYCLES_TCNT1), tcnt0 = WL_CYCLES_TMU32(WL_CYCLES_TCNT0);
    unsigned tcr0 = WL_CYCLES_TMU16(WL_CYCLES_TCR0), tcr1 = WL_CYCLES_TMU16(WL_CYCLES_TCR1);
    unsigned tstr = WL_CYCLES_TMU8(WL_CYCLES_TSTR);
    uint64_t cps = qt->cycles_per_sec, na = 0, nb = 0, meas = 0;
    uint32_t nsec_inc = qt->nsec_inc, ca = 0, cb = 0;
    uint64_t hz0 = nsec_inc ? ((uint64_t)tcor0 + 1u) * 1000000000ull / nsec_inc : 0;
    struct timespec ts = {0, 20000000};
    char m[96] = "not measured";
    if (wl_cycles_edge(tcor1, &na, &ca) == 0) {
        nanosleep(&ts, NULL);
        if (wl_cycles_edge(tcor1, &nb, &cb) == 0 && nb > na) {
            meas = (uint64_t)(cb - ca) * 1000000000ull / (nb - na);
            snprintf(m, sizeof(m), "%llu Hz (%lu counts in %llu us of tick time)", (unsigned long long)meas,
                     (unsigned long)(cb - ca), (unsigned long long)((nb - na) / 1000u));
        }
    } else {
        snprintf(m, sizeof(m), "not measured: the tick time did not move");
    }
    if (c->mode == WL_CYCLES_FREE && (meas > c->hz ? meas - c->hz : c->hz - meas) * 50u > c->hz) {
        struct wl_cycles_cal k = *c;
        k.mode = WL_CYCLES_INVALID;
        k.why = meas ? "TMU1's measured rate is not cycles_per_sec's" : "TMU1's rate could not be measured";
        wl_cycles_cal_publish(c, &k);
    }
    snprintf(buf, len,
             "cycle clock: TMU1 TCOR1 0x%08lx TCR1 0x%04x, TCNT1 0x%08lx 0x%08lx 0x%08lx; TSTR 0x%02x; "
             "cycles_per_sec 0x%016llx (>> 32: %llu Hz); nsec_inc %lu ns; TMU1 measured %s; "
             "TMU0 TCOR0 %lu TCNT0 %lu TCR0 0x%04x (%llu Hz at nsec_inc) | %s%s%s, %lu.%03lu ns per count",
             (unsigned long)tcor1, tcr1, (unsigned long)r1, (unsigned long)r2, (unsigned long)r3, tstr,
             (unsigned long long)cps, (unsigned long long)((cps + 0x80000000ull) >> 32), (unsigned long)nsec_inc, m,
             (unsigned long)tcor0, (unsigned long)tcnt0, tcr0, (unsigned long long)hz0,
             c->mode == WL_CYCLES_FREE ? "TMU1 runs free: cyc fields valid"
             : c->mode == WL_CYCLES_TICK ? "TMU1 reloads each tick: cyc fields valid" : "cyc fields INVALID (",
             c->mode == WL_CYCLES_INVALID && c->why ? c->why : "", c->mode == WL_CYCLES_INVALID ? ")" : "",
             (unsigned long)(c->npc_q16 >> 16), (unsigned long)(((c->npc_q16 & 0xffffu) * 1000u) >> 16));
}
#else
static inline uint64_t wl_cycles_ns(void)
{
    return wl_cycles_mono_ns();
}

static inline int wl_cycles_valid(void)
{
    return 1;
}

static inline void wl_cycles_setup_line(char *buf, size_t len)
{
    snprintf(buf, len, "cycle clock: CLOCK_MONOTONIC (not the CIC)");
}
#endif

/* SH4 cycles per byte (x10, for one decimal) of ns spent on bytes; 0 for no bytes or an invalid clock. */
static inline unsigned wl_cycles_per_byte_x10(uint64_t ns, uint64_t bytes)
{
    return bytes && wl_cycles_valid() ? (unsigned)(ns * WL_CYCLES_MHZ / 100u / bytes) : 0u;
}

#endif

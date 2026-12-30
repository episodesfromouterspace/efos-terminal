/* EFOS CLOUDSEED: the send reverb CLOUDSEED, a port of the Schwung CloudSeed module (charlesvestal/schwung-cloudseed,
 * src/dsp/cloudseed.c, MIT), itself a C translation of CloudSeedCore by Ghost Note Audio (MIT).
 * Ported 1:1 for the path that module runs: input high cut (Lp1) -> pre-delay -> early allpass diffuser
 * (4..11 modulated allpass stages) -> 8 modulated delay lines with feedback through a one-block buffer and
 * a damping low-pass in the loop -> sum x 1/sqrt(8). Left and right differ only by their random seeds
 * (cross seed), so a mono send comes out wide. Parts that module leaves switched off (multitap, late
 * diffusion, shelves, low cut) are left out. Same seeds, curves and parameter mapping as the module.
 * Differences: libm calls are EFOS's own approximations, buffers are sized for up to 48 kHz instead of
 * 192 kHz (the module only runs at 48 kHz), no allocation, and mono in.
 * It works in blocks of 128 (its feedback runs one block late, as in the original), so the send is
 * 128 samples later than the others (2.7 ms).
 * Knobs: SIZE, DECAY, MOD (mod amount), TONE (high cut). Fixed at the module's defaults: pre-delay 0,
 * diffusion 0.7, mod rate 0.3, cross seed 0.5. */
#ifndef EFS_CLOUDSEED_H
#define EFS_CLOUDSEED_H
#include "efs_math.h"

#define CS_BLOCK 128
#define CS_LINES 8                    /* the module's line count */
#define CS_LINES_MAX 12               /* seeds are drawn for 12, as in the original */
#define CS_STAGES 12
#define CS_DLY 73728                  /* line delay buffer: 1.5 x 1000 ms at 48 kHz plus modulation */
#define CS_PRE 512                    /* pre-delay buffer (pre-delay is fixed at 0) */
#define CS_AP 8192                    /* allpass buffer: 100 ms at 48 kHz plus modulation */
#define CS_UPD 8                      /* MODULATION_UPDATE_RATE */
#define CS_SMOOTH 0.00008f            /* DELAY_SMOOTH_COEFF */

static inline float cs_pow10(float x) { return efs_exp2(x * 3.3219281f); }
static inline float cs_db2gain(float db) { return cs_pow10(db * 0.05f); }
static inline float cs_resp2dec(float x) { return (cs_pow10(2.f * x) - 1.f) * (100.f / 99.f) * 0.01f; }
static inline float cs_resp3dec(float x) { return (cs_pow10(3.f * x) - 1.f) * (1000.f / 999.f) * 0.001f; }
static inline float cs_resp4oct(float x) { return (efs_exp2(4.f * x) - 1.f) * (16.f / 15.f) * 0.0625f; }
static inline float cs_frac1(float x) { return x - (float)(int)x; }

/* LcgRandom / RandomBuffer */
static void cs_rand_buf(uint32_t seed, float *out, int n) {
    uint64_t x = seed;
    for (int i = 0; i < n; i++) { x = (22695477ull * x + 1ull) & 0xFFFFFFFFull; out[i] = (float)(uint32_t)x / 4294967295.f; }
}
static void cs_rand_cross(uint32_t seed, float cross, float *out, int n) {
    float a[CS_LINES_MAX * 3], b[CS_LINES_MAX * 3];
    cs_rand_buf(seed, a, n); cs_rand_buf(~seed, b, n);      /* ~seed: the LCG keeps only the low 32 bits, so this equals the module's 64-bit ~seed */
    for (int i = 0; i < n; i++) out[i] = a[i] * (1.f - cross) + b[i] * cross;
}

/* Lp1 */
typedef struct { float fs, b0, a1, out; } CsLp1;
static void cs_lp1_set(CsLp1 *f, float hz) {
    if (hz >= f->fs * 0.5f) hz = f->fs * 0.499f;
    float c = efs_sin2pi(hz / f->fs + 0.25f), nn = 2.f - c, al = nn - efs_sqrt(nn * nn - 1.f);
    f->a1 = al; f->b0 = 1.f - al;
}
static inline float cs_lp1(CsLp1 *f, float x) {
    if (x == 0.f && f->out < 0.0000001f) f->out = 0.f; else f->out = f->b0 * x + f->a1 * f->out;
    return f->out;
}

/* ModulatedAllpass */
typedef struct {
    float buf[CS_AP]; int idx, sp, da, db; float ph, ga, gb, cur, fb, amt, rate; int tgt;
} CsAp;
static void cs_ap_update(CsAp *a) {
    float sf = 1.f - (1.f - CS_SMOOTH) * (1.f - CS_SMOOTH) * (1.f - CS_SMOOTH) * (1.f - CS_SMOOTH)
                   * (1.f - CS_SMOOTH) * (1.f - CS_SMOOTH) * (1.f - CS_SMOOTH) * (1.f - CS_SMOOTH);
    a->cur += ((float)a->tgt - a->cur) * sf;
    a->ph += a->rate * CS_UPD; if (a->ph > 1.f) a->ph = cs_frac1(a->ph);
    float m = efs_sin2pi(a->ph), ma = a->amt;
    if (ma >= a->cur) ma = a->cur - 1.f;
    float t = a->cur + ma * m; if (t <= 0.f) t = 1.f;
    a->da = (int)t; a->db = a->da + 1;
    float p = t - (float)a->da; a->ga = 1.f - p; a->gb = p;
}
static void cs_ap_run(CsAp *a, const float *in, float *out, int n) {   /* with modulation and interpolation, as the early diffuser runs */
    for (int i = 0; i < n; i++) {
        if (a->sp >= CS_UPD) { cs_ap_update(a); a->sp = 0; }
        int ia = a->idx - a->da, ib = a->idx - a->db;
        if (ia < 0) ia += CS_AP; if (ib < 0) ib += CS_AP;
        float bo = a->buf[ia] * a->ga + a->buf[ib] * a->gb, v = in[i] + bo * a->fb;
        a->buf[a->idx] = v; out[i] = bo - v * a->fb;
        if (++a->idx >= CS_AP) a->idx -= CS_AP;
        a->sp++;
    }
}

/* ModulatedDelay */
typedef struct {
    float *buf; int size, w, ra, rb, sp; float ph, ga, gb, cur, amt, rate; int tgt;
} CsDly;
static void cs_dly_update(CsDly *d) {
    float sf = 1.f - (1.f - CS_SMOOTH) * (1.f - CS_SMOOTH) * (1.f - CS_SMOOTH) * (1.f - CS_SMOOTH)
                   * (1.f - CS_SMOOTH) * (1.f - CS_SMOOTH) * (1.f - CS_SMOOTH) * (1.f - CS_SMOOTH);
    d->cur += ((float)d->tgt - d->cur) * sf;
    d->ph += d->rate * CS_UPD; if (d->ph > 1.f) d->ph = cs_frac1(d->ph);
    float t = d->cur + d->amt * efs_sin2pi(d->ph);
    int a = (int)t, b = a + 1; float p = t - (float)a;
    d->ga = 1.f - p; d->gb = p;
    d->ra = d->w - a; d->rb = d->w - b;
    if (d->ra < 0) d->ra += d->size; if (d->rb < 0) d->rb += d->size;
}
static void cs_dly_run(CsDly *d, const float *in, float *out, int n) {
    for (int i = 0; i < n; i++) {
        if (d->sp >= CS_UPD) { cs_dly_update(d); d->sp = 0; }
        d->buf[d->w] = in[i];
        out[i] = d->buf[d->ra] * d->ga + d->buf[d->rb] * d->gb;
        if (++d->w >= d->size) d->w -= d->size;
        if (++d->ra >= d->size) d->ra -= d->size;
        if (++d->rb >= d->size) d->rb -= d->size;
        d->sp++;
    }
}

/* DelayLine (late diffuser and shelves off, damping low-pass on, output tapped before the filter) */
typedef struct { CsDly d; CsLp1 lp; float fbuf[CS_BLOCK]; int fcount; float fb; } CsLine;

/* AllpassDiffuser */
typedef struct { CsAp f[CS_STAGES]; int delay, stages; float seeds[CS_STAGES * 3], cross; } CsDiff;
static void cs_diff_update(CsDiff *d) {
    for (int i = 0; i < CS_STAGES; i++) {
        int t = (int)((float)d->delay * cs_pow10(d->seeds[i]) * 0.1f); if (t < 1) t = 1;
        if (t > CS_AP - 200) t = CS_AP - 200;
        d->f[i].tgt = t;
    }
}

typedef struct {
    float  dbuf[CS_LINES][CS_DLY], pbuf[CS_PRE];
    CsDiff diff;
    CsLine line[CS_LINES];
    CsDly  pre;
    CsLp1  hc;
    float  lseeds[CS_LINES_MAX * 3], cross;
} CsChan;

typedef struct {
    CsChan ch[2];
    float  in[CS_BLOCK], ol[CS_BLOCK], orr[CS_BLOCK];
    int    pos, ok;
    float  rate, ret, k[4];           /* the last knob values applied */
    uint32_t rng;
} CloudSeed;

static float cs_rnd(CloudSeed *c) { c->rng = c->rng * 1664525u + 1013904223u; return (float)(c->rng >> 8) / 16777216.f; }

static void cs_chan_init(CloudSeed *c, CsChan *h, float rate) {
    for (int i = 0; i < CS_LINES; i++) {
        float *b = h->dbuf[i]; for (int j = 0; j < CS_DLY; j++) b[j] = 0.f;
        CsLine *l = &h->line[i]; CsDly z = { 0 }; l->d = z;
        l->d.buf = b; l->d.size = CS_DLY; l->d.ph = 0.01f + 0.98f * cs_rnd(c);
        l->d.cur = 100.f; l->d.tgt = 100; cs_dly_update(&l->d);
        l->lp.fs = rate; l->lp.out = 0.f; cs_lp1_set(&l->lp, 1000.f);
        for (int j = 0; j < CS_BLOCK; j++) l->fbuf[j] = 0.f;
        l->fcount = 0; l->fb = 0.f;
    }
    for (int j = 0; j < CS_PRE; j++) h->pbuf[j] = 0.f;
    { CsDly z = { 0 }; h->pre = z; }
    h->pre.buf = h->pbuf; h->pre.size = CS_PRE; h->pre.ph = 0.01f + 0.98f * cs_rnd(c);
    h->pre.cur = 100.f; h->pre.tgt = 100; cs_dly_update(&h->pre);
    CsDiff *d = &h->diff;
    for (int i = 0; i < CS_STAGES; i++) {
        CsAp *a = &d->f[i]; for (int j = 0; j < CS_AP; j++) a->buf[j] = 0.f;
        a->idx = CS_AP - 1; a->sp = 0; a->ph = 0.01f + 0.98f * cs_rnd(c);
        a->cur = 100.f; a->tgt = 100; a->fb = 0.5f; a->amt = 0.f; a->rate = 0.f; cs_ap_update(a);
    }
    d->delay = 100; d->stages = 1; d->cross = 0.f;
    cs_rand_cross(23456u, 0.f, d->seeds, CS_STAGES * 3); cs_diff_update(d);
    h->hc.fs = rate; h->hc.out = 0.f; cs_lp1_set(&h->hc, 20000.f);
    h->cross = 0.f;
}

/* v2_apply_parameters of the module, for one channel */
static void cs_chan_apply(CsChan *h, int right, float rate, float predelay, float size, float decay,
                          float diffusion, float high_cut, float cross_seed, float mod_rate, float mod_amount) {
    int pd = (int)(cs_resp2dec(predelay) * 500.f / 1000.f * rate); if (pd < 1) pd = 1; if (pd > CS_PRE - 4) pd = CS_PRE - 4;
    h->pre.tgt = pd;
    int lds = (int)((20.f + cs_resp2dec(size) * 980.f) / 1000.f * rate);
    float ldec = (0.05f + cs_resp3dec(decay) * 59.95f) * rate;
    float lma = mod_amount * 2.5f * rate / 1000.f, lmr = cs_resp2dec(mod_rate) * 5.f;
    /* channel_update_lines (it uses the cross seed set by the previous apply, as in the module) */
    cs_rand_cross(12345u, h->cross, h->lseeds, CS_LINES_MAX * 3);
    for (int i = 0; i < CS_LINES; i++) {
        float ma = lma * (0.7f + 0.3f * h->lseeds[i]);
        float mr = lmr * (0.7f + 0.3f * h->lseeds[CS_LINES_MAX + i]) / rate;
        float ds = (0.5f + 1.f * h->lseeds[CS_LINES_MAX * 2 + i]) * (float)lds;
        if (ds < ma + 2.f) ds = ma + 2.f;
        if (ds > (float)(CS_DLY - 200)) ds = (float)(CS_DLY - 200);
        CsLine *l = &h->line[i];
        l->d.tgt = (int)ds; l->fb = cs_db2gain(ds / ldec * -60.f); l->d.amt = ma; l->d.rate = mr;
    }
    CsDiff *d = &h->diff;
    d->stages = 4 + (int)(diffusion * 7.999f);
    d->delay = (int)((10.f + size * 90.f) / 1000.f * rate); cs_diff_update(d);
    for (int i = 0; i < CS_STAGES; i++) d->f[i].fb = diffusion;
    float dma = mod_amount * 2.5f * rate / 1000.f;
    for (int i = 0; i < CS_STAGES; i++) d->f[i].amt = dma * (0.85f + 0.3f * d->seeds[CS_STAGES + i]);
    float dmr = cs_resp2dec(mod_rate) * 5.f;
    for (int i = 0; i < CS_STAGES; i++) d->f[i].rate = dmr * (0.85f + 0.3f * d->seeds[CS_STAGES * 2 + i]) / rate;
    cs_lp1_set(&h->hc, 400.f + cs_resp4oct(high_cut) * 19600.f);
    /* channel_set_cross_seed: the right channel 0.5 x seed, the left 1 - 0.5 x seed; new diffuser seeds */
    h->cross = right ? 0.5f * cross_seed : 1.f - 0.5f * cross_seed;
    d->cross = h->cross; cs_rand_cross(23456u, d->cross, d->seeds, CS_STAGES * 3); cs_diff_update(d);
    /* the module sets the diffuser modulation before the new seeds; the next apply uses these seeds */
    float eq = 400.f + cs_resp4oct(high_cut * 0.8f) * 19600.f;
    for (int i = 0; i < CS_LINES; i++) cs_lp1_set(&h->line[i].lp, eq);
}

static void cs_chan_run(CsChan *h, const float *in, float *out) {
    float t[CS_BLOCK], lo[CS_BLOCK], sum[CS_BLOCK];
    for (int i = 0; i < CS_BLOCK; i++) { float x = cs_lp1(&h->hc, in[i]); t[i] = x * x < 0.000000001f ? 0.f : x; }
    cs_dly_run(&h->pre, t, t, CS_BLOCK);
    CsDiff *d = &h->diff;
    cs_ap_run(&d->f[0], t, t, CS_BLOCK);
    for (int i = 1; i < d->stages; i++) cs_ap_run(&d->f[i], t, t, CS_BLOCK);
    for (int i = 0; i < CS_BLOCK; i++) sum[i] = 0.f;
    for (int k = 0; k < CS_LINES; k++) {
        CsLine *l = &h->line[k];
        for (int i = 0; i < CS_BLOCK; i++) lo[i] = t[i] + (i < l->fcount ? l->fbuf[i] : 0.f) * l->fb;
        cs_dly_run(&l->d, lo, lo, CS_BLOCK);
        for (int i = 0; i < CS_BLOCK; i++) { sum[i] += lo[i]; l->fbuf[i] = cs_lp1(&l->lp, lo[i]); }
        l->fcount = CS_BLOCK;
    }
    float g = 1.f / efs_sqrt((float)CS_LINES);
    for (int i = 0; i < CS_BLOCK; i++) out[i] = sum[i] * g;
}

static void cs_init(CloudSeed *c, float rate) {
    c->rng = 0xC10D5EEDu;
    cs_chan_init(c, &c->ch[0], rate); cs_chan_init(c, &c->ch[1], rate);
    for (int i = 0; i < CS_BLOCK; i++) c->in[i] = c->ol[i] = c->orr[i] = 0.f;
    c->pos = 0; c->rate = rate; c->ok = 1;
    for (int i = 0; i < 4; i++) c->k[i] = -1.f;
}

/* size, decay, mod amount, high cut 0..1; the rest at the module's defaults */
static void cs_set(CloudSeed *c, float size, float decay, float mod, float hcut, float ret) {
    c->ret = ret;
    if (size == c->k[0] && decay == c->k[1] && mod == c->k[2] && hcut == c->k[3]) return;
    int first = c->k[0] < 0.f;
    c->k[0] = size; c->k[1] = decay; c->k[2] = mod; c->k[3] = hcut;
    for (int r = 0; r < (first ? 2 : 1); r++)              /* at the start twice, so the lines get the cross seed (as after the module's load) */
        for (int ch = 0; ch < 2; ch++) cs_chan_apply(&c->ch[ch], ch, c->rate, 0.f, size, decay, 0.7f, hcut, 0.5f, 0.3f, mod);
}

static inline void cs_tick(CloudSeed *c, float in, float *L, float *R) {
    *L = c->ol[c->pos] * c->ret; *R = c->orr[c->pos] * c->ret;
    c->in[c->pos] = in;
    if (++c->pos >= CS_BLOCK) {
        c->pos = 0;
        cs_chan_run(&c->ch[0], c->in, c->ol);
        cs_chan_run(&c->ch[1], c->in, c->orr);
    }
}
#endif

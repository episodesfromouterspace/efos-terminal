/* EFOS effects: track effect slots, the shared feedback loop and the master section.
 * Included once by efs_core.c. No allocation: every buffer is static. */
#ifndef EFS_FX_H
#define EFS_FX_H
#include "efs_math.h"
#include "efs_clouds.h"

#define FX_BUF 65536            /* per slot, power of two: ~1.4 s at 48 kHz */
#define FX_MASK (FX_BUF - 1)
#define FB_BUF 32768
#define DL_BUF 131072           /* master delay, ~2.7 s at 48 kHz */

enum { FX_FILTER, FX_DRIVE, FX_CRUSH, FX_RING, FX_RESO, FX_DELAY, FX_GRAIN, FX_OFF, FX_SPRING,   /* FX_OFF: the slot passes the sound through */
       /* GRID FX LIBRARY (Lef 20 nov): Airwindows (efs_aw.h), then PHASER and FLANGER from the send code, WIDE and ENSMBL (stereo, own code) */
       FX_MAXIM, FX_DENSE, FX_TUBE, FX_SPIRAL, FX_FOLD, FX_TAPE, FX_PRESS, FX_HUGE, FX_PHASER, FX_FLANGER, FX_WIDE, FX_ENSMBL, FX_TANK, FX_OTT, FX_NEBULA, FX_ECHO, FX_VOCODER, FX_AUTOTUNE, FX_BBD, FX_FREAK, FX_TYPES };   /* VOCODER, AUTOTUNE (Lef 3 dec, efs_vt.h) */   /* FX_ECHO = TP.DLY (Lef 24 nov): a tape delay on the clock, the send TAPE's loop */   /* FX_NEBULA (Lef 24 nov): the Clouds of GRAIN with the NEBULA engine's ALGO */
#define FX_STEREO(t) ((t) == FX_GRAIN || (t) == FX_NEBULA || (t) == FX_SPRING || (t) == FX_PHASER || (t) == FX_FLANGER || (t) == FX_WIDE || (t) == FX_ENSMBL)   /* these make width (side) */
#define GR_FREEZE 0.97f         /* GRAIN: FEEDBACK above this is FREEZE */

/* ---------- state-variable filter (Cytomic / Simper) ---------- */
typedef struct { float ic1, ic2, a1, a2, a3, k; } Svf;

static inline void svf_set(Svf *f, float hz, float reso, float rate) {
    float g = efs_tanpi(efs_clamp(hz, 10.f, rate * 0.45f) / rate);
    f->k = 2.f - 1.96f * efs_clamp(reso, 0.f, 1.f);
    f->a1 = 1.f / (1.f + g * (g + f->k));
    f->a2 = g * f->a1;
    f->a3 = g * f->a2;
}
/* returns low-pass; band and high via pointers (may be 0) */
static inline float svf_tick(Svf *f, float x, float *bp, float *hp) {
    float v3 = x - f->ic2;
    float v1 = f->a1 * f->ic1 + f->a2 * v3;
    float v2 = f->ic2 + f->a2 * f->ic1 + f->a3 * v3;
    f->ic1 = 2.f * v1 - f->ic1;
    f->ic2 = 2.f * v2 - f->ic2;
    if (bp) *bp = v1;
    if (hp) *hp = x - f->k * v1 - v2;
    return v2;
}

static inline float onepole(float *z, float x, float c) { *z += c * (x - *z); return *z; }
static inline float onepole_c(float hz, float rate) { return 1.f - efs_exp(-6.2831853f * hz / rate); }

/* linear-interpolated read, d samples back from write index w */
static inline float buf_read(const float *b, int w, float d, int mask) {
    int i = (int)d; float f = d - (float)i;
    float a = b[(w - i) & mask], c = b[(w - i - 1) & mask];
    return a + (c - a) * f;
}
#include "efs_spring.h"
#include "efs_tank.h"
#include "efs_aw.h"

/* ---------- OTT: three-band upward + downward compressor (Lef 22 nov) ----------
 * After TinyHouse's processCompMulti (BSD-3, (c) 2026 Mathew Taylor; its own code, not one of its Vital ports): Linkwitz-Riley
 * crossovers at 120 Hz and 2.4 kHz (the low crossover's phase on the high band, so the bands sum flat), per band an rms detector (20 ms),
 * a downward soft-knee curve above the threshold and an upward one below a floor 11 dB under it, capped at +12 dB, smoothed in dB.
 * Mono here; DEPTH sets threshold, ratio and make-up together, TIME the attack and release, UP the upward part. */
typedef struct { float b0, b1, b2, a1, a2, z1, z2; } MbBq;
typedef struct { MbBq lp2[2], hp2[2], lp1[2], hp1[2], aplp[2], aphp[2]; float ms[3], g[3], thr, slope, up, att, rel, det, mk; } Ott;
static void mb_set(MbBq *q, int hp, float fc, float rate) {
    float w = fc / rate, cs = efs_sin2pi(w + 0.25f), al = efs_sin2pi(w) / (2.f * 0.70710678f), a0 = 1.f + al;
    if (!hp) { q->b0 = (1.f - cs) * 0.5f / a0; q->b1 = (1.f - cs) / a0; } else { q->b0 = (1.f + cs) * 0.5f / a0; q->b1 = -(1.f + cs) / a0; }
    q->b2 = q->b0; q->a1 = -2.f * cs / a0; q->a2 = (1.f - al) / a0;
}
static inline float mb_tick(MbBq *q, float x) { float y = q->b0 * x + q->z1; q->z1 = q->b1 * x - q->a1 * y + q->z2; q->z2 = q->b2 * x - q->a2 * y; return y; }
static inline float ott_knee(float over, float slope, float knee) {
    if (over <= -0.5f * knee) return 0.f;
    if (over >= 0.5f * knee) return slope * over;
    float k = over + 0.5f * knee; return slope * k * k / (2.f * knee);
}
static void ott_set(Ott *o, float depth, float time, float up, float rate) {
    for (int i = 0; i < 2; i++) {
        mb_set(&o->lp2[i], 0, 2400.f, rate); mb_set(&o->hp2[i], 1, 2400.f, rate);
        mb_set(&o->lp1[i], 0, 120.f, rate);  mb_set(&o->hp1[i], 1, 120.f, rate);
        mb_set(&o->aplp[i], 0, 120.f, rate); mb_set(&o->aphp[i], 1, 120.f, rate);
    }
    float ratio = 1.f + 40.f * depth * depth;                       /* DEPTH: 1:1 .. 41:1 down */
    o->thr = -6.f - 30.f * depth; o->slope = 1.f - 1.f / ratio; o->up = up * (0.3f + 0.7f * depth);
    float ts = efs_exp2((time - 0.5f) * 6.f);                          /* TIME: 1/8 .. 8 x */
    o->att = efs_exp(-1.f / (0.003f * ts * rate)); o->rel = efs_exp(-1.f / (0.120f * ts * rate));
    o->det = 1.f - efs_exp(-1.f / (0.020f * rate));
    o->mk = efs_exp2(depth * 9.f / 6.0206f);                           /* up to +9 dB make-up */
}
static inline float ott_tick(Ott *o, float x) {
    float lo2 = mb_tick(&o->lp2[1], mb_tick(&o->lp2[0], x)), hi = mb_tick(&o->hp2[1], mb_tick(&o->hp2[0], x)), b[3], out = 0.f;
    b[0] = mb_tick(&o->lp1[1], mb_tick(&o->lp1[0], lo2)); b[1] = mb_tick(&o->hp1[1], mb_tick(&o->hp1[0], lo2));
    b[2] = mb_tick(&o->aplp[1], mb_tick(&o->aplp[0], hi)) + mb_tick(&o->aphp[1], mb_tick(&o->aphp[0], hi));
    for (int k = 0; k < 3; k++) {
        o->ms[k] += (b[k] * b[k] - o->ms[k]) * o->det;
        float xdb = 3.0103f * efs_log2(o->ms[k] + 1e-18f);
        float u = o->up * ott_knee((o->thr - 11.f) - xdb, 1.f, 12.f); if (u > 12.f) u = 12.f;
        float tg = u - ott_knee(xdb - o->thr, o->slope, 12.f);
        o->g[k] = tg + (tg < o->g[k] ? o->att : o->rel) * (o->g[k] - tg);
        if (!(o->g[k] > -96.f && o->g[k] < 24.f)) o->g[k] = 0.f;
        out += b[k] * efs_exp2(o->g[k] * 0.16609640f);
    }
    return out * o->mk;
}

#include "efs_vt.h"

/* ---------- one track effect slot ---------- */
typedef struct {
    int   type, w;
    float a, b, c, d;           /* the slot's four knobs, 0..1 */
    Svf   f;
    float mix, gain, fold, z1, z2, hold, cnt, ph, phinc, len, fbk, tc;
    int   bits_on;
    float levels;
    uint32_t rng;
    float *buf;
    /* GRAIN: Clouds (efs_clouds.h) on the slot buffer; TEXTURE, REVERB, POSITION and FEEDBACK come from the Shift knobs */
    Clouds *cl;
    struct ClModes *mx;                  /* NEBULA: STRETCH, LOOPING DELAY, SPECTRAL (0 = GRAIN, granular only) */
    float tex, rev, pos, frz, side, grate;
    float eqg, eqa;                      /* DRIVE: bell EQ gain knob (0.5 = 0 dB) and its A - 1; CRUSH: eqg = JITTER */
    int   cl_ok, blen;                   /* blen: the buffer length (0 = FX_BUF) */
    Spring *sp; int sp_ok;               /* SPRING: SIZE, DECAY, TONE, MIX (a send: DRIVE instead of MIX) */
    int   tail, tq;                      /* slot turned OFF: DELAY, RESO, GRAIN and SPRING ring out without input; tq = quiet samples */
    AwState *aw;                         /* the Airwindows effects */
    Ott ott;                             /* OTT */
    float depth, center, mdel, width, apl[6], apr[6], fl, fr, zr, rate;   /* PHASER FLANGER WIDE ENSMBL (stereo, on the two halves of buf) */
    Svf   f2; float wph2, winc2, ewow, esat, ehp;
    Vt   *vt;                            /* VOCODER, AUTOTUNE */   /* ECHO: high-pass of FILTER, the fast flutter, WOW, SAT, the loop's low cut */
} Fx;
static inline float fx_ap1(float *z, float x, float a) { float y = a * x + *z; *z = x - a * y; return y; }   /* first-order allpass, as the send PHASER */
#define FX_HALF (FX_BUF / 2)
#define FX_HMASK (FX_HALF - 1)
/* a new library effect starts clean */
static void fx_aw_reset(Fx *x) {
    char *p = (char *)x->aw; for (unsigned i = 0; i < sizeof(AwState); i++) p[i] = 0;
    if (x->type == FX_PRESS) aw_press_init(&x->aw->press);
    if (x->type == FX_TAPE) aw_tape_init(&x->aw->tape, x->rng);
    if (x->type == FX_HUGE) aw_huge_init(&x->aw->huge);
    if (x->type == FX_SPIRAL) x->aw->spiral.flip = 1;
    for (int i = 0; i < 6; i++) x->apl[i] = x->apr[i] = 0.f;
    x->fl = x->fr = x->zr = 0.f;
    if ((x->type == FX_VOCODER || x->type == FX_AUTOTUNE) && x->vt) vt_reset(x->vt);
    if (x->type == FX_OTT) { char *q = (char *)&x->ott; for (unsigned i = 0; i < sizeof(Ott); i++) q[i] = 0; }
}

static const float DELAY_STEPS[8] = { 0.5f, 1.f, 1.5f, 2.f, 3.f, 4.f, 6.f, 8.f };  /* in 16ths */

/* GRAIN PITCH (EFOS): left half -12..+12 semitones (middle of it = 0), right half = random pitch per grain, 0 up to +-12 semitones */
static void grain_pitch(Clouds *c, float v) {
    const float h = 64.f / 127.f;
    if (v <= h) { c->pitch = -12.f + 24.f * v / h; c->prnd = 0.f; }
    else { c->pitch = 0.f; c->prnd = 12.f * (v - h) / (1.f - h); }
}

static void fx_update(Fx *x, float rate, float step_s) {
    switch (x->type) {
    case FX_FILTER:
        svf_set(&x->f, 20.f * efs_exp2(x->a * 9.97f), x->b, rate);
        x->mix = x->d;
        break;
    case FX_DRIVE:
        x->gain = efs_exp2(x->a * 5.6f);                     /* 1..50 */
        x->fold = x->b;
        svf_set(&x->f, 60.f * efs_exp2(x->c * 7.64f), 0.663f, rate);   /* bell EQ after the drive: 60 Hz..12 kHz, Q about 1.4 */
        x->eqa = efs_exp2((x->eqg - 0.5f) * 24.f * 0.1661f) - 1.f;    /* -12..+12 dB */
        x->mix = x->d;                                       /* MIX on the slot's last knob (Lef 15 nov) */
        break;
    case FX_CRUSH:
        /* knobs FILTER BITS RATE (Lef 15 nov): FILTER sits first on the knobs but works after the crush */
        x->levels = efs_exp2(1.f + (1.f - x->b) * 15.f);     /* 2^16..2 levels */
        x->len = efs_exp2(x->c * 6.f);                       /* hold 1..64 samples */
        if (x->a < 0.47f) { x->bits_on = 1; svf_set(&x->f, 20000.f * efs_exp2(-(0.47f - x->a) / 0.47f * 7.6f), 0.35f, rate); }   /* low-pass < open > high-pass */
        else if (x->a > 0.53f) { x->bits_on = 2; svf_set(&x->f, 20.f * efs_exp2((x->a - 0.53f) / 0.47f * 8.6f), 0.35f, rate); }
        else x->bits_on = 0;
        x->mix = x->d;                                       /* no MIX knob: the page sends it full, only MIX.1 / MIX.2 modulation moves it (Lef 15 nov) */
        break;
    case FX_RING:
        x->phinc = 1.f * efs_exp2(x->a * 12.3f) / rate;      /* 1 Hz..5 kHz */
        x->mix = x->d;
        break;
    case FX_RESO: {
        float hz = 30.f * efs_exp2(x->a * 7.f);              /* 30 Hz..3.8 kHz */
        x->len = rate / hz;
        x->fbk = 0.5f + 0.495f * x->b;
        x->tc = onepole_c(500.f * efs_exp2(x->c * 5.f), rate);
        x->mix = x->d;
        break; }
    case FX_DELAY: {
        int i = (int)(x->a * 8.f); if (i > 7) i = 7;
        x->len = efs_clamp(DELAY_STEPS[i] * step_s * rate, 1.f, (float)(FX_BUF - 2));
        x->fbk = x->b * 1.1f;                                /* above 1 runs away, held by tanh */
        x->tc = onepole_c(800.f * efs_exp2(x->c * 4.5f), rate);
        x->mix = x->d;
        break; }
    case FX_GRAIN: {
        Clouds *c = x->cl;
        if (!x->cl_ok || x->grate != rate) { cl_init(c, x->buf, x->blen ? x->blen : FX_BUF, rate, x->rng); x->cl_ok = 1; x->grate = rate; }
        c->size = x->a; c->density = x->b; grain_pitch(c, x->c);
        c->dry_wet = efs_clamp(x->d * 1.05f - 0.025f, 0.f, 1.f);
        c->position = x->pos; c->texture = x->tex; c->reverb = x->rev;
        c->freeze = x->frz > GR_FREEZE;
        c->feedback = c->freeze ? 1.f : x->frz / GR_FREEZE;
        c->spread = 0.5f;
        x->mix = 1.f;                                             /* BLEND is done inside, as on the module */
        break; }
    case FX_ECHO: {   /* TIME (on the clock, 1/32 .. 1/2 bar) FDBK FILTER MIX; Shift + FDBK = WOW, Shift + FILTER = SAT. The loop of the send TAPE */
        int i = (int)(x->a * 8.f); if (i > 7) i = 7;
        x->len = efs_clamp(DELAY_STEPS[i] * step_s * rate, 2.f, (float)(FX_BUF - 400));   /* room for the wow */
        x->fbk = x->b * 1.05f;                               /* above 1 the saturation holds it: dub */
        x->ewow = x->tex * 0.5f; x->esat = x->rev; x->rate = rate;
        x->tc = onepole_c(6500.f * efs_exp2(-x->esat * 1.8f), rate);   /* each pass a little darker, more with SAT */
        x->ehp = onepole_c(80.f, rate);
        x->phinc = 0.6f / rate; x->winc2 = 6.5f / rate;
        {   float fk = x->c;                                 /* in the feedback: every repeat darker (left) or thinner (right), open in the middle */
            svf_set(&x->f, fk < 0.47f ? 20000.f * efs_exp2(-(0.47f - fk) / 0.47f * 7.6f) : 20000.f, 0.3f, rate);
            svf_set(&x->f2, fk > 0.53f ? 20.f * efs_exp2((fk - 0.53f) / 0.47f * 7.6f) : 20.f, 0.3f, rate); }
        x->mix = x->d;
        break; }
    case FX_BBD: {   /* TIME FDBK GRIT MIX; Shift + FDBK = LFO.D. A bucket-brigade delay (4096 stages): the clock sets both the time and the bandwidth (Lef 15 dec) */
        float T = 0.015f * efs_exp2(x->a * 5.06f);                           /* 15 ms .. 500 ms */
        x->len = efs_clamp(T * rate, 8.f, (float)(FX_BUF - 600));
        x->fbk = x->b * 1.08f;                                               /* above 1 runs away, held by the tanh in the loop */
        x->depth = x->tex; x->width = x->c;                                  /* LFO.D, GRIT */
        float fc = efs_clamp(820.f / T, 1100.f, rate * 0.42f) * (1.f - 0.35f * x->c);   /* the clock: a longer time = a slower clock = duller */
        svf_set(&x->f, fc, 0.3f, rate); svf_set(&x->f2, fc * 0.9f, 0.3f, rate);   /* anti-alias before, reconstruction after the bucket chain */
        x->center = efs_clamp(2048.f / T, 800.f, rate * 0.4f);               /* the clock's whine, half the clock rate */
        x->ehp = onepole_c(60.f, rate); x->rate = rate;
        x->phinc = 0.37f / rate; x->winc2 = x->center / rate;
        x->mix = x->d;
        break; }
    case FX_FREAK: {   /* TIME FDBK CHAOS MIX; Shift: SYNC MOD RESO. Two taps through two resonators, an internal LFO pair and a logistic-map chaos source (Lef 15 dec) */
        int i = (int)(x->a * 8.f); if (i > 7) i = 7;
        float tf = 0.025f * efs_exp2(x->a * 5.4f) * rate;                    /* free: 25 ms .. 1 s */
        float ts = DELAY_STEPS[i] * step_s * rate;                           /* synced: 1/32 .. 1/2 bar, on the clock */
        x->len = efs_clamp(x->pos >= 0.5f ? ts : tf, 8.f, (float)(FX_BUF - 1200));
        x->fbk = x->b * 1.05f;
        x->depth = x->tex; x->width = x->c;                                  /* MOD, CHAOS */
        x->center = 70.f * efs_exp2(x->rev * 6.2f);                          /* the resonators: 70 Hz .. 5 kHz, the second a fifth above */
        x->ehp = onepole_c(70.f, rate); x->rate = rate;
        x->phinc = 0.11f / rate; x->winc2 = 0.53f / rate;
        x->tc = onepole_c(7000.f, rate);
        x->mix = x->d;
        break; }
    case FX_NEBULA: {   /* POS SIZE DENS MIX; Shift: ALGO TEX REVERB FDBK (its right end = FREEZE), as the NEBULA engine */
        Clouds *c = x->cl;
        if (!x->cl_ok || x->grate != rate) { cl_init(c, x->buf, x->blen ? x->blen : FX_BUF, rate, x->rng); c->mx = x->mx; cl_modes_init(c->mx, x->rng ^ 0x2F6B1u); x->cl_ok = 1; x->grate = rate; }
        c->position = x->a; c->size = x->b; c->density = x->c; c->pitch = 0.f;
        c->dry_wet = efs_clamp(x->d * 1.05f - 0.025f, 0.f, 1.f);
        c->texture = x->tex; c->reverb = x->rev;
        c->freeze = x->frz > GR_FREEZE;
        c->feedback = c->freeze ? 1.f : x->frz / GR_FREEZE;
        c->spread = 0.5f;
        { int md = (int)(x->pos * (float)CL_MODES); c->mode = md < 0 ? 0 : md >= CL_MODES ? CL_MODES - 1 : md; }
        x->mix = 1.f;
        break; }
    case FX_SPRING:
        if (!x->sp_ok || x->sp->rate != rate) { x->sp->rng = x->rng | 1u; spring_init(x->sp, x->buf, x->blen ? x->blen : FX_BUF, rate); x->sp_ok = 1; }
        spring_set(x->sp, x->a, x->b, x->c, 0.3f);
        {   float th = 0.22f - 0.19f * x->b, f = x->frz;   /* Shift + MIX = FEEDBK; th = where the tank rings forever (measured per DECAY) */
            x->sp->fbk = th * (f < 0.75f ? SP_FBK * f / 0.75f : SP_FBK + (f - 0.75f) * 2.8f); }   /* the last quarter goes past it: fully open it oscillates */
        x->mix = x->d;
        break;
    /* GRID FX LIBRARY: knobs 1-3 = the effect's main controls, knob 4 = MIX (WIDE: none); the rest at the plugin's defaults */
    case FX_MAXIM:  aw_clip_set(&x->aw->clip, x->a, x->b, x->c, rate); x->mix = x->d; break;              /* BOOST CEIL MODE */
    case FX_DENSE:  aw_dens_set(&x->aw->dens, x->a, x->b, x->c, rate); x->mix = x->d; break;              /* DENS HPF OUT */
    case FX_TUBE:   aw_tube_set(&x->aw->tube, x->a, x->b, rate); x->mix = x->d; break;                    /* INPUT TUBE */
    case FX_SPIRAL: aw_spiral_set(&x->aw->spiral, x->a, x->b, x->c, rate); x->mix = x->d; break;          /* INPUT HPF PRES */
    case FX_FOLD:   aw_frac_set(&x->aw->frac, x->a, x->b, x->c); x->mix = x->d; break;                    /* DRIVE FRACT THRESH */
    case FX_TAPE:   aw_tape_set(&x->aw->tape, x->a, x->b, 0.5, x->c, 0.5, 0.5, 0.5, 0.5, 0.5, rate); x->mix = x->d; break;   /* INPUT TILT FLUTR */
    case FX_PRESS:  aw_press_set(&x->aw->press, x->a, x->b, x->c, 0.5, 0.5, rate); x->mix = x->d; break;  /* PRESS SPEED MEWI */
    case FX_HUGE:   aw_huge_set(&x->aw->huge, x->a, x->b, rate); x->mix = x->d; break;                    /* HUGE NASTY */
    case FX_PHASER:                                                       /* the send PHASER: RATE DEPTH FDBK, CENTER in the middle */
        x->phinc = 0.05f * efs_exp2(x->a * 7.3f) / rate; x->depth = x->b;
        x->fbk = efs_clamp(x->c * 0.85f, 0.f, 0.9f); x->center = 200.f * efs_exp2(0.5f * 4.3f); x->rate = rate; x->mix = x->d; break;
    case FX_FLANGER:                                                      /* the send FLANGER: RATE DEPTH FDBK (middle = none), DELAY in the middle */
        x->phinc = 0.02f * efs_exp2(x->a * 8.f) / rate; x->depth = x->b;
        x->fbk = efs_clamp((x->c - 0.5f) * 1.8f, -0.93f, 0.93f); x->mdel = (0.0005f + 0.5f * 0.009f) * rate; x->mix = x->d; break;
    case FX_WIDE:                                                         /* WIDTH, TIME (1..30 ms), LOW.C: below it the sound stays in the middle */
        x->width = x->a * 1.5f; x->len = (0.001f + x->b * x->b * 0.029f) * rate;
        x->tc = onepole_c(40.f * efs_exp2(x->c * 4.3f), rate); x->mix = 1.f; break;
    case FX_TANK:                                                         /* TANK (efs_tank.h): DRIVE FREQ HARM MIX; Shift: RESO GRIT ENV FDBK (Lef 22 nov) */
        tk_set(&x->aw->tank, x->a, x->pos, efs_clamp(x->pos + 0.02f, 0.f, 1.f), x->c, 0.5f, 0.3f, 0.5f, x->tex, x->frz, 0.5f, 0.f, 0.25f, 0.f, 0.f, 0.f);
        x->center = 30.f * efs_exp2(x->b * 8.6f); x->aw->tank.fbhz = x->center;   /* the feedback band sits on FREQ */
        x->depth = (x->rev - 0.5f) * 2.f;                                 /* ENV: -1 .. 1, the middle = off */
        x->rate = rate; x->mix = x->d; break;
    case FX_OTT: ott_set(&x->ott, x->a, x->b, x->c, rate); x->mix = x->d; break;   /* DEPTH TIME UP MIX */
    case FX_VOCODER: voc_update(x->vt, x->a, x->b, x->c, x->tex, rate); x->rate = rate; x->mix = x->d; break;    /* CARR FORMNT TIME MIX */
    case FX_AUTOTUNE: at_update(x->vt, x->a, x->b, x->c, rate); x->rate = rate; x->mix = x->d; break;   /* SPEED AMOUNT TRANSP MIX */
    case FX_ENSMBL:                                                       /* the send CHORUS: RATE DEPTH WIDTH, TONE open */
        x->phinc = 0.1f * efs_exp2(x->a * 4.9f) / rate; x->depth = x->b; x->width = x->c;
        x->tc = onepole_c(2000.f * efs_exp2(0.8f * 3.2f), rate); x->rate = rate; x->mix = x->d; break;
    }
}

static inline float fx_tick(Fx *x, float in_) {
    float in = x->tail ? 0.f : in_, y = in;   /* a tail gets no more input */
    switch (x->type) {
    case FX_FILTER: {
        float bp, hp, lp = svf_tick(&x->f, efs_tanh(in * 1.5f) * 0.8f, &bp, &hp);
        y = x->c < 0.34f ? lp : (x->c < 0.67f ? bp * x->f.k : hp);
        break; }
    case FX_DRIVE: {
        float s = in * x->gain;
        if (x->fold > 0.f) s = efs_sin2pi(s * (0.25f + x->fold * 1.5f)) * (1.f + x->fold);   /* sine folder */
        y = efs_tanh(s) * 0.8f;
        if (x->eqa > 0.001f || x->eqa < -0.001f) { float bp; svf_tick(&x->f, y, &bp, 0); y += x->eqa * x->f.k * bp; }
        break; }
    case FX_CRUSH:
        if ((x->cnt -= 1.f) <= 0.f) {
            x->cnt += x->len + x->eqg * rnd01(&x->rng) * x->len;   /* JITTER (SHIFT + RATE) */
            x->hold = (float)(int)(in * x->levels * 0.5f) / (x->levels * 0.5f);
        }
        y = x->hold;
        if (x->bits_on) { float hp, lp = svf_tick(&x->f, y - in, 0, &hp); y = in + (x->bits_on == 1 ? lp : hp); }   /* FILTER only on what the crush adds; the clean sound stays (Lef 15 nov) */
        break;
    case FX_RING: {
        float car = efs_sin2pi(x->ph);
        if (x->b > 0.f) car = efs_tanh(car * (1.f + x->b * 12.f));       /* sine to square */
        x->ph += x->phinc; x->ph -= (float)(int)x->ph;
        y = in * car;
        break; }
    case FX_RESO: {
        float d = buf_read(x->buf, x->w, x->len, FX_MASK);
        d = onepole(&x->z1, d, x->tc);
        float s = efs_tanh(in + d * x->fbk);
        x->buf[(++x->w) & FX_MASK] = s;
        y = d;
        break; }
    case FX_ECHO: {
        if (x->cnt < 2.f) x->cnt = x->len;
        x->cnt += (x->len - x->cnt) * 0.0002f;                    /* a new TIME glides, as tape speeding up or down */
        x->ph += x->phinc; if (x->ph >= 1.f) x->ph -= 1.f;
        x->wph2 += x->winc2; if (x->wph2 >= 1.f) x->wph2 -= 1.f;
        float m = (0.06f + x->ewow) * x->rate;                    /* always a little wow and flutter: the analog vibe (Lef 24 nov) */
        float d = buf_read(x->buf, x->w, x->cnt + 4.f + m * (0.003f * (1.f + efs_sin2pi(x->ph)) + 0.0004f * (1.f + efs_sin2pi(x->wph2))), FX_MASK);
        d = onepole(&x->z1, d, x->tc);
        {   float h; d = svf_tick(&x->f, d, 0, 0); svf_tick(&x->f2, d, 0, &h); d = h; }
        x->rng ^= x->rng << 13; x->rng ^= x->rng >> 17; x->rng ^= x->rng << 5;
        float hiss = ((float)(x->rng >> 8) * (1.f / 8388608.f) - 1.f) * 0.0006f;   /* tape hiss in the loop, about -64 dB */
        float s = in + x->fbk * d + hiss;
        s -= onepole(&x->z2, s, x->ehp);
        s = efs_tanh(s * (1.25f + x->esat * 3.f)) / (1.1f + x->esat * 1.5f);   /* always some tape compression, SAT pushes it */
        x->buf[(++x->w) & FX_MASK] = s;
        y = d;
        break; }
    case FX_BBD: {
        if (x->cnt < 2.f) x->cnt = x->len;
        x->cnt += (x->len - x->cnt) * 0.0003f;                              /* a new TIME is a new clock: it glides, the pitch bends */
        x->ph += x->phinc; if (x->ph >= 1.f) x->ph -= 1.f;
        x->rng ^= x->rng << 13; x->rng ^= x->rng >> 17; x->rng ^= x->rng << 5;
        float nz = (float)(x->rng >> 8) * (1.f / 8388608.f) - 1.f, gr = x->width;
        x->z2 += 0.0008f * (nz - x->z2);                                     /* the clock's jitter: slow noise on the time */
        float mod = 1.f + x->depth * 0.045f * efs_sin2pi(x->ph) + gr * 0.004f * x->z2 * 20.f;
        float d = buf_read(x->buf, x->w, x->cnt * mod + 3.f, FX_MASK);
        d = svf_tick(&x->f2, d, 0, 0);
        float u = svf_tick(&x->f, in, 0, 0);
        float fb = x->fbk * d; fb -= onepole(&x->z1, fb, x->ehp);            /* no DC in the loop */
        float gi = 1.f + gr * 3.f;
        float s = efs_tanh((u + fb) * gi + nz * (0.0004f + gr * 0.004f)) / (1.f + gr * 0.8f);   /* the dirt: more drive and noise with GRIT, written into the chain */
        x->buf[(++x->w) & FX_MASK] = s;
        x->wph2 += x->winc2; if (x->wph2 >= 1.f) x->wph2 -= 1.f;
        y = d + gr * 0.004f * efs_sin2pi(x->wph2);                           /* a trace of the clock */
        break; }
    case FX_FREAK: {
        if (x->cnt < 2.f) x->cnt = x->len;
        x->cnt += (x->len - x->cnt) * 0.0004f;
        x->ph += x->phinc; if (x->ph >= 1.f) x->ph -= 1.f;
        x->wph2 += x->winc2; if (x->wph2 >= 1.f) x->wph2 -= 1.f;
        if ((x->w & 2047) == 0) {                                            /* the chaos source: a logistic map, about 20 steps a second, glided */
            float m = x->hold; if (m <= 0.01f || m >= 0.99f) m = 0.41f;
            float r = 3.55f + x->width * 0.44f;                                 /* CHAOS up: from a few repeating values to full chaos */
            x->hold = r * m * (1.f - m);
        }
        float ch = (x->hold - 0.5f) * 2.f;                                    /* -1 .. +1 */
        x->fl += (ch - x->fl) * 0.0009f;                                     /* glide between the map's values */
        float l1 = efs_sin2pi(x->ph), l2 = efs_sin2pi(x->wph2), md = x->depth, cz = x->width;
        if ((x->w & 31) == 0) {                                              /* the resonators follow the modulation, every 32 samples */
            float f0 = x->center * efs_exp2((l2 * 0.5f * md + x->fl * cz * 1.2f) );
            svf_set(&x->f, efs_clamp(f0, 40.f, x->rate * 0.4f), 0.93f, x->rate);
            svf_set(&x->f2, efs_clamp(f0 * 1.5f, 40.f, x->rate * 0.4f), 0.9f, x->rate);
        }
        float tm = 1.f + md * 0.02f * l1 + cz * 0.12f * x->fl;               /* tap A */
        float da = buf_read(x->buf, x->w, x->cnt * tm + 3.f, FX_MASK);
        float tb = 0.61803f + md * 0.015f * l2 - cz * 0.1f * x->fl;   /* tap B: a golden-ratio away */
        float db = buf_read(x->buf, x->w, x->cnt * tb + 3.f, FX_MASK);
        float bp1, bp2; svf_tick(&x->f, (da + db * 0.5f) * 0.5f, &bp1, 0); svf_tick(&x->f2, (da * 0.5f + db) * 0.5f, &bp2, 0);
        float res = (bp1 * 0.6f + bp2 * 0.4f) * x->f.k;                      /* peak gain 1: the resonators ring the repeats */
        float lo = onepole(&x->z1, da * 0.7f + db * 0.3f, x->tc);
        float loop = lo * 0.8f + res * 1.2f;
        loop -= onepole(&x->z2, loop, x->ehp);
        x->buf[(++x->w) & FX_MASK] = efs_tanh(in + x->fbk * loop);
        y = da * 0.9f + db * 0.6f + res * 1.2f * (0.4f + md);
        break; }
    case FX_DELAY: {
        float d = buf_read(x->buf, x->w, x->len, FX_MASK);
        float t = onepole(&x->z1, d, x->tc);
        t -= onepole(&x->z2, t, 0.003f);                     /* keep the loop free of DC */
        x->buf[(++x->w) & FX_MASK] = efs_tanh(in + t * x->fbk);
        y = d;
        break; }
    case FX_GRAIN: case FX_NEBULA: {
        float l, r;
        cl_tick(x->cl, in, &l, &r);
        y = (l + r) * 0.5f; x->side = (l - r) * 0.5f;             /* the width joins after the pan */
        break; }
    case FX_SPRING: {
        float l, r;
        spring_tick(x->sp, in, &l, &r);
        y = in + l; x->side = (l - r) * 0.5f * x->mix;
        break; }
    case FX_MAXIM:  y = (float)aw_clip_tick(&x->aw->clip, in); break;
    case FX_DENSE:  y = (float)aw_dens_tick(&x->aw->dens, in); break;
    case FX_TUBE:   y = (float)aw_tube_tick(&x->aw->tube, in); break;
    case FX_SPIRAL: y = (float)aw_spiral_tick(&x->aw->spiral, in); break;
    case FX_FOLD:   y = (float)aw_frac_tick(&x->aw->frac, in); break;
    case FX_TAPE:   y = (float)aw_tape_tick(&x->aw->tape, in); break;
    case FX_PRESS:  y = (float)aw_press_tick(&x->aw->press, in); break;
    case FX_HUGE:   y = (float)aw_huge_tick(&x->aw->huge, in); break;
    case FX_PHASER: {
        x->ph += x->phinc; if (x->ph >= 1.f) x->ph -= 1.f;
        float lfl = efs_sin2pi(x->ph), lfr = efs_sin2pi(x->ph + 0.25f), sp = x->depth * 2.f;
        float fcl = efs_clamp(x->center * efs_exp2(lfl * sp), 30.f, x->rate * 0.4f), fcr = efs_clamp(x->center * efs_exp2(lfr * sp), 30.f, x->rate * 0.4f);
        float tl = efs_tanpi(fcl / x->rate), tr = efs_tanpi(fcr / x->rate);
        float al = (tl - 1.f) / (tl + 1.f), ar = (tr - 1.f) / (tr + 1.f);
        float xl = in + x->fbk * x->fl, xr = in + x->fbk * x->fr;
        for (int i = 0; i < 6; i++) { xl = fx_ap1(&x->apl[i], xl, al); xr = fx_ap1(&x->apr[i], xr, ar); }
        x->fl = xl; x->fr = xr;
        float l = 0.5f * (in + xl), r = 0.5f * (in + xr);
        y = (l + r) * 0.5f; x->side = (l - r) * 0.5f * x->mix;
        break; }
    case FX_FLANGER: {
        float *bl = x->buf, *br = x->buf + FX_HALF;
        x->ph += x->phinc; if (x->ph >= 1.f) x->ph -= 1.f;
        float ul = 0.5f + 0.5f * efs_sin2pi(x->ph), ur = 0.5f + 0.5f * efs_sin2pi(x->ph + 0.25f);
        float dl = 1.f + x->mdel * (1.f - x->depth * 0.9f * ul), dr = 1.f + x->mdel * (1.f - x->depth * 0.9f * ur);
        float yl = buf_read(bl, x->w, dl, FX_HMASK), yr = buf_read(br, x->w, dr, FX_HMASK);
        x->w++;
        bl[x->w & FX_HMASK] = efs_tanh(in + x->fbk * yl); br[x->w & FX_HMASK] = efs_tanh(in + x->fbk * yr);
        float l = 0.5f * (in + yl), r = 0.5f * (in + yr);
        y = (l + r) * 0.5f; x->side = (l - r) * 0.5f * x->mix;
        break; }
    case FX_WIDE: {                         /* mid = the sound as it is, side = a short delayed copy above LOW.C (a Haas widener) */
        float d = buf_read(x->buf, x->w, x->len, FX_MASK);
        x->buf[(++x->w) & FX_MASK] = in;
        float hp = d - onepole(&x->z1, d, x->tc);
        y = in; x->side = hp * x->width;
        break; }
    case FX_OTT: y = ott_tick(&x->ott, in); break;
    case FX_VOCODER: y = voc_tick(x->vt, &x->rng, in, x->rate > 0.f ? x->rate : 48000.f); break;
    case FX_AUTOTUNE: y = at_tick(x->vt, x->buf, &x->w, in, x->rate > 0.f ? x->rate : 48000.f); break;
    case FX_TANK: { TankCore *k = &x->aw->tank;   /* ENV: the envelope follower moves both filters up to 4 octaves up (right) or down (left) */
        y = tk_tick(k, in, x->center * efs_exp2(efs_clamp(k->env * 6.f, 0.f, 1.f) * 4.f * x->depth), 0.f, 1.f / x->rate); break; }
    case FX_ENSMBL: {
        float *bl = x->buf;
        x->ph += x->phinc; if (x->ph >= 1.f) x->ph -= 1.f;
        float base = 0.012f * x->rate, sw = x->depth * 0.006f * x->rate, t[3];
        for (int k = 0; k < 3; k++)
            t[k] = buf_read(bl, x->w, base * (1.f + 0.35f * (float)k) + sw * (0.5f + 0.5f * efs_sin2pi(x->ph + (float)k * 0.3333f)), FX_MASK);
        bl[(++x->w) & FX_MASK] = in;
        float nw = 1.f - x->width;
        float cl = t[0] + 0.5f * t[1] + nw * t[2], cr = t[2] + 0.5f * t[1] + nw * t[0];
        float l = onepole(&x->z1, cl, x->tc) * 0.55f, r = onepole(&x->zr, cr, x->tc) * 0.55f;
        y = (l + r) * 0.5f; x->side = (l - r) * 0.5f * x->mix;
        break; }
    }
    float o = in + (y - in) * x->mix;
    if (!x->tail) return o;
    if (o < 1e-5f && o > -1e-5f) { if (++x->tq > 24000) { x->tail = 0; x->type = FX_OFF; x->side = 0.f; } } else x->tq = 0;   /* rung out: the slot is OFF */
    return in_ + o;
}

/* ---------- shared feedback loop (analog behaviour modelled) ---------- */
typedef struct {
    float buf[FB_BUF];
    int   w;
    float amount, tone, drive, time, drift, limit, ret;
    float lpz, hpz, dcz, lpc, hpc, len, wob, wob_t, gain;
    uint32_t rng;
} Loop;

/* ---------- master: filter, ping-pong delay, OTT ---------- */
typedef struct {
    Svf   f, f2; int fmode;
    float dl[DL_BUF], dr[DL_BUF]; int dw; float dlen, dsend, dz1, dz2;
    float bz1, bz2, env[3], ott;
} Master;

/* ---------- shared plate reverb (after Dattorro 1997) ----------
 * Mono in, stereo out. Delay lengths are given at 29761 Hz and scaled by sample rate and SIZE. */
#define RV_LINE 16384
#define RV_MASK (RV_LINE - 1)
#define RV_PRE 131072                       /* pre-delay up to 4 sixteenths at 40 BPM */
enum { RV_D1, RV_D2, RV_D3, RV_D4,          /* input diffusers */
       RV_AM, RV_A1, RV_AP, RV_A2,          /* tank half A: modulated allpass, delay, allpass, delay */
       RV_BM, RV_B1, RV_BP, RV_B2,          /* tank half B */
       RV_LINES };
static const float RV_LEN[RV_LINES] = { 142, 107, 379, 277, 672, 4453, 1800, 3720, 908, 4217, 2656, 3163 };

typedef struct {
    float line[RV_LINES][RV_LINE];
    float pre[RV_PRE];
    int   w, pw;
    float k, k_t;                          /* length scale (smoothed) and its target */
    float plen, bw, damp, decay, dd2, exc, ph, phinc, ret, in_gain;
    float bwz, daz, dbz, fa, fb;           /* filter states and the tank's crossed outputs */
    float tlc, thc, tl1, tl2, th1, th2;    /* TONE on the input only: 12 dB low-pass or high-pass (coefficient 0 = off) */
    /* SHIMMER: the pitch shifter of MI Clouds (pitch_shifter.h, MIT: two taps on a delay line, crossfaded
       by a triangle) an octave up on the tank's output, fed back into the input. shim 0 = plain PLATE */
    float shim, sph, ssize, sbuf[4096]; int sw;
} Plate;

/* read line i, d samples back */
static inline float rv_rd(Plate *p, int i, float d) { return buf_read(p->line[i], p->w, d, RV_MASK); }
static inline void  rv_wr(Plate *p, int i, float x) { p->line[i][p->w & RV_MASK] = x; }
/* allpass on line i: delay d, gain gn */
static inline float rv_ap(Plate *p, int i, float x, float d, float gn) {
    float z = rv_rd(p, i, d), v = x - gn * z;
    rv_wr(p, i, v);
    return z + gn * v;
}

static inline void plate_tick(Plate *p, float in, float *L, float *R) {
    p->k += (p->k_t - p->k) * 0.0005f;                           /* SIZE glides instead of clicking */
    float k = p->k;
    p->pre[p->pw & (RV_PRE - 1)] = in * p->in_gain;
    float x = p->plen < 1.f ? in * p->in_gain : buf_read(p->pre, p->pw, p->plen, RV_PRE - 1);
    p->pw++;
    if (p->shim > 0.f) {                                          /* Clouds PitchShifter::Process, ratio 2 */
        p->sph += (1.f - 2.f) / p->ssize;
        if (p->sph >= 1.f) p->sph -= 1.f;
        if (p->sph <= 0.f) p->sph += 1.f;
        float tri = 2.f * (p->sph >= 0.5f ? 1.f - p->sph : p->sph), ph = p->sph * p->ssize, hf = ph + p->ssize * 0.5f;
        if (hf >= p->ssize) hf -= p->ssize;
        p->sbuf[p->sw & 4095] = 0.5f * (p->fa + p->fb);
        float y = buf_read(p->sbuf, p->sw, ph, 4095) * tri + buf_read(p->sbuf, p->sw, hf, 4095) * (1.f - tri);
        p->sw++;
        x += p->shim * efs_tanh(y);
    }
    if (p->tlc > 0.f) { onepole(&p->tl1, x, p->tlc); x = onepole(&p->tl2, p->tl1, p->tlc); }
    if (p->thc > 0.f) { onepole(&p->th1, x, p->thc); x -= p->th1; onepole(&p->th2, x, p->thc); x -= p->th2; }
    x = onepole(&p->bwz, x, p->bw);
    x = rv_ap(p, RV_D1, x, RV_LEN[RV_D1] * k, 0.75f);
    x = rv_ap(p, RV_D2, x, RV_LEN[RV_D2] * k, 0.75f);
    x = rv_ap(p, RV_D3, x, RV_LEN[RV_D3] * k, 0.625f);
    x = rv_ap(p, RV_D4, x, RV_LEN[RV_D4] * k, 0.625f);
    p->ph += p->phinc; if (p->ph >= 1.f) p->ph -= 1.f;
    float ma = p->exc * efs_sin2pi(p->ph), mb = p->exc * efs_sin2pi(p->ph + 0.25f);
    /* half A, fed by the end of half B */
    float a = rv_ap(p, RV_AM, x + p->decay * p->fb, RV_LEN[RV_AM] * k + ma, -0.7f);
    rv_wr(p, RV_A1, a);
    a = rv_rd(p, RV_A1, RV_LEN[RV_A1] * k);
    a = onepole(&p->daz, a, 1.f - p->damp) * p->decay;
    a = rv_ap(p, RV_AP, a, RV_LEN[RV_AP] * k, p->dd2);
    rv_wr(p, RV_A2, a);
    /* half B, fed by the end of half A */
    float b = rv_ap(p, RV_BM, x + p->decay * p->fa, RV_LEN[RV_BM] * k + mb, -0.7f);
    rv_wr(p, RV_B1, b);
    b = rv_rd(p, RV_B1, RV_LEN[RV_B1] * k);
    b = onepole(&p->dbz, b, 1.f - p->damp) * p->decay;
    b = rv_ap(p, RV_BP, b, RV_LEN[RV_BP] * k, p->dd2);
    rv_wr(p, RV_B2, b);
    p->fa = rv_rd(p, RV_A2, RV_LEN[RV_A2] * k);
    p->fb = rv_rd(p, RV_B2, RV_LEN[RV_B2] * k);
    /* output taps */
    float l = rv_rd(p, RV_B1, 266 * k) + rv_rd(p, RV_B1, 2974 * k) - rv_rd(p, RV_BP, 1913 * k) + rv_rd(p, RV_B2, 1996 * k)
            - rv_rd(p, RV_A1, 1990 * k) - rv_rd(p, RV_AP, 187 * k) - rv_rd(p, RV_A2, 1066 * k);
    float r = rv_rd(p, RV_A1, 353 * k) + rv_rd(p, RV_A1, 3627 * k) - rv_rd(p, RV_AP, 1228 * k) + rv_rd(p, RV_A2, 2673 * k)
            - rv_rd(p, RV_B1, 2111 * k) - rv_rd(p, RV_BP, 335 * k) - rv_rd(p, RV_B2, 121 * k);
    p->w++;
    *L = l * 0.6f * p->ret; *R = r * 0.6f * p->ret;
}

#endif

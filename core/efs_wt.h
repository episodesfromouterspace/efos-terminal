/* WAVETABLE (SYNTH) and WAVETABLE DRUM (DRUMS), own code (Lef 20 nov).
 *
 * Tables: frames of 2048 samples (the Serum size). Slots 0..3 hold four built-in tables made at start
 * (SIN>SAW, PWM, SYNC, FORMNT), so there is always sound; slots 4.. hold tables the Move's UI reads from the
 * Wavetables folder and sends here (efs_wt_load_*). Every frame is kept twice: the samples (DC removed) and
 * their running integral (trapezoids). A layer reads the integral at its last and its current phase and
 * divides by the distance: the mean of the wave over that stretch, a box filter as wide as the step, so high
 * notes alias far less (the integrated-wavetable trick, as in Mutable Instruments Plaits). Very small steps
 * (low notes, FM through zero) read the samples directly. Everything runs at 2x the sample rate and is
 * filtered back down (two biquads).
 *
 * WAVETABLE: two layers A and B, each its own table and POS, together a complex oscillator: B frequency-
 * modulates A through zero (FM), ring modulation (RING), B moves A's POS (POS.M), each layer feeds back on its
 * own phase (FB.A, FB.B) and the two cross-feed each other's phase (X.FB); MIX.B = A < > B.
 * WAVETABLE DRUM: one-shot per hit. A = the transient (a short burst of its own), B = the body (the track's
 * envelope); a fast scan runs through the table from POS to the last frame over SCAN, the pitch falls with
 * ENV.P (DEC.P = how fast); X.MOD = a cross-modulation burst only in the attack. UNISON as on WAVETABLE, no long feedback.
 * No allocation: static pools. */
#ifndef EFS_WT_H
#define EFS_WT_H

#define WAVE_ENGINE 17
#define WDRUM_ENGINE 18
#define WTF_N 2048                                   /* samples per frame */
#define WT_MAXF 256                                 /* frames per table at most */
#define WT_BUILTIN 4
#define WT_BF 32                                    /* frames per built-in table */
#define WT_SLOTS 20                                 /* 4 built-in + 16 loaded */
#define WT_POOLF 1024                               /* frames for loaded tables, shared (12 MB) */
#define WT_BUF (WT_SLOTS - 1)                       /* the last slot = BUFFER: the newest recording (Sample button, REC, OVERDUB) */
#define WT_BUFOFF (WT_POOLF + WT_BUILTIN * WT_BF)   /* its own 256 frames after the built-ins */

static int16_t wt_x16[WT_BUFOFF + WT_MAXF][WTF_N];   /* the samples, DC removed */
static float   wt_int[WT_BUFOFF + WT_MAXF][WTF_N];   /* their integral at each sample */
typedef struct { int off, frames; } WtSlot;          /* first frame in the pool, frames (0 = empty) */
static WtSlot wt_slot[WT_SLOTS];
static int wt_ld_slot = -1, wt_ld_off, wt_ld_frames, wt_ld_done;   /* a load in progress */

/* a frame is complete: remove its DC, then its integral (trapezoids, so the integral is periodic: I[N] = I[0] = 0) */
static void wt_finish_frame(int fr, const float *x) {
    float mean = 0.f; for (int i = 0; i < WTF_N; i++) mean += x[i]; mean *= 1.f / WTF_N;
    float peak = 1e-6f; for (int i = 0; i < WTF_N; i++) { float a = x[i] - mean; if (a < 0.f) a = -a; if (a > peak) peak = a; }
    float g = peak > 1.f ? 1.f / peak : 1.f;                     /* never more than full scale */
    float acc = 0.f;
    for (int i = 0; i < WTF_N; i++) {
        float v = (x[i] - mean) * g;
        wt_x16[fr][i] = (int16_t)efs_clamp(v * 32767.f, -32767.f, 32767.f);
        wt_int[fr][i] = acc;
        float nx = (x[(i + 1) & (WTF_N - 1)] - mean) * g;
        acc += 0.5f * (v + nx);
    }
}

/* the built-in tables (slots 0..3), each 32 frames */
static void wt_builtin(void) {
    static float x[WTF_N];
    for (int b = 0; b < WT_BUILTIN; b++) {
        int off = WT_POOLF + b * WT_BF;
        for (int f = 0; f < WT_BF; f++) {
            float u = (float)f / (WT_BF - 1);
            for (int i = 0; i < WTF_N; i++) {
                float p = (float)i / WTF_N, y;
                if (b == 0) { float saw = 1.f - 2.f * p; y = efs_sin2pi(p) * (1.f - u) + saw * u; }               /* SIN>SAW */
                else if (b == 1) { float w = 0.5f - 0.46f * u; y = p < w ? 1.f : -1.f; }                          /* PWM: 50 % .. 4 % */
                else if (b == 2) { float r = 1.f + u * 7.f, q = p * r; q -= (float)(int)q; y = 1.f - 2.f * q; }   /* SYNC: a saw synced at 1..8x */
                else { float r = 1.f + u * 11.f; y = efs_sin2pi(p * r) * (1.f - p) * (1.f - p) * 1.4f; }          /* FORMNT: a decaying burst at 1..12x */
                x[i] = y;
            }
            wt_finish_frame(off + f, x);
        }
        wt_slot[b].off = off; wt_slot[b].frames = WT_BF;
    }
}

/* ---------- loading from the UI: frames into the pool, then the slot points at them ---------- */
void efs_wt_load_begin(int slot, int frames, int off) {
    if (slot < WT_BUILTIN || slot >= WT_BUF || frames < 1 || frames > WT_MAXF || off < 0 || off + frames > WT_POOLF) { wt_ld_slot = -1; return; }
    wt_slot[slot].frames = 0;                          /* silent until it is complete */
    wt_ld_slot = slot; wt_ld_off = off; wt_ld_frames = frames; wt_ld_done = 0;
}
/* n samples from sample index pos (of the whole table); a frame is finished when its last sample arrives */
void efs_wt_load_data(int pos, const int16_t *s, int n) {
    static float fx[WTF_N];
    if (wt_ld_slot < 0) return;
    for (int i = 0; i < n; i++) {
        int k = pos + i, fr = k / WTF_N, j = k % WTF_N;
        if (fr >= wt_ld_frames) break;
        wt_x16[wt_ld_off + fr][j] = s[i];
        if (j == WTF_N - 1) {
            for (int q = 0; q < WTF_N; q++) fx[q] = wt_x16[wt_ld_off + fr][q] * (1.f / 32768.f);
            wt_finish_frame(wt_ld_off + fr, fx); wt_ld_done = fr + 1;
        }
    }
}
void efs_wt_load_end(void) {
    if (wt_ld_slot < 0) return;
    if (wt_ld_done >= wt_ld_frames) { wt_slot[wt_ld_slot].off = wt_ld_off; wt_slot[wt_ld_slot].frames = wt_ld_frames; }
    wt_ld_slot = -1;
}
void efs_wt_clear(int slot) { if (slot >= WT_BUILTIN && slot < WT_BUF) wt_slot[slot].frames = 0; }

/* BUFFER: when a new recording is there (Sample button, REC or OVERDUB on a SAMPLE track), cut it into 2048-sample frames (4 per block), then publish */
static int wt_buf_ver = -1, wt_buf_n, wt_buf_done;
static void wt_buffer_step(void) {
    static float fx[WTF_N];
    if (sm_new_ver != wt_buf_ver && sm_new_buf && sm_new_len >= WTF_N) {
        wt_buf_ver = sm_new_ver; wt_buf_n = sm_new_len / WTF_N; if (wt_buf_n > WT_MAXF) wt_buf_n = WT_MAXF; wt_buf_done = 0;
    }
    if (wt_buf_done >= wt_buf_n) return;
    for (int k = 0; k < 4 && wt_buf_done < wt_buf_n; k++, wt_buf_done++) {
        const int16_t *s = sm_new_buf + (long)wt_buf_done * WTF_N;
        for (int i = 0; i < WTF_N; i++) fx[i] = s[i] * (1.f / 32768.f);
        wt_finish_frame(WT_BUFOFF + wt_buf_done, fx);
    }
    if (wt_buf_done >= wt_buf_n) { wt_slot[WT_BUF].off = WT_BUFOFF; wt_slot[WT_BUF].frames = wt_buf_n; }
}

/* ---------- the oscillator ---------- */
/* the integral of frame fr at position u (0..WTF_N, wraps): linear inside a cell, so the integral is quadratic */
static inline float wt_I(int fr, float u) {
    int i = (int)u; float f = u - (float)i; i &= WTF_N - 1;
    float a = wt_x16[fr][i] * (1.f / 32768.f), b = wt_x16[fr][(i + 1) & (WTF_N - 1)] * (1.f / 32768.f);
    return wt_int[fr][i] + f * a + 0.5f * f * f * (b - a);
}
static inline float wt_X(int fr, float u) {
    int i = (int)u; float f = u - (float)i; i &= WTF_N - 1;
    float a = wt_x16[fr][i], b = wt_x16[fr][(i + 1) & (WTF_N - 1)];
    return (a + (b - a) * f) * (1.f / 32768.f);
}
/* one read: the slot's two frames around pos (0..1), from read phase r0 to r1 (cycles, r1 - r0 = d) */
static inline float wt_read2(int slot, float pos, float r0, float d) {
    const WtSlot *s = &wt_slot[(slot >= 0 && slot < WT_SLOTS && wt_slot[slot].frames) ? slot : 0];
    float p = efs_clamp(pos, 0.f, 1.f) * (float)(s->frames - 1);
    int f0 = (int)p; float ff = p - (float)f0; int f1 = f0 + 1 < s->frames ? f0 + 1 : f0;
    f0 += s->off; f1 += s->off;
    float r1 = r0 + d;
    r0 -= (float)(int)r0; if (r0 < 0.f) r0 += 1.f;
    float u1 = r1 - (float)(int)r1; if (u1 < 0.f) u1 += 1.f;
    float D = d * (float)WTF_N, ya, yb;
    if (D > 0.25f || D < -0.25f) {                   /* the mean over the step: I periodic, so a wrap needs no care */
        float k = 1.f / D;
        ya = (wt_I(f0, u1 * WTF_N) - wt_I(f0, r0 * WTF_N)) * k;
        yb = ff > 0.f ? (wt_I(f1, u1 * WTF_N) - wt_I(f1, r0 * WTF_N)) * k : ya;
    } else { ya = wt_X(f0, u1 * WTF_N); yb = ff > 0.f ? wt_X(f1, u1 * WTF_N) : ya; }
    return ya + (yb - ya) * ff;
}

typedef struct { float b0, b1, b2, a1, a2, z1, z2; } WtBq;
static inline float wt_bq(WtBq *q, float x) { float y = q->b0 * x + q->z1; q->z1 = q->b1 * x - q->a1 * y + q->z2; q->z2 = q->b2 * x - q->a2 * y; return y; }
static void wt_bq_lp(WtBq *q, float fc, float Q, float rate) {
    float w = efs_tanpi(fc / rate), w2 = w * w, n = 1.f / (1.f + w / Q + w2);
    q->b0 = w2 * n; q->b1 = 2.f * q->b0; q->b2 = q->b0; q->a1 = 2.f * (w2 - 1.f) * n; q->a2 = (1.f - w / Q + w2) * n;
}

/* WARP (Lef 22 nov), after gin's WTOscillator (BSD-3, (c) Roland Rabien; via TinyHouse ported/wt_oscillator.h):
 * BEND = gin's bend phase distortion, FORM = gin's formant (phase x 1..5, held at the cycle's end), ASYM and FOLD = gin's
 * post-processing, SYNC = hard sync, the slave up to 36 semitones above the layer's own phase (TinyHouse's range).
 * Our own: the warped read keeps the box filter (it reads the integral between the two warped phases; both warps keep
 * the phase rising), and a sync restart inside a 2x step is read as two parts (old phase, then from 0) weighted by
 * their share of the step: the box filter of the synced wave, so no polyBLEP is needed. ASYM can reach -15 at the
 * bottom (gin's curve); above 1 it is softly held to 2 (ours, live-safe). */
typedef struct { float sr, bend, fmul, fold, asym; int warp, sync; } WtWp;
static inline float wt_dist(float ph, float bend, float fmul) {
    const float almost1 = 0.99999994f;
    if (bend != 0.f) {
        float ad = bend > 0.f ? bend : 0.f, sd = bend < 0.f ? -bend : 0.f;
        float p2 = ph * ph, p4 = p2 * p2, sub = p4 * p4;
        float q = 1.f - ph, q2 = q * q, q4 = q2 * q2, add = q4 * q4;
        float addMix = ph + (1.f - add - ph) * ad, subMix = ph + (sub - ph) * sd;
        ph = addMix + subMix - ph; if (ph > almost1) ph = almost1;
    }
    if (fmul != 1.f) { ph *= fmul; if (ph > almost1) ph = almost1; }
    return ph;
}
static inline float wt_frac(float x) { x -= (float)(int)x; if (x < 0.f) x += 1.f; return x; }
static inline float wt_wdiff(float x) { x -= (float)(int)x; if (x > 0.5f) x -= 1.f; else if (x < -0.5f) x += 1.f; return x; }
/* a read from phase r0 over d with the layer's BEND / FORM */
static inline float wt_rdw(int slot, float pos, float r0, float d, const WtWp *q) {
    if (!q->warp) return wt_read2(slot, pos, r0, d);
    float u0 = wt_frac(r0), u1 = wt_frac(r0 + d);
    float q0 = wt_dist(u0, q->bend, q->fmul), q1 = wt_dist(u1, q->bend, q->fmul), dq = q1 - q0;
    if (d > 0.f && u1 < u0) dq += 1.f; else if (d < 0.f && u1 > u0) dq -= 1.f;
    return wt_read2(slot, pos, q0, dq);
}
static inline float wt_post(float v, const WtWp *q) {
    if (q->asym > 0.f) { float m = v - 1.f; m *= m; m *= m; v += (1.f - m - v) * q->asym * q->asym; }
    if (q->fold > 0.f) {
        float f = (1.f - q->fold); f *= f; f *= f; f *= 1.5f;
        v = v - ((v > f ? v : f) - f) * 2.f - ((v < -f ? v : -f) + f) * 2.f;
    }
    float a = v < 0.f ? -v : v;
    if (a > 1.f) { float e = a - 1.f; a = 1.f + e / (1.f + e); v = v < 0.f ? -a : a; }
    return v;
}
/* one layer, one 2x step: the phase (master) moves d, the read phase = the slave (or the master) + off */
static inline float wt_lay(int slot, float pos, float *ph, float *s, float *r, float d, float off, const WtWp *q) {
    float m = *ph + d; int wrap = m >= 1.f; m = wt_frac(m); *ph = m;
    float y;
    if (!q->sync) {
        *s = m;
        float rp = m + off;
        y = wt_rdw(slot, pos, *r, wt_wdiff(rp - *r), q); *r = wt_frac(rp);
    } else {
        float ds = d * q->sr;
        if (wrap && d > 1e-9f) {                       /* the master wrapped inside this step: t = the part after the restart */
            float t = m / d; if (t > 1.f) t = 1.f;
            float y1 = wt_rdw(slot, pos, *r, (1.f - t) * ds, q), y2 = wt_rdw(slot, pos, wt_frac(off), t * ds, q);
            y = y1 + (y2 - y1) * t; *s = wt_frac(t * ds);
        } else {
            *s = wt_frac(*s + ds);
            y = wt_rdw(slot, pos, *r, wt_wdiff(*s + off - *r), q);
        }
        *r = wt_frac(*s + off);
    }
    return wt_post(y, q);
}

#define WT_UNI 4
typedef struct { float phA, phB, sA, sB, rA, rB, oA, oB; } WtV;   /* one unison voice: phases, slave phases, last read phases, last outputs */
typedef struct {
    WtV v[WT_UNI]; int nv; float uratio[WT_UNI], ugain;
    WtBq d1, d2; float drate;                         /* the 2x -> 1x filter and the rate it was set for */
    /* per block */
    int ta, tb; float posA, posB, ratioB, fm, ring, mixB, fbA, fbB, xfb, posm;
    WtWp wA, wB; float otune;
    /* DRUM: scan, transient and burst */
    float scan, scinc, tenv, tcoef, benv, bcoef, ratioA, pstart;
} Wt;
static Wt wtst[EFS_TRACKS];

static void wt_warp(WtWp *q, const float *p, int k) {   /* k = EFS_WT_SYNA or EFS_WT_SYNB */
    q->sync = p[k] > 0.002f; q->sr = efs_exp2(p[k] * 3.f);
    q->bend = (p[k + 1] - 0.5f) * 2.f; if (q->bend > -0.01f && q->bend < 0.01f) q->bend = 0.f;
    q->fmul = p[k + 2] > 0.002f ? efs_exp2(p[k + 2] * 2.321928f) : 1.f;   /* gin: e^(f * ln 5) */
    q->fold = p[k + 3]; q->asym = p[k + 4];
    q->warp = q->bend != 0.f || q->fmul != 1.f;
}

/* the knobs (EFS_WT_*), once per block */
static void wt_update(int ti, Track *t, float rate) {
    Wt *w = &wtst[ti]; const float *p = t->p;
    w->ta = (int)(p[EFS_WT_TA] * WT_SLOTS); if (w->ta >= WT_SLOTS) w->ta = WT_SLOTS - 1;
    w->tb = (int)(p[EFS_WT_TB] * WT_SLOTS); if (w->tb >= WT_SLOTS) w->tb = WT_SLOTS - 1;
    w->posA = p[EFS_WT_PA]; w->posB = p[EFS_WT_PB];
    w->ratioB = efs_exp2(((p[EFS_WT_TUNEB] - 0.5f) * 48.f + (p[EFS_WT_FINE] - 0.5f) * 2.f) / 12.f);   /* +-24 semitones, FINE +-1 */
    w->ratioA = efs_exp2((p[EFS_WT_TUNEA] - 0.5f) * 48.f / 12.f);
    w->fm = p[EFS_WT_FM] * p[EFS_WT_FM] * 4.f;        /* FM index: up to 4 (through zero) */
    w->ring = p[EFS_WT_RING]; w->mixB = p[EFS_WT_MIXB];
    w->fbA = p[EFS_WT_FBA] * p[EFS_WT_FBA] * 0.6f; w->fbB = p[EFS_WT_FBB] * p[EFS_WT_FBB] * 0.6f;
    w->xfb = p[EFS_WT_XFB] * p[EFS_WT_XFB] * 0.6f;
    w->posm = (p[EFS_WT_POSM] - 0.5f) * 2.f;           /* B moves A's POS, -1..1 */
    {   float o = p[EFS_WT_OTUNE], st = o < 0.6f ? (o - 0.6f) * 60.f : (o - 0.6f) * 60.f;   /* 36 / 0.6 = 24 / 0.4 = 60 semitones per unit */
        w->otune = efs_exp2((st + (p[EFS_WT_OFINE] - 0.5f) * 2.f) / 12.f); }
    wt_warp(&w->wA, p, EFS_WT_SYNA); wt_warp(&w->wB, p, EFS_WT_SYNB);
    {   /* UNISON: 1..4 voices spread evenly over DETUNE (up to +-1 semitone, squared), each 1/sqrt(n) */
        int nv = (int)(p[EFS_WT_UNIV] * WT_UNI); if (nv < 0) nv = 0; if (nv >= WT_UNI) nv = WT_UNI - 1; nv++;
        if (nv > w->nv) for (int i = w->nv; i < nv; i++) w->v[i] = w->v[0], w->v[i].phA = wt_frac(w->v[0].phA + 0.37f * i), w->v[i].phB = wt_frac(w->v[0].phB + 0.61f * i);
        w->nv = nv;
        float det = p[EFS_WT_UNID] * p[EFS_WT_UNID];
        for (int i = 0; i < nv; i++) w->uratio[i] = nv > 1 ? efs_exp2(det * (2.f * i / (nv - 1) - 1.f) / 12.f) : 1.f;
        w->ugain = nv == 1 ? 1.f : nv == 2 ? 0.7071f : nv == 3 ? 0.5774f : 0.5f; }
    {   float sc = p[EFS_WT_SCAN];                    /* DRUM: SCAN = the time from POS to the last frame, 5 ms .. 2 s */
        float tm = 0.005f * efs_exp2(sc * 8.64f);
        w->scinc = 1.f / (tm * rate); }
    w->tcoef = fall_coef(0.03f, rate * 2.f);          /* DRUM: the transient layer, about 30 ms */
    w->bcoef = fall_coef(0.012f, rate * 2.f);         /* DRUM: the X.MOD burst, about 12 ms */
    if (w->drate != rate) { wt_bq_lp(&w->d1, rate * 0.42f, 0.54f, rate * 2.f); wt_bq_lp(&w->d2, rate * 0.42f, 1.31f, rate * 2.f); w->drate = rate; }
}
static void wt_trigger(int ti, Track *t) {
    Wt *w = &wtst[ti];
    if (t->engine == WDRUM_ENGINE) {                  /* one-shot: every hit from the start */
        for (int i = 0; i < WT_UNI; i++) { memset(&w->v[i], 0, sizeof(WtV)); if (i) { w->v[i].phA = w->v[i].sA = w->v[i].rA = wt_frac(0.37f * i); w->v[i].phB = w->v[i].sB = w->v[i].rB = wt_frac(0.61f * i); } }
        w->scan = 0.f; w->tenv = 1.f; w->benv = 1.f; w->pstart = w->posA;
    } else if (t->v.amp < 0.01f) {
        for (int i = 0; i < WT_UNI; i++) { memset(&w->v[i], 0, sizeof(WtV)); w->v[i].phA = w->v[i].sA = w->v[i].rA = wt_frac(0.37f * i); w->v[i].phB = w->v[i].sB = w->v[i].rB = wt_frac(0.61f * i); }
    }
}
/* one output sample at the track rate: two steps at 2x, then filtered down */
static inline float wt_tick(int ti, Track *t, float f) {
    Wt *w = &wtst[ti]; float out = 0.f;
    float inc = f * w->otune * inv_sr * 0.5f;         /* per 2x step, with TUNE.O / FINE.O */
    int drum = t->engine == WDRUM_ENGINE;
    for (int k = 0; k < 2; k++) {
        float a, b, m;
        if (!drum) {
            m = 0.f;
            for (int i = 0; i < w->nv; i++) {
                WtV *v = &w->v[i]; float vi = inc * w->uratio[i];
                b = wt_lay(w->tb, w->posB, &v->phB, &v->sB, &v->rB, vi * w->ratioB, w->fbB * v->oB + w->xfb * v->oA, &w->wB);
                float dA = vi * (1.f + w->fm * b);      /* through-zero FM: dA may go below 0 */
                if (dA < 0.f) { v->phA = wt_frac(v->phA + dA); dA = 0.f; }
                a = wt_lay(w->ta, w->posA + w->posm * b * 0.5f, &v->phA, &v->sA, &v->rA, dA, w->fbA * v->oA + w->xfb * v->oB, &w->wA);
                v->oA = a; v->oB = b;
                float mv = a * (1.f - w->mixB) + b * w->mixB;
                mv += (a * b * 1.5f - mv) * w->ring;
                m += mv;
            }
            m *= w->ugain;
        } else {
            float pos = w->pstart + (1.f - w->pstart) * (w->scan < 1.f ? w->scan : 1.f);   /* the scan: POS to the last frame */
            w->scan += w->scinc * 0.5f;
            float xm = w->fm * w->benv;                 /* X.MOD only in the attack: A moves B's phase, B moves A's */
            float sa = 0.f, sb = 0.f;
            for (int i = 0; i < w->nv; i++) {           /* UNISON: each voice its own phases, one envelope */
                WtV *v = &w->v[i]; float vi = inc * w->uratio[i], dB = vi * w->ratioB, dA = vi * w->ratioA;
                b = wt_lay(w->tb, pos, &v->phB, &v->sB, &v->rB, dB, 0.f, &w->wB);
                a = wt_lay(w->ta, pos, &v->phA, &v->sA, &v->rA, dA, xm * 0.25f * b, &w->wA);
                if (xm > 0.001f) b = wt_post(wt_rdw(w->tb, pos, v->rB + xm * 0.25f * a, dB, &w->wB), &w->wB);
                sa += a; sb += b;
            }
            a = sa * w->ugain; b = sb * w->ugain;
            w->tenv *= w->tcoef; w->benv *= w->bcoef;
            m = a * w->tenv * (1.f - w->mixB) * 1.6f + b * w->mixB;
        }
        out = wt_bq(&w->d2, wt_bq(&w->d1, m));
    }
    return out;
}
#endif

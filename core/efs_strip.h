/* EFOS Terminal: CHANNEL STRIP per track (ENGINE 7/7), at the end of the track before the fader.
 * EQ.L low shelf 120 Hz, EQ.M bell at EQ.F (100 Hz .. 8 kHz), EQ.H high shelf 8 kHz, all -12..+12 dB (RBJ cookbook biquads),
 * then SAT = Airwindows Channel9 by Chris Johnson (MIT, github.com/airwindows/airwindows), mono, ported unchanged except float math
 *   and no output dither: console type (Neve API SSL Teac Mackie) = SHIFT + SAT, Drive = SAT 0..200 %, Output 1; SAT 0 = bypassed. Then COMP: one knob, peak follower 5 ms attack / 120 ms release, ratio 4:1, threshold 0 .. -30 dB, most of the reduction made up.
 *   Channel9: Copyright (c) 2018 Chris Johnson. Permission is hereby granted, free of charge, to any person obtaining a copy of this
 *   software and associated documentation files (the "Software"), to deal in the Software without restriction, including without
 *   limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit
 *   persons to whom the Software is furnished to do so, subject to the following conditions: The above copyright notice and this
 *   permission notice shall be included in all copies or substantial portions of the Software. THE SOFTWARE IS PROVIDED "AS IS", WITHOUT
 *   WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR
 *   PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
 *   WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 *   DEALINGS IN THE SOFTWARE.
 * BASS MONO works at the mix (efs_core.c): below its frequency the track's pan and stereo side move to the middle. */
#ifndef EFS_STRIP_H
#define EFS_STRIP_H

typedef struct { float b0, b1, b2, a1, a2, z1, z2; int on; } Bq;
typedef struct {
    Bq eq[3];
    float pl, pm, pf, ph;                  /* the knob values the filters were made for */
    float cthr, cmk, cenv, catk, crel;     /* COMP */
    float sat, iirAmt, thr9, ba[11], bb[11], iirA, iirB, lA, lB, lC; int flip;   /* SAT: Channel9 state */
    float bm, bc, lo1, lo2, so1, so2;      /* BASS MONO: amount, one-pole coefficient, low parts of the signal and the side */
} Strip;

static inline float bq_tick(Bq *q, float x) {
    if (!q->on) return x;
    float y = q->b0 * x + q->z1;
    q->z1 = q->b1 * x - q->a1 * y + q->z2;
    q->z2 = q->b2 * x - q->a2 * y;
    return y;
}

/* type 0 = low shelf, 1 = bell (Q 0.9), 2 = high shelf; db -12..+12 */
static void bq_make(Bq *q, int type, float f, float db, float rate) {
    if (db > -0.05f && db < 0.05f) { q->on = 0; q->z1 = q->z2 = 0.f; return; }
    float A = efs_exp2(db * 0.0830482f), w = f / rate, cs = efs_sin2pi(w + 0.25f), sn = efs_sin2pi(w);
    float b0, b1, b2, a0, a1, a2;
    if (type == 1) {
        float al = sn / 1.8f;
        b0 = 1.f + al * A; b1 = -2.f * cs; b2 = 1.f - al * A; a0 = 1.f + al / A; a1 = -2.f * cs; a2 = 1.f - al / A;
    } else {
        float al = sn * 0.70710678f, sa = 2.f * efs_sqrt(A) * al;
        if (type == 0) {
            b0 = A * ((A + 1.f) - (A - 1.f) * cs + sa); b1 = 2.f * A * ((A - 1.f) - (A + 1.f) * cs); b2 = A * ((A + 1.f) - (A - 1.f) * cs - sa);
            a0 = (A + 1.f) + (A - 1.f) * cs + sa; a1 = -2.f * ((A - 1.f) + (A + 1.f) * cs); a2 = (A + 1.f) + (A - 1.f) * cs - sa;
        } else {
            b0 = A * ((A + 1.f) + (A - 1.f) * cs + sa); b1 = -2.f * A * ((A - 1.f) + (A + 1.f) * cs); b2 = A * ((A + 1.f) + (A - 1.f) * cs - sa);
            a0 = (A + 1.f) - (A - 1.f) * cs + sa; a1 = 2.f * ((A - 1.f) - (A + 1.f) * cs); a2 = (A + 1.f) - (A - 1.f) * cs - sa;
        }
    }
    float ia = 1.f / a0;
    q->b0 = b0 * ia; q->b1 = b1 * ia; q->b2 = b2 * ia; q->a1 = a1 * ia; q->a2 = a2 * ia; q->on = 1;
}

/* l m f h = EQ.L EQ.M EQ.F EQ.H (0.5 = 0 dB / 1 kHz), c = COMP, bm = BASS MONO amount, bf = its frequency */
static void strip_update(Strip *s, float l, float m, float f, float h, float c, float bm, float bf, float sat, float con, float rate) {
    s->sat = sat;
    {   static const float IIR[5] = { 0.005832f, 0.004096f, 0.004913f, 0.009216f, 0.011449f },
                           THR[5] = { 0.33362176f, 0.59969536f, 0.84934656f, 0.149f, 0.092f },
                           CUT[5] = { 28811.f, 27216.f, 23011.f, 18544.f, 19748.f };   /* Neve API SSL Teac Mackie */
        int ty = (int)(con * 4.999f); if (ty < 0) ty = 0; if (ty > 4) ty = 4;
        s->iirAmt = IIR[ty] / (rate / 44100.f); s->thr9 = THR[ty];
        float f = CUT[ty] / rate; s->ba[0] = s->bb[0] = f;
        if (f < 0.49999f) { float K = efs_tanpi(f), q[2] = { 1.618033988749894848f, 0.618033988749894848f }; float *b[2] = { s->ba, s->bb };
            for (int j = 0; j < 2; j++) { float n = 1.f / (1.f + K / q[j] + K * K); b[j][1] = K * K * n; b[j][2] = 2.f * b[j][1]; b[j][3] = b[j][1];
                b[j][4] = 2.f * (K * K - 1.f) * n; b[j][5] = (1.f - K / q[j] + K * K) * n; } } }
    float fm = 100.f * efs_exp2(f * 6.32f);
    if (l != s->pl) { s->pl = l; bq_make(&s->eq[0], 0, 120.f, (l - 0.5f) * 24.f, rate); }
    if (m != s->pm || f != s->pf) { s->pm = m; s->pf = f; bq_make(&s->eq[1], 1, fm, (m - 0.5f) * 24.f, rate); }
    if (h != s->ph) { s->ph = h; bq_make(&s->eq[2], 2, 8000.f, (h - 0.5f) * 24.f, rate); }
    s->cthr = c;
    s->cmk = c > 0.f ? efs_exp2(c * 30.f * 0.75f * 0.7f / 6.0206f) : 1.f;
    s->catk = 1.f - efs_exp(-1.f / (0.005f * rate)); s->crel = 1.f - efs_exp(-1.f / (0.12f * rate));
    s->bm = bm;
    s->bc = 1.f - efs_exp(-6.2831853f * (60.f + bf * 240.f) / rate);   /* 60 .. 300 Hz */
}

/* Channel9 (Airwindows, MIT), one channel */
static inline float ch9_lp(float *b, float x) {   /* the DF1 biquad: b[1..5] coefficients, b[6..9] state */
    if (b[0] >= 0.49999f) return x;
    float t = b[1] * x + b[2] * b[6] + b[3] * b[7] - b[4] * b[8] - b[5] * b[9];
    b[7] = b[6]; b[6] = x; if (t < 1.18e-37f && t > -1.18e-37f) t = 0.f; b[9] = b[8]; b[8] = t; return t;
}
static inline float ch9_sin(float x) { return efs_sin2pi(x * 0.15915494f); }
static inline float ch9_tick(Strip *s, float x) {
    float density = s->sat * 2.f, phattity = density - 1.f;
    if (density > 1.f) density = 1.f; if (phattity < 0.f) phattity = 0.f;
    float nonLin = 5.f - density;
    x = ch9_lp(s->ba, x);
    float d = 2.f - ((x + nonLin) / nonLin); if (d < 0.f) d = -d;
    float *iir = s->flip ? &s->iirA : &s->iirB;
    if (*iir < 1.18e-37f && *iir > -1.18e-37f) *iir = 0.f;
    *iir = (*iir * (1.f - (s->iirAmt * d))) + (x * s->iirAmt * d);
    x -= *iir;                                                     /* the highpass */
    float dry = x;
    if (x > 1.f) x = 1.f; if (x < -1.f) x = -1.f;
    float phat = ch9_sin(x * 1.57079633f);
    x *= 1.2533141373155f;
    float ax = x < 0.f ? -x : x, dist = ch9_sin(x * ax) / (ax == 0.f ? 1.f : ax);
    x = dist;
    if (density < 1.f) x = (dry * (1.f - density)) + (dist * density);
    if (phattity > 0.f) x = (x * (1.f - phattity)) + (phat * phattity);
    float clamp = (s->lB - s->lC) * 0.381966011250105f;            /* slew clamping */
    clamp -= (s->lA - s->lB) * 0.6180339887498948f;
    clamp += x - s->lA;
    s->lC = s->lB; s->lB = s->lA; s->lA = x;
    if (clamp > s->thr9) x = s->lB + s->thr9;
    if (-clamp > s->thr9) x = s->lB - s->thr9;
    s->lA = (s->lA * 0.381966011250105f) + (x * 0.6180339887498948f);
    s->flip = !s->flip;
    return ch9_lp(s->bb, x);
}

static inline float strip_tick(Strip *s, float x) {
    x = bq_tick(&s->eq[0], x); x = bq_tick(&s->eq[1], x); x = bq_tick(&s->eq[2], x);
    if (s->sat > 0.f) x = ch9_tick(s, x);
    if (s->cthr > 0.f) {
        float a = x < 0.f ? -x : x;
        s->cenv += (a > s->cenv ? s->catk : s->crel) * (a - s->cenv);
        float thr = efs_exp2(-s->cthr * 30.f / 6.0206f), g = 1.f;
        if (s->cenv > thr) g = efs_exp2(-0.75f * efs_log2(s->cenv / thr));   /* 4:1 above the threshold */
        x *= g * s->cmk;
    } else s->cenv = 0.f;
    return x;
}

/* BASS MONO: the low part (two one-poles) of the track signal and of its side */
static inline float strip_lo(Strip *s, float x) { s->lo1 += s->bc * (x - s->lo1); s->lo2 += s->bc * (s->lo1 - s->lo2); return s->lo2; }
static inline float strip_slo(Strip *s, float x) { s->so1 += s->bc * (x - s->so1); s->so2 += s->bc * (s->so1 - s->so2); return s->so2; }

static void strip_reset(Strip *s) {
    for (int i = 0; i < 3; i++) { s->eq[i].on = 0; s->eq[i].z1 = s->eq[i].z2 = 0.f; }
    s->pl = s->pm = s->pf = s->ph = -1.f; s->cenv = 0.f; s->iirA = s->iirB = s->lA = s->lB = s->lC = 0.f; for (int i = 6; i < 10; i++) s->ba[i] = s->bb[i] = 0.f; s->lo1 = s->lo2 = s->so1 = s->so2 = 0.f;
}
#endif

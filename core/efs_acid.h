/* EFOS ACID: a TB-303 style voice, engine 6.
 *
 * The sound follows Open303 by Robin Schmidt (MIT license, see the notice below):
 * the 303 diode-ladder filter approximation (TeeBeeFilter, TB_303 mode), the measured
 * cutoff / env-mod mapping, the decaying main envelope (MEG) with the accent RC,
 * the amp envelope plus the MEG bleed, slides that do not retrigger, and the
 * pre / feedback / post high-passes. Changes for EFOS: plain C, float, a PolyBLEP
 * saw and 303 square instead of mip-mapped wavetables, 2x oversampling instead of 4x,
 * the very low allpass and notch left out, and a RAT style distortion after the VCA.
 *
 * Open303 notice:
 *   Copyright (c) 2009 Robin Schmidt (www.rs-met.com)
 *   Permission is hereby granted, free of charge, to any person obtaining a copy of this
 *   software and associated documentation files (the "Software"), to deal in the Software
 *   without restriction, including without limitation the rights to use, copy, modify, merge,
 *   publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons
 *   to whom the Software is furnished to do so, subject to the following conditions:
 *   The above copyright notice and this permission notice shall be included in all copies or
 *   substantial portions of the Software.
 *   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
 *   INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR
 *   PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE
 *   FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
 *   OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 *   DEALINGS IN THE SOFTWARE.
 *
 * Knobs on ACID: PITCH, DECAY = the volume: 0 short pluck, middle the 303, right rings on (Devil Fish), Shift + DECAY = GATE (note length),
 * FILTER = cutoff 314 Hz..2.4 kHz, Shift + FILTER (COLOR) = F.AMT (env mod), TIMBRE = resonance (Shift = WAVE saw .. square),
 * SWEEP = F.ENV (MEG decay 30 ms..2.5 s),
 * DRIVE = RAT distortion (tone follows the drive), NOISE and LEVEL as on the other engines.
 * Per step (from the page): SLIDE = this note glides into the next hit without a new
 * envelope, ACCENT = louder, shorter MEG, extra filter kick. */
#ifndef EFS_ACID_H
#define EFS_ACID_H

#define ACID_ENGINE 5
#define ACID_OS 2                                  /* oversampling */

typedef struct {
    /* per block */
    float cut, escale, eoff, reso, blend, rat, ndec, freq_tgt;
    float hp1c, hp2c, fbc, rhc, slc, adec, nrel;   /* one-pole coefficients; nrel = release time in s (DECAY above the middle) */
    float ratg, ratlp, rattone, ratw;
    /* state */
    float ph, freq;
    float y1, y2, y3, y4, fbx, fby;                /* ladder and its feedback high-pass */
    float h1x, h1y, h2x, h2y;                      /* pre-filter and post-filter high-pass */
    float env, ecoef, rc2, accent;                 /* MEG, accent RC */
    float amp, rel, dc1, dc2;                      /* amp envelope, release coefficient, declicker */
    float crv;                                     /* CURVE (EFOS, not in the 303): 0 = the 303's exponential fall, up = the note holds longer, then falls */
    int   gate;                                    /* samples until the gate closes, -1 = closed */
    int   slide_next;                              /* this note glides into the next hit */
    float accamt;                                  /* AMT.A: accent strength, 1 = the 303 */
    float rx, rh, rl, rt;                          /* RAT: input high-pass, op-amp low-pass, tone */
    float d1[4], d2[4];                            /* decimation low-pass (two biquads) */
} Acid;

static Acid acid[EFS_TRACKS];
static float acid_dec[5];                          /* biquad b0 b1 b2 a1 a2 at 2x rate, Butterworth */

static void acid_init(float rate) {
    /* low-pass at 0.42 x the base rate, run at the 2x rate */
    float w = efs_tanpi(0.21f);                    /* tan(pi * fc / fs2), fc / fs2 = 0.21 */
    float q = 0.7071f, n = 1.f / (1.f + w / q + w * w);
    acid_dec[0] = w * w * n; acid_dec[1] = 2.f * acid_dec[0]; acid_dec[2] = acid_dec[0];
    acid_dec[3] = 2.f * (w * w - 1.f) * n; acid_dec[4] = (1.f - w / q + w * w) * n;
    (void)rate;
}

static inline float hp_coef(float hz, float rate) { return efs_exp(-6.2831853f * hz / rate); }
/* one-pole high-pass, bilinear form as in rosic::OnePoleFilter */
static inline float hp_tick(float *xs, float *ys, float c, float x) {
    float y = 0.5f * (1.f + c) * (x - *xs) + c * *ys; *xs = x; *ys = y; return y;
}
static inline float biq(float *s, float x) {
    float y = acid_dec[0] * x + s[0];
    s[0] = acid_dec[1] * x - acid_dec[3] * y + s[1];
    s[1] = acid_dec[2] * x - acid_dec[4] * y;
    return y;
}
static inline float blep(float t, float dt) {
    if (t < dt) { t /= dt; return t + t - t * t - 1.f; }
    if (t > 1.f - dt) { t = (t - 1.f) / dt; return t * t + t + t + 1.f; }
    return 0.f;
}

/* block-rate setup from the macros (m = modulated knob values) */
static void acid_update(Acid *a, const float *m, float color, float wave, float f0, float rate) {
    float fs2 = rate * ACID_OS;
    float c = m[EFS_FILT];                                          /* 0..1 -> 314..2394 Hz */
    a->cut = 313.8153f * efs_exp2(c * 2.9311f);
    float e = color;
    a->escale = 1.25f * ((1.f - c) * (3.773996f * e + 0.736966f) + c * (4.194549f * e + 0.864345f));   /* a bit more sweep than Open303 */
    a->eoff = 0.048293f * c + 0.294391f;
    a->reso = (1.f - efs_exp(-3.f * m[EFS_SHAPE])) / (1.f - 0.049787f);   /* resonanceSkewed */
    a->blend = wave;
    a->ndec = 30.f * efs_exp2(m[EFS_SWEEP] * 6.38f);                /* F.ENV: ms, 30..2500 */
    a->freq_tgt = f0;
    a->hp1c = hp_coef(44.486f, fs2); a->hp2c = hp_coef(24.167f, fs2); a->fbc = hp_coef(150.f, fs2); a->rhc = hp_coef(120.f, fs2);
    a->slc = 1.f - efs_exp(-1.f / (0.060f * rate));                  /* 60 ms pitch slew */
    /* DECAY also shapes the volume (after the Devil Fish): 0 = 15 ms pluck, middle = the 303 (1.23 s while the gate is open),
       above the middle the note rings on after the gate, up to 0.6 s */
    float dd = m[EFS_DECAY];
    float at = dd < 0.5f ? 0.015f * efs_exp2(dd * 2.f * 6.358f) : 1.23f;      /* 15 ms .. 1.23 s */
    a->adec = efs_exp(-1.f / (at * rate));
    a->nrel = dd > 0.5f ? 0.0005f * efs_exp2((dd - 0.5f) * 2.f * 10.23f) : 0.0005f;   /* 0.5 ms .. 0.6 s */
    /* RAT: op-amp gain up to ~60 dB, its bandwidth shrinks with the gain, tone darker with drive */
    float d = m[EFS_DRIVE];
    a->rat = d;
    a->ratg = 1.f + 999.f * d * d;
    float lp = efs_clamp(400000.f / a->ratg, 1200.f, 20000.f);
    a->ratlp = 1.f - efs_exp(-6.2831853f * lp / fs2);
    a->rattone = 1.f - efs_exp(-6.2831853f * (9000.f - 6000.f * d) / fs2);
    a->ratw = efs_clamp(d * 5.f, 0.f, 1.f);
}

static void acid_reset(Acid *a) {
    a->y1 = a->y2 = a->y3 = a->y4 = a->fbx = a->fby = 0.f;
    a->h1x = a->h1y = a->h2x = a->h2y = 0.f;
    a->rx = a->rh = a->rl = a->rt = 0.f;
    for (int i = 0; i < 4; i++) a->d1[i] = a->d2[i] = 0.f;
    a->dc1 = a->dc2 = a->amp = a->env = a->rc2 = 0.f; a->ph = 0.f;
}

/* a hit: a new note, or a slide when the previous note asked for one and its gate is still open */
static void acid_note(Acid *a, int idle, float freq, int accent, int slide, float step_samples, float gate, float rate) {
    int legato = a->slide_next && a->gate > 0 && !idle;
    if (idle) acid_reset(a);
    float dec = accent ? 200.f : a->ndec;
    a->ecoef = efs_exp(-1.f / (0.001f * dec * rate));
    a->accent = accent ? 0.6f * a->accamt : 0.f;
    { float rt = accent ? 0.05f : 0.0005f; if (a->nrel > rt) rt = a->nrel; a->rel = efs_exp(-1.f / (rt * rate)); }
    a->freq_tgt = freq;
    if (!legato) {
        a->freq = freq;
        a->env = 1.f;
        a->amp = 1.f;
    }
    a->slide_next = slide;
    a->gate = slide ? (int)(step_samples) + 64 : (int)(step_samples * gate);
    if (a->gate < 1) a->gate = 1;
}

/* one output sample; returns the voice output before LEVEL; *alive = 0 once it is silent */
static inline float acid_tick(Acid *a, float rate, int *alive) {
    float fs2 = rate * ACID_OS;
    a->freq += (a->freq_tgt - a->freq) * a->slc;
    /* main envelope and accent RC */
    a->env *= a->ecoef;
    a->rc2 = (a->accent > 0.f ? a->env : 0.f) + (a->rc2 - (a->accent > 0.f ? a->env : 0.f)) * 0.9986f;
    float ex = a->escale * (a->env - a->eoff) + a->accent * a->rc2 * 4.f;
    float cut = efs_clamp(a->cut * efs_exp2(efs_clamp(ex, -8.f, 8.f)), 200.f, fs2 * 0.2f);
    /* TB_303 ladder coefficients (rational fits from Open303) */
    float fx = cut / fs2 * 0.70710678f, r = a->reso;
    float b0 = (0.00045522346f + 6.1922189f * fx) / (1.f + 12.358354f * fx + 4.4156345f * fx * fx);
    float k = fx * (fx * (fx * (fx * (fx * (fx + 7198.6997f) - 5837.7917f) - 476.47308f) + 614.95611f) + 213.87126f) + 16.998792f;
    float gg = k * (1.f / 17.f); gg = ((gg - 1.f) * r + 1.f) * (1.f + r); k *= r;
    /* amp envelope: decays while the gate is open, the MEG bleeds into it; fast release after */
    int on = a->gate > 0;
    if (on) { a->gate--; a->amp *= a->adec; }
    else { a->amp *= a->rel; a->slide_next = 0; }
    float am = a->amp;
    if (a->crv > 0.f && am > 0.f) {                 /* CURVE: a power below 1 holds the level up; under -60 dB it fades to 0 as before */
        float sh = efs_exp2(efs_log2(am) * (1.f - 0.65f * a->crv));
        am = am < 0.001f ? sh * am * 1000.f : sh; }
    float av = am + (on ? (0.45f + a->accent * 4.f) * a->env : 0.f);
    a->dc1 += (av - a->dc1) * 0.0282f * (44100.f / rate);       /* declicker, ~200 Hz, two poles */
    a->dc2 += (a->dc1 - a->dc2) * 0.0282f * (44100.f / rate);
    float vca = a->dc2 * 0.7071f;
    float inc = a->freq / fs2; if (inc > 0.45f) inc = 0.45f;
    float out = 0.f;
    for (int o = 0; o < ACID_OS; o++) {
        a->ph += inc; if (a->ph >= 1.f) a->ph -= 1.f;
        float saw = 2.f * a->ph - 1.f - blep(a->ph, inc);
        /* 303 square: the tanh-shaped saw is a pulse with ~47 % duty, half a cycle later */
        float p2 = a->ph + 0.5f; if (p2 >= 1.f) p2 -= 1.f;
        float sq = p2 < 0.468f ? 1.f : -1.f;
        sq += blep(p2, inc);
        float p3 = p2 - 0.468f; if (p3 < 0.f) p3 += 1.f;
        sq -= blep(p3, inc);
        float x = -((1.f - a->blend) * saw + a->blend * sq);
        x = hp_tick(&a->h1x, &a->h1y, a->hp1c, x);
        float y0 = x - hp_tick(&a->fbx, &a->fby, a->fbc, k * a->y4);
        a->y1 += 2.f * b0 * (y0 - a->y1 + a->y2);
        a->y2 += b0 * (a->y1 - 2.f * a->y2 + a->y3);
        a->y3 += b0 * (a->y2 - 2.f * a->y3 + a->y4);
        a->y4 += b0 * (a->y3 - 2.f * a->y4);
        x = 2.f * gg * a->y4;
        x = hp_tick(&a->h2x, &a->h2y, a->hp2c, x) * vca;
        if (a->ratw > 0.f) {                                        /* RAT after the VCA, like a pedal */
            float xh = hp_tick(&a->rx, &a->rh, a->rhc, x);
            a->rl += (x + (a->ratg - 1.f) * xh - a->rl) * a->ratlp;
            float cl = a->rl / efs_sqrt(1.f + a->rl * a->rl);
            a->rt += (cl - a->rt) * a->rattone;
            x = x * (1.f - a->ratw) + a->rt * 0.55f * a->ratw;
        }
        out = biq(a->d2, biq(a->d1, x));
    }
    if (!on && a->amp < 1e-5f && a->dc2 < 1e-5f) *alive = 0;
    return out;
}

#endif

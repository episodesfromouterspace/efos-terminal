/* EFOS SNARE: engine 15, a snare drum in three layers, as a real snare is built:
 *   BODY  the drum head:  808 (a resonator struck by a pulse), 909 (two coupled oscillators), FM (two-operator FM) or SUB (saw through a low-pass)
 *   RING  the shell:      four resonators on the drum's higher modes, struck by the same pulse
 *   NOISE the snare wires: 808 (white noise through a high-pass with its own decay, as the TR-808; 0.118.106), 909 (noise through a low-pass and a high-pass, with a hold), WHITE or PINK
 * The 808 parts (pulse exciter, the five modes, the noise) are a port of AnalogSnareDrum and the 909 parts of SyntheticSnareDrum,
 * both from Mutable Instruments Plaits (Emilie Gillet, MIT), with stmlib's Svf, OnePole and SoftClip (MIT).
 * With BODY 808, RING at MIX.R, NOISE 808 and the knobs in the middle this is Plaits' 808 snare; BODY 909 + NOISE 909 is its 909.
 * Changed to fit EFOS:
 *  - the body and the shell have their own decay (DEC.B, DEC.R) instead of one; the noise has its own (DEC.N);
 *  - the layers can be mixed freely (TYPE.B, TYPE.N), X.MOD lets the body and the shell modulate each other;
 *  - TUNE.R moves the shell modes, COLOR and RESO.N move the noise filters, SNAP is the hold of the wires (909: about 55 ms at 0.68);
 *  - the per-sample constants of Plaits (48 kHz) are converted to the running rate;
 *  - the track envelope (ATTACK DECAY CURVE VAR.D) is laid over the whole drum, FILTER is the track filter, DRIVE an analog-leaning
 *    saturation (asymmetric tanh, DC taken out).
 * ALGO (0.118.88): EFS_CVOICE = 808 909 XXX 000; 808/909/XXX force the body, 000 takes TYPE.B; EFS_STIME = 909 BAL / XXX INDEX; X.MOD only on XXX and 000; wires (TYPE.W) add CLAP and BLACK.
 * Knobs (core params): MIX.N = NOISE macro (Plaits SNAPPY: body / noise balance), X.MOD = SHAPE macro, ENV.P = SWEEP macro (pitch sweep,
 * Plaits' FM amount), DRIVE = DRIVE macro; TYPE.B = EFS_CCHOR, TYPE.N = EFS_CHPF, DEC.B = EFS_TATK, TUNE.R = EFS_COLOR, DEC.R = EFS_PWM,
 * MIX.R = EFS_FATK (Plaits TONE, 0 = no shell), COLOR = EFS_NFILT, RESO.N = EFS_GDRIVE, DEC.N = EFS_PENV, SNAP = EFS_FOLD; ALGO (EFS_CVOICE)
 * only loads a starting point in the interface.
 * Included once by efs_core.c after the other engines.
 *
 * Plaits and stmlib: Copyright 2014-2016 Emilie Gillet (emilie.o.gillet@gmail.com).
 * Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation
 * files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy,
 * modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software
 * is furnished to do so, subject to the following conditions:
 * The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES
 * OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE
 * LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR
 * IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */
#ifndef EFS_SNARE_H
#define EFS_SNARE_H

#define SNARE_ENGINE 15
#define SN_GAIN 1.0f                           /* level match with FM-PERC (measured) */
#define SN_PI 3.14159265f
#define SN_TN 6                                /* WIRES types: 808 909 WHITE PINK CLAP BLACK */

typedef struct { float g, r, h, s1, s2; } SnSvf;           /* stmlib Svf (Zavalishin / Simper) */
typedef struct { float g, gi, s; } SnOnePole;               /* stmlib OnePole */

static inline float sn_tan(float f) {                      /* stmlib FREQUENCY_FAST */
    const float a = 3.260e-01f * SN_PI * SN_PI * SN_PI, b = 1.823e-01f * SN_PI * SN_PI * SN_PI * SN_PI * SN_PI;
    float f2 = f * f; return f * (SN_PI + f2 * (a + b * f2));
}
static inline void sn_svf_set(SnSvf *s, float f, float res) { s->g = sn_tan(f); s->r = 1.f / res; s->h = 1.f / (1.f + s->r * s->g + s->g * s->g); }
/* mode: 0 low-pass, 1 band-pass, 2 high-pass */
static inline float sn_svf(SnSvf *s, float in, int mode) {
    float hp = (in - s->r * s->s1 - s->g * s->s1 - s->s2) * s->h;
    float bp = s->g * hp + s->s1; s->s1 = s->g * hp + bp;
    float lp = s->g * bp + s->s2; s->s2 = s->g * bp + lp;
    return mode == 0 ? lp : mode == 1 ? bp : hp;
}
static inline void sn_op_set(SnOnePole *o, float f) { o->g = sn_tan(f); o->gi = 1.f / (1.f + o->g); }
static inline float sn_op_lp(SnOnePole *o, float in) { float lp = (o->g * in + o->s) * o->gi; o->s = o->g * (in - lp) + lp; return lp; }
static inline float sn_softclip(float x) { return x < -3.f ? -1.f : x > 3.f ? 1.f : x * (27.f + x * x) / (27.f + 9.f * x * x); }
static inline float sn_semi(float s) { return efs_exp2(s * (1.f / 12.f)); }
/* a per-sample coefficient of Plaits (48 kHz) at another rate */
static inline float sn_rate(float c48, float rate) { return c48 <= 0.f ? 0.f : efs_exp2(efs_log2(c48) * 48000.f / rate); }
static inline float sn_dsin(float ph) { float tri = (ph < 0.5f ? ph : 1.f - ph) * 4.f - 1.3f; return 2.f * tri / (1.f + (tri < 0.f ? -tri : tri)); }   /* Plaits DistortedSine */

typedef struct {
    /* exciter (808) */
    int   pulse_left; float pulse, pulse_h, pulse_lp;
    SnSvf mode[5];                              /* 0 = the 808 body, 1..4 = the shell */
    /* oscillator bodies (909, FM, SUB) */
    float ph[2], famp, fm; int odd;
    SnSvf sublp; SnOnePole drum_lp;
    /* noise */
    float nenv; int hold; SnSvf nbp, nlp; SnOnePole nhp; float pk0, pk1, pk2;
    float body_z, ring_z;                       /* last outputs, for X.MOD */
    float dcx, dcy;
    uint32_t rng;
    /* per block */
    int   tb, tn;
    float f0, accent, snappy_raw, snappy, tone, xm, sweep, drive, rate;
    float gain[5], rf[5], exleak, pulse_c, pulse_lp_c;
    float nenv_c, drum_c, snare_c, fm_c, holdn;
    float f_noise, nq, col, reso, namt, n8c;   /* namt: NOISE; n8c: the 808 wires' decay per sample */
    /* 0.118.88: ALGO, the body's own knob, the noise last sample (XXX), CLAP bursts, BLACK pops */
    int   algo, cl, clp, clP;
    float chr, nz, be, bc, bfc, pop;
} Snare;

static Snare snare[EFS_TRACKS];

static inline float sn_noise01(uint32_t *s) { uint32_t x = *s ? *s : 0x2545F491u; x ^= x << 13; x ^= x >> 17; x ^= x << 5; *s = x; return (float)(x >> 8) * (1.f / 16777216.f); }

static void snare_update(int ti, const Track *t, const float *m, float rate) {
    Snare *s = &snare[ti];
    s->rate = rate;
    { int a = (int)(t->p[EFS_CVOICE] * 4.f); s->algo = a < 0 ? 0 : a > 3 ? 3 : a; }
    /* ALGO 808 / 909 / XXX play their own body; 000 takes TYPE.B */
    { int b = s->algo < 3 ? s->algo : (int)(t->p[EFS_CCHOR] * 4.f); s->tb = b < 0 ? 0 : b > 3 ? 3 : b; }
    { int n = (int)(t->p[EFS_CHPF] * SN_TN); s->tn = n < 0 ? 0 : n > SN_TN - 1 ? SN_TN - 1 : n; }
    s->chr = s->algo == 1 || s->algo == 2 ? efs_clamp(t->p[EFS_STIME], 0.f, 1.f) : 0.5f;   /* 909 BAL, XXX INDEX; 0.5 = Plaits */
    float f0 = efs_clamp(t->f0, 20.f, 4000.f) / rate;           /* Plaits' normalised frequency */
    s->f0 = f0;
    s->xm = s->algo >= 2 ? efs_clamp(m[EFS_SHAPE], 0.f, 1.f) : 0.f;   /* X.MOD only on XXX and 000 (Lef 19 nov) */
    s->sweep = efs_clamp(m[EFS_SWEEP], 0.f, 1.f);
    s->drive = efs_clamp(m[EFS_DRIVE], 0.f, 1.f);
    float snappy = efs_clamp(m[EFS_NOISE], 0.f, 1.f);
    s->namt = snappy;
    if (s->tn == 0) snappy = 0.5f;   /* 808 wires (Lef 19 nov): NOISE is the noise level only, the body and shell stay as at Plaits' middle */
    s->snappy_raw = snappy;
    float decb = efs_clamp(t->p[EFS_TATK], 0.f, 1.f), decr = efs_clamp(t->p[EFS_PWM], 0.f, 1.f), decn = efs_clamp(t->p[EFS_PENV], 0.f, 1.f);
    float tone = efs_clamp(t->p[EFS_FATK], 0.f, 1.f);
    /* ---- 808 (AnalogSnareDrum) ---- */
    {   float xb = decb * (1.f + decb * (decb - 1.f)), xr = decr * (1.f + decr * (decr - 1.f));
        float qb = 2000.f * sn_semi(xb * 84.f), qr = 2000.f * sn_semi(xr * 84.f);
        static const float MF[5] = { 1.00f, 2.00f, 3.18f, 4.16f, 5.62f };
        float tune = efs_exp2((efs_clamp(t->p[EFS_COLOR], 0.f, 1.f) - 0.5f) * 2.f);   /* TUNE.R: the shell modes x0.5 .. x2 */
        for (int i = 0; i < 5; i++) {
            float f = f0 * MF[i] * (i ? tune : 1.f); if (f > 0.499f) f = 0.499f;
            s->rf[i] = f;
            sn_svf_set(&s->mode[i], f, 1.f + f * (i == 0 ? qb : qr * 0.25f));
        }
        float g[5] = { 0 };
        if (tone < 0.666667f) { float u = tone * 1.5f; g[0] = 1.5f + (1.f - u) * (1.f - u) * 4.5f; g[1] = 2.f * u + 0.15f; }
        else { float u = (tone - 0.666667f) * 3.f; g[0] = 1.5f - u * 0.5f; g[1] = 2.15f - u * 0.7f; for (int i = 2; i < 5; i++) { g[i] = u; u *= u; } }
        if (tone < 0.02f) for (int i = 1; i < 5; i++) g[i] = 0.f;   /* MIX.R at the left: no shell */
        for (int i = 0; i < 5; i++) s->gain[i] = g[i];
        s->exleak = snappy * (2.f - snappy) * 0.1f;
        s->pulse_c = sn_rate(1.f - 1.f / (0.1e-3f * 48000.f), rate);
        s->pulse_lp_c = 1.f - sn_rate(0.25f, rate);
        float sp = snappy * 1.1f - 0.05f; sp = efs_clamp(sp, 0.f, 1.f);
        s->snappy = sp;
        s->nenv_c = sn_rate(1.f - 0.0017f * sn_semi(-decn * (50.f + snappy * 10.f)), rate);
    }
    /* ---- 909 (SyntheticSnareDrum) ---- */
    {   float xb = decb * (1.f + decb * (decb - 1.f)), fa = s->sweep * s->sweep;
        s->drum_c = 1.f - 1.f / (0.015f * rate) * sn_semi(-xb * 72.f - fa * 12.f + snappy * 7.f);
        s->snare_c = 1.f - 1.f / (0.01f * rate) * sn_semi(-decn * 60.f - snappy * 7.f);
        s->fm_c = 1.f - 1.f / (0.007f * efs_exp2((t->p[EFS_DECP] - 0.5f) * 4.f) * rate);   /* ENV.P falls in 7 ms; DEC.P 4x shorter .. 4x longer (Lef 19 nov) */
        sn_op_set(&s->drum_lp, efs_clamp(3.f * f0, 0.f, 0.497f));
    }
    /* ---- noise filters: COLOR moves them x0.25 .. x4, RESO.N their Q x0.25 .. x4 ---- */
    s->col = efs_exp2((efs_clamp(t->p[EFS_NFILT], 0.f, 1.f) - 0.5f) * 4.f);
    s->reso = efs_exp2((efs_clamp(t->p[EFS_GDRIVE], 0.f, 1.f) - 0.5f) * 4.f);
    if (s->tn == 4) {                                           /* CLAP: a band around 1.1 kHz, as a hand clap */
        float fn = efs_clamp(1100.f / rate * s->col, 0.f, 0.497f);
        sn_svf_set(&s->nbp, fn, 2.f * s->reso);
    } else if (s->tn == 5) {                                    /* BLACK: pops through a ringing band-pass */
        s->bfc = efs_clamp(f0 * 8.f * s->col, 0.f, 0.45f);
        sn_svf_set(&s->nbp, s->bfc, 6.f * s->reso);
    } else if (s->tn == 1) {
        float lo = efs_clamp(10.f * f0 * s->col, 0.f, 0.497f), hi = efs_clamp(35.f * f0 * s->col, 0.f, 0.497f);
        sn_op_set(&s->nhp, lo);
        sn_svf_set(&s->nlp, hi, (0.5f + 2.f * s->snappy) * s->reso);
    } else if (s->tn == 0) {                                    /* 808: white noise through a high-pass (as the TR-808), COLOR moves it 0.5 .. 8 kHz around 2 kHz */
        sn_svf_set(&s->nbp, efs_clamp(2000.f / rate * s->col, 0.f, 0.497f), 0.7f * s->reso);
        float T = 0.02f * efs_exp2(decn * 5.644f);              /* DEC.N: 20 ms .. 1 s */
        s->n8c = efs_exp2(-1.f / (T * rate * 0.6931f));
    } else {
        float fn = efs_clamp(f0 * 8.f * s->col, 0.f, 0.497f);
        sn_svf_set(&s->nbp, fn, 0.7f * s->reso);
    }
    { float sn = efs_clamp(t->p[EFS_FOLD], 0.f, 1.f); s->holdn = sn * sn * 0.12f * rate; }   /* SNAP: hold of the wires, 0 .. 120 ms */
    s->clP = (int)(0.0095f * rate);                              /* CLAP: a burst every 9.5 ms, each falls in about 2.5 ms */
    s->bc = efs_exp2(-1.f / (0.0025f * rate * 0.6931f));
}

static void snare_trigger(int ti, float vel) {
    Snare *s = &snare[ti];
    float rate = s->rate > 0.f ? s->rate : 48000.f;
    s->accent = vel;
    s->pulse_left = (int)(1.0e-3f * rate); if (s->pulse_left < 1) s->pulse_left = 1;
    s->pulse_h = 3.f + 7.f * vel;
    s->nenv = s->tn == 1 ? 0.3f + 0.7f * vel : s->tn == 0 ? vel : 2.f;
    s->hold = (int)s->holdn;
    if (s->tn == 4) {                                    /* CLAP: SNAP sets how long the clapping lasts, at least 3 bursts */
        int nb = s->clP > 0 ? (int)(s->holdn / s->clP) : 3; if (nb < 3) nb = 3;
        s->cl = nb * s->clP; s->clp = 0; s->hold = 0; s->nenv = 1.f;
    } else s->cl = 0;
    s->famp = 0.3f + 0.7f * vel; s->fm = 1.f;
    s->ph[0] = s->ph[1] = 0.f;
    if (!s->rng) s->rng = 0x534e4152u ^ (uint32_t)ti;
}

/* one sample; env = the track envelope without velocity */
static inline float snare_tick(int ti, float env) {
    Snare *s = &snare[ti];
    float f0 = s->f0, sp = s->snappy;
    /* exciter (Q45 / Q46) */
    float pulse;
    if (s->pulse_left) { s->pulse_left--; pulse = s->pulse_left ? s->pulse_h : s->pulse_h - 1.f; s->pulse = pulse; }
    else { s->pulse *= s->pulse_c; pulse = s->pulse; }
    s->pulse_lp += s->pulse_lp_c * (pulse - s->pulse_lp);
    s->fm *= s->fm_c;
    float fa = s->sweep * s->sweep, fsw = 1.f + fa * 4.f * s->fm;          /* ENV.P: the pitch starts up to 5x higher and falls in 7 ms */
    float xm = s->xm;
    /* RING: the shell modes */
    float ex1 = 0.026f * pulse + xm * s->body_z * 0.05f, ring = 0.f;
    for (int i = 1; i < 5; i++) if (s->gain[i] > 0.f) ring += s->gain[i] * (sn_svf(&s->mode[i], ex1, 1) + ex1 * s->exleak);
    /* BODY */
    float body = 0.f, drum = 0.f;
    if (s->tb == 0) {                                   /* 808: the struck resonator */
        if (fa > 0.f) { float f = s->rf[0] * fsw; if (f > 0.499f) f = 0.499f; SnSvf *r = &s->mode[0]; r->g = sn_tan(f); r->h = 1.f / (1.f + r->r * r->g + r->g * r->g); }
        float ex0 = (pulse - s->pulse_lp) + 0.006f * pulse + xm * s->ring_z * 0.1f;
        body = s->gain[0] * (sn_svf(&s->mode[0], ex0, 1) + ex0 * s->exleak);
    } else {
        s->odd ^= 1; s->famp *= (s->famp > 0.03f || !s->odd) ? s->drum_c : 1.f;   /* the long tail: every other sample */
        float f = f0 * fsw + xm * s->ring_z * f0 * 0.5f;
        if (s->tb == 1) {                               /* 909: two oscillators 1 : 1.47 with the reset coupling */
            float rn = (0.125f - f0) * 8.f; rn = efs_clamp(rn, 0.f, 1.f); rn *= rn * fa;
            float r = ((s->ph[0] > 0.5f ? -1.f : 1.f) + (s->ph[1] > 0.5f ? -1.f : 1.f)) * rn * 0.025f;
            s->ph[0] += f; s->ph[1] += f * 1.47f;
            if (rn > 0.1f) { if (s->ph[0] >= 1.f + r) s->ph[0] = 1.f - s->ph[0]; if (s->ph[1] >= 1.f + r) s->ph[1] = 1.f - s->ph[1]; }
            else { if (s->ph[0] >= 1.f) s->ph[0] -= 1.f; if (s->ph[1] >= 1.f) s->ph[1] -= 1.f; }
            float bl = s->chr, a0 = bl > 0.5f ? 0.6f * 2.f * (1.f - bl) : 0.6f, a1 = bl < 0.5f ? 0.25f * 2.f * bl : 0.25f + 0.35f * (2.f * bl - 1.f);   /* BAL: 0.5 = Plaits */
            float d = -0.1f + sn_dsin(s->ph[0]) * a0 + sn_dsin(s->ph[1]) * a1;
            drum = sn_op_lp(&s->drum_lp, d * s->famp * efs_sqrt(1.f - sp));
        } else if (s->tb == 2) {                        /* FM: a sine carrier, its modulator at 1.47, the index falls with the sweep */
            s->ph[0] += f; s->ph[0] -= (float)(int)s->ph[0];
            s->ph[1] += f * 1.47f; s->ph[1] -= (float)(int)s->ph[1];
            float idx = (0.4f + 2.5f * s->fm) * s->chr * 2.f;                  /* INDEX: 0.5 = as before, right up to twice as deep */
            float nx = s->algo == 2 ? xm * s->nz * 0.5f : 0.f;              /* XXX: X.MOD also lets the wires bend the carrier */
            drum = efs_sin2pi(s->ph[0] + idx * efs_sin2pi(s->ph[1]) * 0.25f + nx) * s->famp * efs_sqrt(1.f - sp) * 0.85f;
        } else {                                        /* SUB: a saw through a resonant low-pass that closes after the hit */
            s->ph[0] += f; if (s->ph[0] >= 1.f) s->ph[0] -= 1.f;
            float x = s->ph[0] * 2.f - 1.f, dt = f;      /* PolyBLEP */
            if (s->ph[0] < dt) { float u = s->ph[0] / dt; x -= u + u - u * u - 1.f; }
            else if (s->ph[0] > 1.f - dt) { float u = (s->ph[0] - 1.f) / dt; x -= u * u + u + u + 1.f; }
            float fc = efs_clamp(f0 * (2.f + 14.f * s->fm + 4.f * s->famp), 0.f, 0.45f);
            sn_svf_set(&s->sublp, fc, 1.6f);
            drum = sn_svf(&s->sublp, x, 0) * s->famp * efs_sqrt(1.f - sp) * 0.8f;
        }
    }
    float shell = sn_softclip(body + ring);
    s->body_z = body + drum; s->ring_z = ring;
    /* NOISE: the snare wires */
    float noise;
    if (s->hold > 0) s->hold--;
    else if (s->cl > 0) s->cl--;
    else if (s->tn == 1) s->nenv *= s->snare_c; else if (s->tn == 0) s->nenv *= s->n8c; else s->nenv *= s->nenv_c;
    if (s->tn == 4) {                                   /* CLAP: bursts of white noise, then the tail (DEC.W) */
        float a;
        if (s->cl > 0) { if (s->clp <= 0) { s->be = 1.f; s->clp = s->clP; } s->clp--; s->be *= s->bc; a = s->be; } else a = s->nenv;
        noise = sn_svf(&s->nbp, 2.f * sn_noise01(&s->rng) - 1.f, 1) * a * efs_sqrt(sp) * 1.6f;
    } else if (s->tn == 5) {                            /* BLACK: pops, dense at the hit and thinning out with the envelope */
        float imp = 0.f;
        if (sn_noise01(&s->rng) < 0.06f * s->nenv) {
            imp = (0.3f + 0.7f * sn_noise01(&s->rng)) * (sn_noise01(&s->rng) < 0.5f ? 1.f : -1.f);
            float fj = efs_clamp(s->bfc * efs_exp2((sn_noise01(&s->rng) - 0.5f) * 2.f), 0.f, 0.45f);   /* each pop moves the ring up to an octave */
            s->nbp.g = sn_tan(fj); s->nbp.h = 1.f / (1.f + s->nbp.r * s->nbp.g + s->nbp.g * s->nbp.g);
        }
        noise = (sn_svf(&s->nbp, imp, 1) * 0.6f + imp * 0.3f) * efs_sqrt(sp) * 1.4f;
    } else if (s->tn == 0) {                                   /* 808: white noise, its own decay, then the high-pass; NOISE = how much */
        float n = 2.f * sn_noise01(&s->rng) - 1.f;
        noise = sn_svf(&s->nbp, n * s->nenv, 2) * s->namt * s->namt * 0.35f;
    } else if (s->tn == 1) {                            /* 909: low-pass and high-pass, the hit's FM burst on top */
        float n = sn_noise01(&s->rng);
        float y = sn_svf(&s->nlp, n, 0); y = y - sn_op_lp(&s->nhp, y);
        noise = (y + 0.1f) * (s->nenv + s->fm) * efs_sqrt(sp);
    } else {                                            /* WHITE / PINK through a wide band-pass */
        float w = 2.f * sn_noise01(&s->rng) - 1.f;
        if (s->tn == 3) { s->pk0 = 0.99765f * s->pk0 + w * 0.0990460f; s->pk1 = 0.96300f * s->pk1 + w * 0.2965164f;
                          s->pk2 = 0.57000f * s->pk2 + w * 1.0526913f; w = (s->pk0 + s->pk1 + s->pk2 + w * 0.1848f) * 0.3f; }
        noise = sn_svf(&s->nbp, w, 1) * s->nenv * 0.5f * efs_sqrt(sp) * 1.4f;
    }
    if (s->tn != 1) noise *= 2.5f;                      /* the same +8 dB as the shell below: Plaits' 808 balance of body and wires (0.118.88) */
    s->nz = noise;
    float out = noise + shell * (1.f - sp) * 2.5f + drum;   /* +8 dB on the shell: level match of the 808 body with the 909 one (measured) */
    out *= env;
    /* DRIVE: an asymmetric tanh, normalised, the offset's DC taken out */
    if (s->drive > 0.001f) {
        float dg = 1.f + 19.f * s->drive * s->drive, b = 0.15f * s->drive;
        float y = (efs_tanh(out * dg + b) - efs_tanh(b)) / (efs_tanh(dg + b) - efs_tanh(b));
        s->dcy = y - s->dcx + 0.9995f * s->dcy; s->dcx = y; out = s->dcy;
    }
    return out;
}
#endif

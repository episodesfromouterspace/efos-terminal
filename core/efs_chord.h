/* EFOS CHORD: engine 8, a poly synth voice in the style of the Juno-60 / 106 that plays a triad
 * which always fits the scale of the track. Own code after the Juno's block diagram (no outside source).
 *
 * Per voice a DCO with saw and pulse (PWM from a slow LFO) and a square sub one octave down;
 * the voices are summed into one 4-pole low-pass with resonance (tanh in the loop, IR3109-like)
 * with its own filter envelope (F.AMT up or down, F.ENV / F.ATK), then the VCA (the track's own envelope) and last the BBD chorus:
 * I = 0.5 Hz, II = 0.83 Hz (deeper), I+II = 9.75 Hz shallow and fast, in stereo (left and right taps
 * in opposite phase). The chorus gives a side signal that the core adds after the track's pan.
 *
 * Knobs on CHORD: PITCH, DECAY (Shift = ATTACK), FILTER = CUTOFF (Shift = F.AMT), TIMBRE = RESO (Shift = PWM),
 * SWEEP = F.ENV (filter decay, Shift = F.ATK), DRIVE = SUB (Shift = CURVE), NOISE = CHORUS off, I, II, I+II
 * (Shift = VOICE: SINGLE, TRIAD, SPREAD, DEEP), LEVEL (Shift = PAN).
 * The UI sends the third and fifth above every pitch-lane step (efs_set_chord), worked out in the scale.
 * Included once by efs_core.c after efs_fx.h. */
#ifndef EFS_CHORD_H
#define EFS_CHORD_H
#include "efs_fx.h"

#define CHORD_ENGINE 7
#define CH_VOICES 3
#define CH_BUF 2048                        /* chorus line: 42 ms at 48 kHz, the taps need under 8 ms */
#define CH_MASK (CH_BUF - 1)

typedef struct {
    float ph[CH_VOICES], sph[CH_VOICES];   /* DCO phase, sub phase (half speed) */
    float mul[CH_VOICES];                  /* frequency ratio of each voice to the root */
    float fbase, gl;                       /* root frequency (Hz) and its glide coefficient */
    float g, k, envd, pw, pwm, sub, hpc;   /* per block: cutoff coefficient, resonance, env depth, pulse width, PWM depth, sub level, HPF */
    float cut;                             /* CUTOFF knob 0..1 */
    float y1, y2, y3, y4, hpz;             /* low-pass ladder and high-pass state */
    float lfo, lfoinc;                     /* PWM LFO */
    int   nv, chorus, voicing;
    float buf[CH_BUF]; int w;              /* chorus delay line */
    float cph, cinc, cmid, cdep, wl, wr, side;
    float amt;                             /* CHORUS AMOUNT (EFOS): 0 = dry, 1 = the Juno's chorus */
    int   wave;                            /* DCO: 0 SAW, 1 PULSE, 2 SAW + PULSE */
    float noise, vph, vinc, vdep, vdel, vage, fkey, drift, dr[CH_VOICES], drt[CH_VOICES], drc;   /* NOISE, vibrato LFO (delay fades it in), F.KEY, DRIFT */
    float iv1[64], iv2[64];                /* third and fifth above the root, per pitch-lane step */
    uint32_t rng;
} Chord;

static inline float ch_blep(float t, float dt) {   /* PolyBLEP step correction */
    if (t < dt) { t /= dt; return t + t - t * t - 1.f; }
    if (t > 1.f - dt) { t = (t - 1.f) / dt; return t * t + t + t + 1.f; }
    return 0.f;
}
static inline float ch_rnd(uint32_t *s) { uint32_t x = *s; x ^= x << 13; x ^= x >> 17; x ^= x << 5; *s = x; return (float)(x >> 8) * (1.f / 16777216.f) * 2.f - 1.f; }

/* m = the 8 macros (0..1); famt = Shift + FILTER, 0.5 = no envelope; xv = VOICE, xp = PWM */
/* the chorus mode: OFF, I, II, I+II (also used by SHARK) */
static void chord_set_chorus(Chord *c, float v, float rate) {
    int ch = (int)(v * 4.f); if (ch > 3) ch = 3; if (ch < 0) ch = 0;
    if (ch != c->chorus) { c->chorus = ch; c->side = 0.f; }
    static const float CHZ[4] = { 0.f, 0.513f, 0.863f, 9.75f }, CMID[4] = { 0.f, 3.5f, 3.5f, 3.2f }, CDEP[4] = { 0.f, 1.85f, 1.95f, 0.35f };
    c->cinc = CHZ[ch] / rate;
    c->cmid = CMID[ch] * 0.001f * rate; c->cdep = CDEP[ch] * 0.001f * rate;
}

/* the DCO page: x = WAVE NOISE HPF VIB VIB.R VIB.D DRIFT F.KEY (0..1) */
static void chord_dco(Chord *c, const float *x, float rate) {
    int w = (int)(x[0] * 3.f); c->wave = w > 2 ? 2 : w < 0 ? 0 : w;
    c->noise = x[1] * x[1];
    static const float HPZ[4] = { 0.f, 120.f, 260.f, 700.f };     /* HPF 0 (flat) .. 3, as the Juno's four positions */
    int h = (int)(x[2] * 4.f); if (h > 3) h = 3; if (h < 0) h = 0;
    c->hpc = h ? 1.f - efs_exp(-6.2831853f * HPZ[h] / rate) : 0.f;
    c->vdep = x[3] * x[3];                                        /* up to a semitone either way */
    c->vinc = (0.3f * efs_exp2(x[4] * 6.f)) / rate;               /* 0.3 .. 19 Hz */
    c->vdel = x[5] * 3.f;                                          /* 0 .. 3 s before the vibrato is full */
    c->drift = x[6]; c->fkey = x[7];
}

static void chord_update(Chord *c, const float *m, float famt, float xv, float xp, float f0, float rate) {
    c->cut = m[2];
    float fc = 30.f * efs_exp2(m[2] * 9.2f);                       /* 30 Hz .. 18 kHz */
    c->g = fc;                                                     /* turned into a coefficient per sample with the envelope */
    c->k = m[3] * 3.6f;                                            /* RESO: up to the edge of self-oscillation */
    c->pw = 0.5f - xp * 0.4f;                                      /* PWM: width 50 % .. 10 % */
    c->pwm = xp * 0.08f;                                           /* and a slow LFO on it */
    c->lfoinc = (0.4f + xp * 2.6f) / rate;
    c->envd = (famt - 0.5f) * 2.f;                                 /* F.AMT: the envelope moves the filter up to 6 octaves up or down */
    c->sub = m[5];                                                 /* SUB level */
    int vc = (int)(xv * 4.f); if (vc > 3) vc = 3;
    c->voicing = vc; c->nv = vc == 0 ? 1 : CH_VOICES;
    chord_set_chorus(c, m[6], rate);
    c->fbase += (f0 - c->fbase) * 0.5f;                            /* glide and pitch moves come in through f0 */
    (void)c->gl;
}

/* a new note: root frequency f, and the triad of pitch-lane step s */
static void chord_trigger(Chord *c, float f, int s) {
    if (s < 0) s = 0; if (s > 63) s = 63;
    float a = c->iv1[s], b = c->iv2[s];
    if (a == 0.f && b == 0.f) { a = 4.f; b = 7.f; }                /* nothing sent yet: a major triad (a note may be below the root) */
    c->fbase = f; c->vage = 0.f;
    switch (c->voicing) {
    case 2:  c->mul[0] = 1.f; c->mul[1] = efs_exp2(b / 12.f); c->mul[2] = efs_exp2((a + 12.f) / 12.f); break;   /* SPREAD: root, fifth, third up */
    case 3:  c->mul[0] = 0.5f; c->mul[1] = efs_exp2(b / 12.f); c->mul[2] = efs_exp2((a + 12.f) / 12.f); break;  /* DEEP: SPREAD with the root an octave down */
    default: c->mul[0] = 1.f; c->mul[1] = efs_exp2(a / 12.f); c->mul[2] = efs_exp2(b / 12.f); break;           /* TRIAD close (and SINGLE: the root) */
    }
}

/* one sample before the VCA; env = the filter envelope 0..1 */
static inline float chord_tick(Chord *c, float env, float rate) {
    float inv = 1.f / rate, x = 0.f;
    c->lfo += c->lfoinc; if (c->lfo >= 1.f) c->lfo -= 1.f;
    float tri = c->lfo < 0.5f ? c->lfo * 4.f - 1.f : 3.f - c->lfo * 4.f;
    float pw = efs_clamp(c->pw + c->pwm * tri, 0.05f, 0.95f);
    float vib = 1.f;
    if (c->vdep > 0.f) {                                           /* VIB: a triangle LFO on the DCO pitch, faded in over VIB.D after each note */
        c->vph += c->vinc; if (c->vph >= 1.f) c->vph -= 1.f;
        float vt = c->vph < 0.5f ? c->vph * 4.f - 1.f : 3.f - c->vph * 4.f;
        float fade = 1.f; if (c->vdel > 0.f) { c->vage += inv; fade = c->vage >= c->vdel ? 1.f : c->vage / c->vdel; }
        vib = efs_exp2(vt * c->vdep * fade / 12.f);
    }
    if (c->drift > 0.f && --c->drc <= 0.f) {                      /* DRIFT: every 20 ms each voice heads for a new random detune, up to 20 cents */
        c->drc = rate * 0.02f;
        for (int v = 0; v < c->nv; v++) c->drt[v] = ch_rnd(&c->rng) * c->drift * c->drift * 20.f;
    }
    for (int v = 0; v < c->nv; v++) {
        if (c->drift > 0.f) c->dr[v] += (c->drt[v] - c->dr[v]) * 0.0004f; else c->dr[v] = 0.f;
        float f = c->fbase * c->mul[v] * vib * (c->dr[v] != 0.f ? efs_exp2(c->dr[v] / 1200.f) : 1.f); if (f > rate * 0.45f) f = rate * 0.45f;
        float dt = f * inv;
        c->ph[v] += dt; if (c->ph[v] >= 1.f) c->ph[v] -= 1.f;
        float p = c->ph[v];
        float saw = 2.f * p - 1.f - ch_blep(p, dt);
        float p2 = p + (1.f - pw); if (p2 >= 1.f) p2 -= 1.f;
        float pul = (p < pw ? 1.f : -1.f) + ch_blep(p, dt) - ch_blep(p2, dt);
        float sdt = dt * 0.5f;
        c->sph[v] += sdt; if (c->sph[v] >= 1.f) c->sph[v] -= 1.f;
        float sp = c->sph[v], sp2 = sp + 0.5f; if (sp2 >= 1.f) sp2 -= 1.f;
        float sq = (sp < 0.5f ? 1.f : -1.f) + ch_blep(sp, sdt) - ch_blep(sp2, sdt);
        float dco = c->wave == 0 ? saw * 0.8f : c->wave == 1 ? pul * 0.75f : saw * 0.55f + pul * 0.45f;
        x += (dco + sq * c->sub * 0.7f) * (v == 0 ? 1.f : 0.85f);
    }
    if (c->noise > 0.f) x += ch_rnd(&c->rng) * c->noise * 0.9f;   /* NOISE: white noise into the filter, as on the Juno */
    x *= c->nv > 1 ? 0.42f : 0.7f;
    /* 4-pole low-pass, cutoff opened by the envelope; F.KEY: the cutoff follows the note (full = 1 octave per octave, around C4) */
    float fc = c->g * efs_exp2(c->envd * env * 6.f) * (c->fkey > 0.f ? efs_exp2(c->fkey * efs_log2(c->fbase / 261.6f)) : 1.f); if (fc > rate * 0.32f) fc = rate * 0.32f;
    float g = 1.f - efs_exp(-6.2831853f * fc * inv);
    float u = efs_tanh(x - c->k * c->y4);
    c->y1 += g * (u - c->y1); c->y2 += g * (c->y1 - c->y2); c->y3 += g * (c->y2 - c->y3); c->y4 += g * (c->y3 - c->y4);
    float y = c->y4 * (1.f + c->k * 0.45f);
    if (c->hpc > 0.f) { c->hpz += c->hpc * (y - c->hpz); y -= c->hpz; }
    return y;
}

/* the BBD chorus after the VCA: returns the middle, leaves the stereo difference in c->side */
static inline float chord_chorus(Chord *c, float x) {
    c->buf[c->w] = x + ch_rnd(&c->rng) * 1e-4f;                    /* a whisper of BBD hiss */
    float y = x;
    if (c->chorus) {
        c->cph += c->cinc; if (c->cph >= 1.f) c->cph -= 1.f;
        float tri = c->cph < 0.5f ? c->cph * 4.f - 1.f : 3.f - c->cph * 4.f;
        float d1 = c->cmid + c->cdep * tri, d2 = c->cmid - c->cdep * tri;
        int n1 = (int)d1, n2 = (int)d2;                              /* delays are always positive */
        float f1 = d1 - (float)n1, f2 = d2 - (float)n2;
        float a1 = c->buf[(c->w - n1) & CH_MASK] * (1.f - f1) + c->buf[(c->w - n1 - 1) & CH_MASK] * f1;
        float a2 = c->buf[(c->w - n2) & CH_MASK] * (1.f - f2) + c->buf[(c->w - n2 - 1) & CH_MASK] * f2;
        c->wl += 0.55f * (a1 - c->wl); c->wr += 0.55f * (a2 - c->wr);    /* BBD: darker than the dry sound */
        y = x * (1.f - 0.25f * c->amt) + (c->wl + c->wr) * 0.375f * c->amt;
        c->side = (c->wl - c->wr) * 0.3f * c->amt;
    } else c->side = 0.f;
    c->w = (c->w + 1) & CH_MASK;
    return y;
}

static void chord_reset(Chord *c) {
    for (int v = 0; v < CH_VOICES; v++) { c->ph[v] = 0.31f * (float)v; c->sph[v] = 0.f; c->mul[v] = 1.f; }
    c->y1 = c->y2 = c->y3 = c->y4 = c->hpz = c->wl = c->wr = c->side = 0.f;
    for (int i = 0; i < CH_BUF; i++) c->buf[i] = 0.f;
    c->nv = CH_VOICES; c->voicing = 1; c->chorus = 1; c->fbase = 220.f; c->amt = 1.f;
    c->wave = 2; c->noise = c->vph = c->vdep = c->vage = c->drift = c->fkey = 0.f; c->vinc = 0.f; c->vdel = 0.f; c->drc = 0.f;
    for (int v = 0; v < CH_VOICES; v++) c->dr[v] = c->drt[v] = 0.f;
}
#endif

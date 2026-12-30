/* EFOS DUST: engine 7, only noise, crackles, pops and odd tones. Own code (no outside source).
 *
 * An exciter of random pops (dust) and a chaotic oscillator (logistic map) feeds four
 * resonators; their sum runs back into the exciter through a soft clipper, so with
 * feedback up they ring, howl and scream but never run away.
 *
 * Knobs on DUST: PITCH = resonator tone, DECAY = how long a hit lasts (full = drone),
 * FILTER as on every engine, Shift + FILTER (COLOR) = SPREAD of the resonators from
 * harmonic to metallic, SHAPE = CHAOS (amount and wildness of the logistic oscillator),
 * SWEEP = DENS (pops per second, 0.5 .. 6000), DRIVE = FDBK (resonator feedback),
 * NOISE and LEVEL as on the other engines. Included once by efs_core.c after efs_fx.h. */
#ifndef EFS_DUST_H
#define EFS_DUST_H
#include "efs_fx.h"

#define DUST_ENGINE 6
#define DUST_RES 4

typedef struct {
    Svf   r[DUST_RES];
    float gain[DUST_RES];
    float dens, chaos, fb, r_log;        /* per block */
    float cx, cy, cph, cinc;             /* chaos: map value, held output, phase, rate */
    float fbz, crk, crk_c;               /* feedback state, crackle tail and its decay */
    uint32_t rng;
} Dust;

static inline float du_rnd(uint32_t *s) { uint32_t x = *s; x ^= x << 13; x ^= x >> 17; x ^= x << 5; *s = x; return (float)(x >> 8) * (1.f / 16777216.f); }

/* harmonic ratios, and metallic ones (free-free bar modes) to slide to with SPREAD */
static const float DU_HARM[DUST_RES] = { 1.f, 2.f, 3.f, 4.f };
static const float DU_METAL[DUST_RES] = { 1.f, 2.756f, 5.404f, 8.933f };

static void dust_update(Dust *d, const float *m, float color, float f0, float rate) {
    float q = 0.80f + 0.195f * m[5];                              /* DRIVE: resonance, then feedback on top */
    for (int k = 0; k < DUST_RES; k++) {
        float ratio = DU_HARM[k] + (DU_METAL[k] - DU_HARM[k]) * color * 1.4f;   /* past metallic at the top */
        float hz = f0 * ratio; if (hz > rate * 0.42f) hz = rate * 0.42f;
        svf_set(&d->r[k], hz, q, rate);
        d->gain[k] = 1.f / (1.f + (float)k * 0.6f);
    }
    d->fb = m[5] * m[5] * 0.9f;
    d->dens = 0.5f * efs_exp2(m[4] * 13.6f) / rate;               /* SWEEP: 0.5 .. 6000 pops per second */
    d->chaos = m[3];
    d->r_log = 3.55f + 0.449f * m[3];                              /* from periodic to fully chaotic */
    d->cinc = f0 * 0.5f / rate;
    d->crk_c = 0.6f + 0.35f * (1.f - m[3]);
}

static void dust_trigger(Dust *d, float vel) {
    d->crk += vel;                                                 /* every hit starts with a pop */
    if (d->cx <= 0.f || d->cx >= 1.f) d->cx = 0.3f + 0.4f * du_rnd(&d->rng);
}

static inline float dust_tick(Dust *d) {
    float ex = 0.f;
    if (du_rnd(&d->rng) < d->dens) d->crk += (du_rnd(&d->rng) * 2.f - 1.f) * (0.4f + 0.6f * du_rnd(&d->rng));
    ex += d->crk; d->crk *= d->crk_c;                              /* short crackle tails */
    d->cph += d->cinc;
    if (d->cph >= 1.f) {                                           /* the logistic map steps at half the tone */
        d->cph -= (float)(int)d->cph;
        d->cx = d->r_log * d->cx * (1.f - d->cx);
        if (d->cx <= 0.f || d->cx >= 1.f) d->cx = 0.5f;
        d->cy = d->cx * 2.f - 1.f;
    }
    ex += d->cy * d->chaos * d->chaos * 0.55f;
    ex += d->fbz * d->fb;
    float y = 0.f, bp;
    for (int k = 0; k < DUST_RES; k++) { svf_tick(&d->r[k], ex, &bp, 0); y += bp * d->gain[k]; }
    d->fbz = efs_tanh(y * 1.5f);
    return efs_tanh(ex * 0.6f + y * 0.6f * (1.f - 0.55f * d->fb));   /* feedback rings louder: give some back */
}

static void dust_reset(Dust *d) {
    for (int k = 0; k < DUST_RES; k++) d->r[k].ic1 = d->r[k].ic2 = 0.f;
    d->fbz = d->crk = d->cy = 0.f; d->cx = 0.4f; d->cph = 0.f;
}
#endif

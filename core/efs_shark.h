/* EFOS SHARK: engine 11, a mono bass in the style of a Moog, named after its sharktooth wave.
 * Own code: a PolyBLEP oscillator that morphs saw > sharktooth > square > narrow pulse, a square sub one octave down,
 * a drive before the filter (the filter rounds the crunch off again) and a 24 dB transistor ladder after
 * Huovilainen's model (tanh in every stage), run at 2x. The filter has its own envelope (the track's F.ENV).
 *
 * Knobs on SHARK: PITCH, DECAY (Shift = ATTACK), FILTER = CUTOFF (Shift = F.AMT, the filter envelope up or down),
 * TIMBRE = RESO (Shift = WAVE), SWEEP = F.ENV (filter decay, Shift = F.ATK), DRIVE = SUB (Shift = CURVE),
 * NOISE = DRIVE (Shift = NOISE level), LEVEL (Shift = PAN).
 * Included once by efs_core.c after efs_chord.h. */
#ifndef EFS_SHARK_H
#define EFS_SHARK_H

#define SHARK_ENGINE 10
#define SH_PEAK 0.8f                         /* where the sharktooth turns from rising to falling */

typedef struct {
    float ph, sph, f;                        /* oscillator and sub phase, frequency (Hz) */
    float cut, k, famt, wave, sub, drv, dnorm, noise;
    float y1, y2, y3, y4;                    /* ladder */
    uint32_t rng;
} Shark;

static Shark shark[EFS_TRACKS];

/* m = the 8 macros (0..1); famt = Shift + FILTER, 0.5 = no envelope; wave and noise = the Shift extras */
static void shark_update(Shark *s, const float *m, float famt, float wave, float noise, float f0) {
    s->cut = 20.f * efs_exp2(m[EFS_FILT] * 9.9f);                     /* 20 Hz .. 19 kHz */
    s->k = m[EFS_SHAPE] * 4.2f;                                       /* RESO: self-oscillates near the top */
    s->famt = (famt - 0.5f) * 2.f;                                    /* -1 .. +1 = -7 .. +7 octaves at the envelope's top */
    s->wave = wave;
    s->sub = m[EFS_DRIVE];
    float d = m[EFS_NOISE];
    s->drv = 1.f + 15.f * d * d;
    s->dnorm = 1.f / efs_tanh(s->drv);
    s->noise = noise;
    s->f += (f0 - s->f) * 0.5f;
}

static void shark_trigger(Shark *s, float f) { s->f = f; }

static inline float sh_blep(float t, float dt) {
    if (t < dt) { t /= dt; return t + t - t * t - 1.f; }
    if (t > 1.f - dt) { t = (t - 1.f) / dt; return t * t + t + t + 1.f; }
    return 0.f;
}
static inline float sh_pulse(float p, float dt, float pw) {
    float p2 = p + (1.f - pw); if (p2 >= 1.f) p2 -= 1.f;
    return (p < pw ? 1.f : -1.f) + sh_blep(p, dt) - sh_blep(p2, dt);
}

/* one sample before the VCA; env = the filter envelope 0..1 */
static inline float shark_tick(Shark *s, float env, float rate) {
    float f = s->f; if (f > rate * 0.45f) f = rate * 0.45f;
    float dt = f / rate;
    s->ph += dt; if (s->ph >= 1.f) s->ph -= 1.f;
    float p = s->ph, w = s->wave * 3.f, x;
    float saw = 2.f * p - 1.f - sh_blep(p, dt);
    float shk = p < SH_PEAK ? -1.f + 2.f * p / SH_PEAK : 1.f - 2.f * (p - SH_PEAK) / (1.f - SH_PEAK);
    if (w < 1.f) x = saw + (shk - saw) * w;                           /* saw > sharktooth */
    else if (w < 2.f) x = shk + (sh_pulse(p, dt, 0.5f) - shk) * (w - 1.f);   /* sharktooth > square */
    else x = sh_pulse(p, dt, 0.5f - 0.42f * (w - 2.f));                /* square > narrow pulse */
    s->sph += dt * 0.5f; if (s->sph >= 1.f) s->sph -= 1.f;
    x = x * 0.7f + sh_pulse(s->sph, dt * 0.5f, 0.5f) * s->sub * 0.6f;
    if (s->noise > 0.f) { uint32_t r = s->rng; r ^= r << 13; r ^= r >> 17; r ^= r << 5; s->rng = r;
        x += ((float)(r >> 8) * (1.f / 8388608.f) - 1.f) * s->noise * 0.5f; }
    x = efs_tanh(x * s->drv) * s->dnorm;                              /* crunch before the filter */
    float fc = s->cut * efs_exp2(s->famt * env * 7.f);
    if (fc > rate * 0.6f) fc = rate * 0.6f; if (fc < 10.f) fc = 10.f;
    float g = 1.f - efs_exp(-6.2831853f * fc / (2.f * rate));         /* the ladder runs twice per sample */
    for (int i = 0; i < 2; i++) {
        float u = efs_tanh(x - s->k * s->y4);
        s->y1 += g * (u - efs_tanh(s->y1));
        s->y2 += g * (efs_tanh(s->y1) - efs_tanh(s->y2));
        s->y3 += g * (efs_tanh(s->y2) - efs_tanh(s->y3));
        s->y4 += g * (efs_tanh(s->y3) - efs_tanh(s->y4));
    }
    return s->y4 * (1.f + s->k * 0.5f);                               /* a ladder thins out with resonance: give some back */
}

static void shark_reset(Shark *s) { s->ph = s->sph = 0.f; s->y1 = s->y2 = s->y3 = s->y4 = 0.f; s->f = 55.f; }
#endif

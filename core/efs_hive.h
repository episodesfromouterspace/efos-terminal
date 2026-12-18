/* EFOS HIVE: engine 12, a swarm of 8 oscillators after the Eowave Quadrantid Swarm (user manual v2):
 * 8 VCO models, SPREAD = the frequency ratio between the 8 VCOs (harmonic for ORGAN and STRING: whole multiples 1..8,
 * inharmonic for the others), CHARACTER per model, a percussive element with its own decay,
 * then two 12 dB filters in series (the first low- or high-pass, the second low-pass) that feed back easily.
 * The spring reverb is the SPRING effect, which a track gets in slot 1 when it turns HIVE.
 * The models, as in the manual:
 *   ORGAN  8 sines                    CHAR = wavefolder
 *   STRING 8 saws                     CHAR = wavefolder
 *   DRONE  8 triangles                CHAR = wavefolder
 *   REED   8 x 2 VCOs, the second slightly detuned (squares here)   CHAR = wavefolder
 *   METAL  8 sines, a 9th one modulates their frequency             CHAR = modulation depth
 *   CHIP   8 squares, an LFO on the pulse width                     CHAR = PWM depth
 *   GRAIN  8 granular generators of sine wavelets                   CHAR = short delay
 *   NOISE  digital pitched noise                                    CHAR = short delay
 * What the manual leaves open (the exact ratios, the REED wave, the METAL ratio, the CHIP LFO rate, the grain size,
 * the short delay time) is chosen by ear.
 * Knobs on HIVE: PITCH (Shift = TUNE), DECAY (ATTACK), FILTER = CUTOFF: left low-pass, right high-pass (F.AMT),
 * TIMBRE = RESO (PERC), SWEEP = F.ENV (F.ATK), DRIVE = SPREAD (CURVE), NOISE = CHAR (ALGO), LEVEL (PAN).
 * Included once by efs_core.c after efs_shark.h. */
#ifndef EFS_HIVE_H
#define EFS_HIVE_H

#define HIVE_ENGINE 11
#define HV_N 8
#define HV_SD 4096                            /* short delay line */

enum { HV_ORGAN, HV_STRING, HV_DRONE, HV_REED, HV_METAL, HV_CHIP, HV_GRAIN, HV_NOISE };
static const float HV_IN[HV_N] = { 0.f, 0.37f, 0.71f, 1.13f, 1.52f, 1.87f, 2.29f, 2.63f };   /* inharmonic spread, octaves */

typedef struct {
    float ph[HV_N], ph2[HV_N], det[HV_N], dr[HV_N], dr_t[HV_N];
    float gw[HV_N], gwait[HV_N], nh[HV_N];   /* GRAIN window phase and wait, NOISE held value */
    float mph, lph, f;
    float spread, chr, cut, reso, famt;
    int   algo;
    float pdec, pe, pph, pclick;              /* percussion: decay coefficient, envelope, phase */
    Svf   f1, f2; float hpmode;
    float sd[HV_SD]; int sw;
    uint32_t rng;
} Hive;

static Hive hive[EFS_TRACKS];

static inline float hv_rnd(Hive *h) { uint32_t x = h->rng; x ^= x << 13; x ^= x >> 17; x ^= x << 5; h->rng = x; return (float)(x >> 8) * (1.f / 16777216.f); }

static void hive_reset(Hive *h) {
    for (int i = 0; i < HV_N; i++) { h->ph[i] = hv_rnd(h); h->ph2[i] = hv_rnd(h); h->det[i] = (hv_rnd(h) - 0.5f) * 0.006f; h->dr[i] = h->dr_t[i] = 0.f; h->gw[i] = 1.f; h->gwait[i] = 0.f; h->nh[i] = 0.f; }
    h->det[0] = 0.f; h->mph = h->lph = 0.f; h->f = 110.f; h->pe = 0.f;
    h->f1.ic1 = h->f1.ic2 = h->f2.ic1 = h->f2.ic2 = 0.f;
    for (int i = 0; i < HV_SD; i++) h->sd[i] = 0.f;
    h->sw = 0;
}

/* m = the 8 macros (0..1); famt = Shift + FILTER, 0.5 = no envelope; perc = Shift + TIMBRE; algo = Shift + NOISE */
static void hive_update(Hive *h, const float *m, float famt, float perc, float algo, float f0, float rate) {
    int a = (int)(algo * 8.f); if (a > 7) a = 7; if (a < 0) a = 0;
    h->algo = a;
    h->spread = m[EFS_DRIVE]; h->chr = m[EFS_NOISE];
    h->cut = m[EFS_FILT]; h->reso = m[EFS_SHAPE]; h->famt = (famt - 0.5f) * 2.f;
    h->pdec = perc > 0.004f ? fall_coef(0.005f + 0.8f * perc * perc, rate) : 0.f;
    h->f += (f0 - h->f) * 0.5f;
    float dmax = a == HV_DRONE ? 0.012f : 0.003f;          /* every VCO wanders a little, DRONE a lot */
    for (int i = 1; i < HV_N; i++) { if (hv_rnd(h) < 0.02f) h->dr_t[i] = (hv_rnd(h) * 2.f - 1.f) * dmax; h->dr[i] += (h->dr_t[i] - h->dr[i]) * 0.05f; }
}

static void hive_trigger(Hive *h, float f) { h->f = f; if (h->pdec > 0.f) { h->pe = 1.f; h->pph = 0.f; h->pclick = 1.f; } }

static inline float hv_fold(float x, float c) {             /* wavefolder: the CHARACTER of the first four models */
    if (c <= 0.f) return x;
    float y = efs_sin2pi(x * (0.25f + c * 1.75f));
    return x + (y - x) * (c < 0.25f ? c * 4.f : 1.f);
}

/* one sample before the VCA; env = the filter envelope 0..1 */
static inline float hive_tick(Hive *h, float env, float rate) {
    float inv = 1.f / rate, x = 0.f, sp = h->spread, c = h->chr;
    int a = h->algo, harm = a == HV_ORGAN || a == HV_STRING;
    float mod = 0.f, pw = 0.5f;
    if (a == HV_METAL) { h->mph += h->f * 1.4142f * inv; h->mph -= (float)(int)h->mph; mod = efs_sin2pi(h->mph) * c * 3.f; }
    if (a == HV_CHIP) { h->lph += 4.7f * inv; if (h->lph >= 1.f) h->lph -= 1.f;
        pw = 0.5f + c * 0.42f * (h->lph < 0.5f ? h->lph * 4.f - 1.f : 3.f - h->lph * 4.f); }
    for (int i = 0; i < HV_N; i++) {
        float r = harm ? 1.f + (float)(int)((float)i * sp + 0.5f) : efs_exp2(sp * HV_IN[i]);   /* harmonic: whole multiples only */
        float f = h->f * r * (1.f + h->det[i] * (1.f - sp * 0.5f) + h->dr[i]);
        if (f > rate * 0.45f) continue;                       /* a VCO above Nyquist stays silent */
        float dt = f * inv;
        h->ph[i] += dt; if (h->ph[i] >= 1.f) h->ph[i] -= 1.f;
        float p = h->ph[i], y;
        switch (a) {
        case HV_ORGAN: y = efs_sin2pi(p) / (0.65f + 0.35f * r); break;
        case HV_STRING: y = 2.f * p - 1.f - sh_blep(p, dt); break;
        case HV_DRONE: y = p < 0.5f ? 4.f * p - 1.f : 3.f - 4.f * p; break;
        case HV_REED: {
            float d2 = dt * 1.007f; h->ph2[i] += d2; if (h->ph2[i] >= 1.f) h->ph2[i] -= 1.f;
            y = (sh_pulse(p, dt, 0.5f) + sh_pulse(h->ph2[i], d2, 0.5f)) * 0.5f; break; }
        case HV_METAL: y = efs_sin2pi(p + mod); break;
        case HV_CHIP: y = sh_pulse(p, dt, pw); break;
        case HV_GRAIN: {                                       /* sine wavelets: 30 ms Hann bursts that start at random */
            if (h->gw[i] < 1.f) { h->gw[i] += inv / 0.03f; float w = efs_sin2pi(h->gw[i] * 0.5f); y = efs_sin2pi(p) * w * w; }
            else { y = 0.f; h->gwait[i] -= inv; if (h->gwait[i] <= 0.f) { h->gw[i] = 0.f; h->gwait[i] = hv_rnd(h) * 0.02f; h->ph[i] = hv_rnd(h); } }
            break; }
        default: {                                             /* NOISE: a new random value every half cycle */
            if (p < dt || (p >= 0.5f && p - dt < 0.5f)) h->nh[i] = hv_rnd(h) * 2.f - 1.f;
            y = h->nh[i]; break; }
        }
        x += y;
    }
    x *= 0.3f;
    if (a <= HV_REED) x = hv_fold(x, c);
    else if (a >= HV_GRAIN) {                                  /* the short delay */
        float d = h->sd[(h->sw - (int)(0.011f * rate)) & (HV_SD - 1)];
        h->sd[h->sw & (HV_SD - 1)] = x + d * 0.6f * c; h->sw++;
        x = x * (1.f - 0.4f * c) + d * c;
    }
    if (h->pe > 1e-4f) {                                       /* PERC: a pitched thump with a click on top */
        float pf = h->f * 2.f * (1.f + 3.f * h->pe * h->pe);
        h->pph += pf * inv; h->pph -= (float)(int)h->pph;
        x += (efs_sin2pi(h->pph) * h->pe + (hv_rnd(h) - 0.5f) * h->pclick) * 0.8f;
        h->pe *= h->pdec; h->pclick *= 0.9f;
    }
    /* two 12 dB filters in series; CUTOFF left = low-pass, right = high-pass for the first; the second is a low-pass */
    float k = h->cut, sh = efs_exp2(h->famt * env * 6.f), f1, f2;
    if (k < 0.47f) { f1 = 20000.f * efs_exp2(-(0.47f - k) / 0.47f * 8.4f) * sh; f2 = f1; h->hpmode = 0.f; }
    else if (k > 0.53f) { f1 = 20.f * efs_exp2((k - 0.53f) / 0.47f * 9.45f) * sh; f2 = 18000.f; h->hpmode = 1.f; }
    else { f1 = 20000.f * (sh < 1.f ? sh : 1.f); f2 = f1; h->hpmode = 0.f; }
    svf_set(&h->f1, f1, h->reso * 0.96f, rate);
    svf_set(&h->f2, f2, h->reso * 0.7f, rate);
    x = efs_tanh(x * 1.3f);                                    /* the filters are driven: high RESO howls but stays bounded */
    float hp, y = svf_tick(&h->f1, x, 0, &hp);
    if (h->hpmode > 0.f) y = hp;
    y = svf_tick(&h->f2, efs_tanh(y), 0, 0);
    return y;
}
#endif

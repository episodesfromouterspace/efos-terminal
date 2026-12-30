/* EFOS HANDS: engine 10, claps from one hand to a crowd. Own code (no outside source).
 *
 * Every hit fires a burst of claps: short noise bursts through two band-passes, one after the other.
 * One clap is a snap, about four in quick succession is the classic drum-machine clap, and
 * up to 40 spread out in time is applause. The last clap leaves a noise tail, and a small room
 * (two damped combs) can ring after it.
 *
 * Knobs on HANDS (v118: the band centre and width are fixed, about 1.4 kHz; the pitch lane still moves it), DECAY = tail,
 * FILTER as on every engine (the one LP / HP filter), SHAPE = HANDS (1 .. 40 claps),
 * SWEEP = SPREAD (gap between claps, or the length of the applause), DRIVE, NOISE = ROOM, LEVEL.
 * Included once by efs_core.c after efs_fx.h; it uses rnd01, rndpm, fall_coef and inv_sr from there. */
#ifndef EFS_HANDS_H
#define EFS_HANDS_H
#include "efs_fx.h"

#define HANDS_ENGINE 9
#define HD_MAX 40
#define HD_C1 1123                         /* room combs: 23 and 31 ms at 48 kHz */
#define HD_C2 1493
#define HD_A1 556                          /* room diffusion: two allpasses after the combs (Freeverb's lengths, public domain), a small reverb, not a tin can (Lef 26 nov) */
#define HD_A2 225

typedef struct {
    Svf   b1, b2;                          /* the clap band and its upper partner */
    float tone, reso, drive, room, tail, hands, spread;   /* per block */
    float on[HD_MAX], gn[HD_MAX];          /* onsets (samples from the hit, ascending) and gains */
    int   n, next;                         /* claps in this hit, the next one to fire */
    float clock;                           /* samples since the hit */
    float burst, bcoef;                    /* the envelope of the clap that sounds now */
    float tl, tcoef;                       /* the tail after the last clap */
    float c1[HD_C1], c2[HD_C2], a1[HD_A1], a2[HD_A2]; int w1, w2, wa1, wa2;
    float z1, z2, rlev;                    /* comb damping, the room's level for the silence check */
    float jump;                            /* each clap nudges the band a little: no two hands sound the same */
    float ainc, aph, ak;                   /* ATTACK (Shift + DECAY): a fade-in over the whole hit, its step, phase and CURVE power */
    float nmix, nk, natk, ndec, ncoef;     /* the noise layer: mix, type (0..1), attack and decay in samples / coefficient */
    Svf   nf; int nfm;                     /* the noise layer's filter: 0 off, 1 low-pass, 2 high-pass */
    float nenv, nvel, nz0, nz1, nz2, nbr, nbk; int nst, ntype;   /* its envelope (nst 1 attack, 2 decay), pink / brown / black state */
    uint32_t rng;
} Hands;

static void hands_reset(Hands *h) {
    h->n = h->next = 0; h->burst = h->tl = h->z1 = h->z2 = h->rlev = 0.f; h->nenv = h->nvel = h->nz0 = h->nz1 = h->nz2 = h->nbr = h->nbk = 0.f; h->nst = 0; h->clock = 0.f; h->jump = 1.f;
    for (int i = 0; i < HD_C1; i++) h->c1[i] = 0.f;
    for (int i = 0; i < HD_C2; i++) h->c2[i] = 0.f;
    for (int i = 0; i < HD_A1; i++) h->a1[i] = 0.f;
    for (int i = 0; i < HD_A2; i++) h->a2[i] = 0.f;
    h->w1 = h->w2 = h->wa1 = h->wa2 = 0;
    h->b1.ic1 = h->b1.ic2 = h->b2.ic1 = h->b2.ic2 = 0.f;
}

static void hands_update(Hands *h, const float *m, float color, float pitch, float lane, float rate, float atk, float curve) {
    h->ainc = atk > 0.0005f ? 1.f / (atk * rate) : 2.f;
    h->ak = efs_exp2((0.5f - curve) * 4.f);                         /* CURVE: 0 = slow start (x^4), 0.5 = linear, 1 = snappy (x^0.25) */
    h->tone = 400.f * efs_exp2(pitch * 3.3f + lane / 12.f);
    h->reso = 0.25f + color * 0.7f;
    float d = m[1];
    h->tail = 0.02f + 2.f * d * d;                                    /* 20 ms .. 2 s */
    h->tcoef = fall_coef(h->tail, rate);
    h->bcoef = fall_coef(0.012f, rate);
    h->drive = 1.f + 9.f * m[5] * m[5];
    h->room = m[6];
    h->hands = m[3]; h->spread = m[4];
    svf_set(&h->b1, h->tone * h->jump, h->reso, rate);
    svf_set(&h->b2, h->tone * 2.1f * h->jump, h->reso * 0.8f, rate);
}

/* the noise layer next to the claps: MIX 0 = only claps; TYPE white, pink, brown or black (sparse pops); ATTACK 0 .. 0.5 s, DECAY 20 ms .. 2.5 s */
static void hands_noise(Hands *h, float mix, float type, float atk, float dec, float flt, float rate) {
    if (flt < 0.47f) { h->nfm = 1; svf_set(&h->nf, 20000.f * efs_exp2(-(0.47f - flt) / 0.47f * 8.4f), 0.2f, rate); }
    else if (flt > 0.53f) { h->nfm = 2; svf_set(&h->nf, 20.f * efs_exp2((flt - 0.53f) / 0.47f * 9.45f), 0.2f, rate); }
    else h->nfm = 0;
    h->nmix = mix; h->ntype = (int)(type * 4.f); if (h->ntype > 3) h->ntype = 3; if (h->ntype < 0) h->ntype = 0;
    h->natk = 0.5f * atk * atk * rate;
    h->ndec = 0.02f + 2.5f * dec * dec; h->ncoef = fall_coef(h->ndec, rate);
}

static void hands_trigger(Hands *h, float vel, float rate) {
    h->nvel = vel; h->nst = h->nmix > 0.f ? 1 : 0; h->nenv = h->natk > 1.f ? 0.f : 1.f; if (h->natk <= 1.f && h->nst) h->nst = 2;
    float hands = h->hands, spread = h->spread;
    int n = 1 + (int)(hands * hands * (HD_MAX - 1));
    if (n > HD_MAX) n = HD_MAX;
    if (n <= 4) {                                                     /* a flam: claps in a row */
        float gap = (0.006f + spread * 0.02f) * rate;
        for (int i = 0; i < n; i++) {
            h->on[i] = i * gap * (1.f + rndpm(&h->rng) * 0.15f);
            h->gn[i] = vel * (i == n - 1 ? 1.f : 0.65f + 0.25f * rnd01(&h->rng));
        }
    } else {                                                          /* a crowd: claps scattered over a window */
        float win = (0.03f + spread * 0.6f) * rate;
        for (int i = 0; i < n; i++) {
            float x = rnd01(&h->rng);
            float o = (i == 0 ? 0.f : x * x * win), g = vel * (0.3f + 0.7f * rnd01(&h->rng));
            int j = i;
            while (j > 0 && h->on[j - 1] > o) { h->on[j] = h->on[j - 1]; h->gn[j] = h->gn[j - 1]; j--; }
            h->on[j] = o; h->gn[j] = g;
        }
    }
    h->n = n; h->next = 0; h->clock = 0.f; h->aph = 0.f;
}

/* one sample; *alive goes to 0 once the claps, the tail and the room have died away */
static inline float hands_tick(Hands *h, float rate, int *alive) {
    while (h->next < h->n && h->clock >= h->on[h->next]) {
        float g = h->gn[h->next];
        if (g > h->burst) h->burst = g;
        if (h->next == h->n - 1) h->tl = g * 0.5f;
        h->jump = 1.f + rndpm(&h->rng) * (h->n > 4 ? 0.18f : 0.06f);
        svf_set(&h->b1, h->tone * h->jump, h->reso, rate);
        svf_set(&h->b2, h->tone * 2.1f * h->jump, h->reso * 0.8f, rate);
        h->next++;
    }
    h->clock += 1.f;
    h->burst *= h->bcoef;
    h->tl *= h->tcoef;
    float env = h->burst + h->tl;
    float w = rndpm(&h->rng) * env, bp1, bp2;
    svf_tick(&h->b1, w, &bp1, 0);
    svf_tick(&h->b2, w, &bp2, 0);
    float x = (bp1 + bp2 * 0.6f) * 2.2f;
    x = efs_tanh(x * h->drive) / efs_sqrt(h->drive) * 2.f;
    float y = x;
    if (h->room > 0.f) {
        float fb = 0.45f + h->room * 0.4f;
        float r1 = h->c1[h->w1], r2 = h->c2[h->w2];
        h->z1 += (r1 - h->z1) * 0.3f; h->z2 += (r2 - h->z2) * 0.3f;   /* darker walls */
        h->c1[h->w1] = x + h->z1 * fb; h->c2[h->w2] = x + h->z2 * fb;
        if (++h->w1 >= HD_C1) h->w1 = 0;
        if (++h->w2 >= HD_C2) h->w2 = 0;
        float r = (r1 + r2) * 0.5f, b;
        b = h->a1[h->wa1]; h->a1[h->wa1] = r + b * 0.5f; r = b - r; if (++h->wa1 >= HD_A1) h->wa1 = 0;
        b = h->a2[h->wa2]; h->a2[h->wa2] = r + b * 0.5f; r = b - r; if (++h->wa2 >= HD_A2) h->wa2 = 0;
        y = x + (r - x * 0.3f) * h->room;
        h->rlev += ((r < 0.f ? -r : r) - h->rlev) * 0.001f;
    } else h->rlev = 0.f;
    if (h->nst) {                                                     /* the noise layer: attack ramp, then an exponential decay */
        float w2 = rndpm(&h->rng), nz;
        if (h->ntype == 0) nz = w2;
        else if (h->ntype == 1) { h->nz0 = 0.99765f * h->nz0 + w2 * 0.0990460f; h->nz1 = 0.96300f * h->nz1 + w2 * 0.2965164f; h->nz2 = 0.57000f * h->nz2 + w2 * 1.0526913f; nz = (h->nz0 + h->nz1 + h->nz2 + w2 * 0.1848f) * 0.5f; }
        else if (h->ntype == 2) { h->nbr = (h->nbr + 0.02f * w2) * (1.f / 1.02f); nz = h->nbr * 4.f; }
        else { h->nbk *= 0.9f; if (rnd01(&h->rng) < 0.004f) h->nbk = rndpm(&h->rng) * 2.f; nz = h->nbk; }
        if (h->nfm) { float hp, lp = svf_tick(&h->nf, nz, 0, &hp); nz = h->nfm == 1 ? lp : hp; }
        if (h->nst == 1) { h->nenv += 1.f / h->natk; if (h->nenv >= 1.f) { h->nenv = 1.f; h->nst = 2; } }
        else { h->nenv *= h->ncoef; if (h->nenv < 1e-4f) { h->nenv = 0.f; h->nst = 0; } }
        y = y * (1.f - 0.6f * h->nmix) + nz * h->nenv * h->nvel * h->nmix * 1.4f;
    }
    if (h->next >= h->n && env < 1e-4f && h->rlev < 1e-4f && !h->nst) *alive = 0;
    if (h->aph < 1.f) { h->aph += h->ainc; if (h->aph > 1.f) h->aph = 1.f; y *= h->aph > 1e-6f ? efs_exp2(h->ak * efs_log2(h->aph)) : 0.f; }
    return y;
}
#endif

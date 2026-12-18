/* EFOS BLACK MATTER: engine 9 (screen name MATTER), ominous, atonal and broken. Own code (no outside source).
 *
 * Six layers, summed and then scraped through a comb with a jumping delay:
 *   VOICE  whispering formant noise: two band-passes that wander between vowels, breathing
 *   CRACK  the black noise of every track (pops through a resonant filter that jumps per pop), here
 *          as one layer; the noise colour BLACK is this layer alone, so BLACK is the lite MATTER
 *   DRIFT  three inharmonic sine partials that drift apart and back, slowly
 *   RUMBLE a sub tone two octaves under PITCH (kept in 25..70 Hz) with brown noise
 *   SCRAPE comb filter, delay 1..18 ms that jumps every 40..400 ms, feedback up to the edge
 *   DROP   tape dropouts: the sound falls away for 10..150 ms
 *   BREAK  broken grains: a 20..120 ms piece of the last output repeats 2..6 times, forward, half speed or backwards
 *
 * Knobs on MATTER: PITCH, DECAY (Shift = ATTACK), FILTER as on every engine (Shift = DRIFT), SHAPE = VOICE
 * (Shift = RUMBLE), SWEEP = CRACK (Shift = DROP), DRIVE = SCRAPE (Shift = BREAK), NOISE and LEVEL as on every
 * engine. The three Shift extras use the same params as CHORD's VOICE / CHORUS / HPF (EFS_CVOICE, CCHOR, CHPF).
 * Included once by efs_core.c after efs_fx.h; it uses Voice, rnd01, rndpm, xr, sr and inv_sr from there. */
#ifndef EFS_MATTER_H
#define EFS_MATTER_H
#include "efs_fx.h"

#define MATTER_ENGINE 8
#define MT_CB 1024                         /* comb line: 21 ms at 48 kHz */
#define MT_GB 8192                         /* grain memory: 170 ms at 48 kHz */

/* ---- the black crackle, shared with the noise colour BLACK ---- */
static void black_coefs(Voice *v, float reso) {
    float fc = efs_clamp(efs_exp2(v->lf), 30.f, sr * 0.45f);
    float g = efs_tanpi(fc * inv_sr);
    v->k = 2.f - 1.96f * reso;
    v->a1 = 1.f / (1.f + g * (g + v->k));
    v->a2 = g * v->a1;
    v->a3 = g * v->a2;
    v->bgain = v->k * 1.5f / (g + 0.002f) * (0.25f + 0.75f * reso);
}
/* one sample: fmod = how far the filter jumps per pop, size = click (0) to plop (1) */
static inline float black_tick(Voice *v, uint32_t *rng, float fmod, float reso, float size) {
    float imp = 0.f;
    if (rnd01(rng) < v->pop_rate * inv_sr) {
        imp = (0.3f + 0.7f * rnd01(rng)) * (xr(rng) & 1u ? 1.f : -1.f);
        v->lf = v->lc + rndpm(rng) * fmod * 3.f;
        black_coefs(v, reso);
    }
    float v3 = imp - v->ic2;
    float v1 = v->a1 * v->ic1 + v->a2 * v3;
    float v2 = v->ic2 + v->a2 * v->ic1 + v->a3 * v3;
    v->ic1 = 2.f * v1 - v->ic1;
    v->ic2 = 2.f * v2 - v->ic2;
    return efs_clamp(v1 * v->bgain, -1.5f, 1.5f) + imp * (1.f - size) * 0.5f;
}

typedef struct {
    Voice bk;                              /* CRACK: only the black-noise fields are used */
    Svf   f1, f2;                          /* VOICE formants */
    float vph, vtg, vcnt, breath, bz;      /* vowel position, its target, samples to the next target, breath */
    float voice, crack, scrape, drift, rumble, drop, brk;   /* knob amounts, per block */
    float dph[3], dr[3], dtg[3];           /* DRIFT: phases, ratios now and their targets */
    float dbase;                           /* DRIFT: base frequency */
    float rph, rinc, rbz, rlz;             /* RUMBLE: sub phase and increment, brown noise, its low-pass */
    float cb[MT_CB]; int cw;               /* SCRAPE comb */
    float cd, ctd, ccnt, cz, cfb;
    float dg, dgt, dcnt;                   /* DROP: gain now, target, samples left in this dropout */
    float gb[MT_GB]; int gw;               /* BREAK: memory of the last output */
    float gpos, grate, glen, gstart; int grep;
    float hit;                             /* the attack of a hit: a burst of breath and noise that fades in about 20 ms */
    uint32_t rng;
} Matter;

static const float MT_DRIFT[3] = { 1.f, 1.4983f, 2.3117f };   /* inharmonic: no fifth, no octave */

static void matter_update(Matter *u, const float *m, float color, float xa, float xb, float xc, float f0, float rate) {
    u->voice = m[3]; u->crack = m[4]; u->scrape = m[5];
    u->drift = color; u->rumble = xa; u->drop = xb; u->brk = xc;
    /* VOICE: vowels between F1 280..850 Hz and F2 700..2400 Hz, a little higher with PITCH */
    float pf = efs_clamp(efs_sqrt(efs_clamp(f0, 30.f, 3000.f) / 220.f), 0.5f, 2.2f);
    float a = u->vph, f1 = (280.f + 570.f * a) * pf, f2 = (2400.f - 1700.f * a * a) * pf;
    svf_set(&u->f1, f1, 0.93f, rate); svf_set(&u->f2, f2, 0.9f, rate);
    /* CRACK: none at 0, then 0.5 .. 360 pops per second */
    Voice *b = &u->bk;
    b->pop_rate = m[4] < 0.02f ? 0.f : 0.5f * efs_exp2(m[4] * 9.5f);
    b->lc = 12.f - m[4] * 2.5f;
    b->lf += (b->lc - b->lf) * 0.02f;
    /* DRIFT: the ratios wander up to about a whole tone away from the base, more with the knob */
    for (int k = 0; k < 3; k++) {
        if (rnd01(&u->rng) < 0.01f) u->dtg[k] = MT_DRIFT[k] * efs_exp2(rndpm(&u->rng) * (0.02f + 0.16f * color));
        u->dr[k] += (u->dtg[k] - u->dr[k]) * 0.004f;
    }
    float sub = efs_clamp(f0 * 0.25f, 25.f, 70.f);
    u->rinc = sub / rate;
    u->dbase = efs_clamp(f0, 40.f, 1500.f) * 0.5f / rate;           /* DRIFT sits an octave under PITCH */
    u->cfb = m[5] * 0.93f;
}

static void matter_trigger(Matter *u, float vel) {
    u->bk.ic1 += vel * 0.4f;                                       /* every hit starts with a crack */
    u->hit = vel; u->breath = 1.f;                                 /* and at once a full breath, so a short DECAY is heard */
    u->vtg = rnd01(&u->rng); u->vcnt = 0.f;                        /* and a fresh vowel */
    if (rnd01(&u->rng) < u->brk * 0.5f && !u->grep) u->grep = -1;   /* sometimes a break right on the hit */
}

static inline float matter_tick(Matter *u, float rate) {
    uint32_t *g = &u->rng;
    /* VOICE */
    if ((u->vcnt -= 1.f) <= 0.f) { u->vtg = rnd01(g); u->vcnt = rate * (0.3f + 1.7f * rnd01(g)); }
    u->vph += (u->vtg - u->vph) * (2.f / rate);
    u->bz += (rnd01(g) - u->bz) * (6.f / rate);                    /* slow breathing */
    u->breath += ((u->bz > 0.5f ? 1.f : 0.25f) - u->breath) * (12.f / rate);
    float w = rndpm(g), bp1, bp2;
    svf_tick(&u->f1, w, &bp1, 0); svf_tick(&u->f2, w, &bp2, 0);
    float vox = (bp1 * u->f1.k + bp2 * u->f2.k * 0.7f) * u->breath * 3.2f;
    /* CRACK */
    float crk = u->crack > 0.02f ? black_tick(&u->bk, g, 0.6f + 0.4f * u->crack, 0.6f, 0.4f) : 0.f;
    /* DRIFT */
    float dft = 0.f;
    if (u->drift > 0.01f) for (int k = 0; k < 3; k++) {
        u->dph[k] += u->dbase * u->dr[k]; if (u->dph[k] >= 1.f) u->dph[k] -= 1.f;
        dft += efs_sin2pi(u->dph[k]) * (k ? 0.3f : 0.4f);
    }
    /* RUMBLE */
    u->rph += u->rinc; if (u->rph >= 1.f) u->rph -= 1.f;
    u->rbz = (u->rbz + 0.02f * w) * (1.f / 1.02f);
    u->rlz += (u->rbz * 4.f - u->rlz) * (180.f / rate);
    float rum = efs_sin2pi(u->rph) * 0.6f + u->rlz * 0.8f;
    u->hit -= u->hit * (50.f / rate);
    float x = vox * (u->voice + u->hit) + crk * 0.8f + dft * u->drift * 0.7f + rum * u->rumble + w * u->hit * 0.5f;
    /* SCRAPE */
    if ((u->ccnt -= 1.f) <= 0.f) { u->ctd = rate * (0.001f + 0.017f * rnd01(g)); u->ccnt = rate * (0.04f + 0.36f * rnd01(g)); }
    u->cd += (u->ctd - u->cd) * 0.02f; if (u->cd < 2.f) u->cd = 2.f;
    float cr = buf_read(u->cb, u->cw, u->cd, MT_CB - 1);
    u->cz += 0.45f * (cr - u->cz);
    u->cb[u->cw & (MT_CB - 1)] = efs_tanh(x + u->cz * u->cfb);
    u->cw++;
    x += u->cz * u->scrape * 1.2f;
    x = efs_tanh(x);
    /* BREAK: a grain of the last output, repeated */
    if (!u->grep && rnd01(g) < u->brk * u->brk * 3.f / rate) u->grep = -1;
    if (u->grep < 0) {                                             /* start one */
        u->glen = rate * (0.02f + 0.1f * rnd01(g)); if (u->glen > MT_GB - 64) u->glen = MT_GB - 64;
        u->gstart = (float)u->gw - u->glen; u->gpos = 0.f;
        float r = rnd01(g); u->grate = r < 0.6f ? 1.f : r < 0.8f ? 0.5f : -1.f;
        u->grep = 2 + (int)(rnd01(g) * 5.f);
    }
    if (u->grep > 0) {
        float p = u->grate > 0.f ? u->gpos : u->glen - u->gpos;
        float e = efs_clamp((u->gpos < u->glen - u->gpos ? u->gpos : u->glen - u->gpos) * (1.f / 64.f), 0.f, 1.f);
        x = buf_read(u->gb, (int)(u->gstart + u->glen) & (MT_GB - 1), u->glen - p, MT_GB - 1) * e;
        u->gpos += u->grate < 0.f ? 1.f : u->grate;
        if (u->gpos >= u->glen) { u->gpos = 0.f; u->grep--; }
    } else { u->gb[u->gw & (MT_GB - 1)] = x; u->gw++; }        /* frozen while it repeats */
    /* DROP */
    if (u->dcnt > 0.f) { u->dcnt -= 1.f; if (u->dcnt <= 0.f) u->dgt = 1.f; }
    else if (rnd01(g) < u->drop * u->drop * 4.f / rate) { u->dgt = rnd01(g) * 0.15f; u->dcnt = rate * (0.01f + 0.14f * rnd01(g)); }
    u->dg += (u->dgt - u->dg) * (u->dgt < u->dg ? 0.02f : 0.004f);
    return x * u->dg;
}

static void matter_reset(Matter *u) {
    Voice *b = &u->bk; unsigned char *c = (unsigned char *)b; for (unsigned i = 0; i < sizeof *b; i++) c[i] = 0;
    b->lf = b->lc = 12.f;
    u->f1.ic1 = u->f1.ic2 = u->f2.ic1 = u->f2.ic2 = 0.f;
    for (int i = 0; i < MT_CB; i++) u->cb[i] = 0.f;
    for (int i = 0; i < MT_GB; i++) u->gb[i] = 0.f;
    u->cz = u->rbz = u->rlz = 0.f; u->cd = u->ctd = 200.f; u->grep = 0; u->dg = u->dgt = 1.f; u->dcnt = 0.f;
    for (int k = 0; k < 3; k++) { u->dr[k] = u->dtg[k] = MT_DRIFT[k]; u->dph[k] = 0.27f * (float)k; }
    u->breath = 0.5f; u->vph = u->vtg = 0.5f; u->hit = 0.f;
}
#endif

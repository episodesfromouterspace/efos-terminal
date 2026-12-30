/* EFOS NOISE: engine 21, a noise instrument (Lef 6 dec). Own code, no outside source (ideas only: Intellijel Cascadia ALT noise,
 * Befaco Noise Plethora (GPL, nothing copied), Make Noise QPAS (a description of the principle)).
 *
 * TYPE.N (12): WHITE PINK BROWN BLACK METAL CRUNCH CRACKLE VINTAGE CLATTER SNAP STATIC ZAP, each with 3 variations (VAR.N).
 * DENS = how often things happen (events per second; the continuous types are chopped into bursts above 0),
 * SIZE = how long one event lasts / rings, RATE = sample-rate reduction, COLOR = tilt (dark .. bright),
 * TUNE = pitch of the resonators (METAL CLATTER SNAP ZAP CRACKLE) or of the tilt pivot.
 * After the generator: one multimode filter (SVF, STEINER, MS20, WASP, POLIVOKS) and a QPAS-style filter
 * (four SVF cores in two pairs, RADIATE spreads their frequencies, shape LP BP HP SMILE), in parallel with the dry sound.
 * The track's amp envelope (v->amp) multiplies the result and also moves both cutoffs (FENV, QENV).
 * Included once by efs_core.c after the other engines; it uses rnd01, rndpm, fall_coef, svf_set, svf_tick from there. */
#ifndef EFS_NOISE_H
#define EFS_NOISE_H
#include "efs_fx.h"

#define NOISE_ENGINE 21
#define NZ_TYPES 12
#define NZ_MODES 6

enum { NZ_WHITE, NZ_PINK, NZ_BROWN, NZ_BLACK, NZ_METAL, NZ_CRUNCH, NZ_CRACKLE, NZ_VINTAGE, NZ_CLATTER, NZ_SNAP, NZ_STATIC, NZ_ZAP };

typedef struct {
    uint32_t rng;
    int   type, var, fmodel;
    float dens, size, rate, col, tune, f, sr;                    /* per block; f = the resonator pitch in Hz */
    float evp, evcoef, tpcoef, tilta, tiltc, rdiv, crdiv, pivot; /* event chance per sample, burst and pop decay, tilt, hold length */
    float fcut, fres, fmorph, fdrv, fenv, fmix, qfrq, qq, qrad, qshp, qin, qenv, qmix;
    /* state */
    float ev, evr, evnew, force;
    float pk0, pk1, pk2, br, br2, bk, wob, wtgt;
    float tlp, rh, rcnt;
    float mph[6], mr[6], mdet[6];
    float rb1[2][NZ_MODES], rb2[2][NZ_MODES], ry1[2][NZ_MODES], ry2[2][NZ_MODES], rg[2][NZ_MODES]; int rbk, rnm;
    int   clleft, nbur; float clwait, nbmax;
    float hold, hcnt, lg, vp, stv; int son;
    float zph, zsw, zcp, arc, hph, velv;
    Svf   spark, mm, q[4];
    float mg, mk, mA1, mA2, mA3, qg[4];
    int   cnt;
    float amp;
} Noise;

static void noise_reset(Noise *n) {
    uint32_t r = n->rng; float *z = (float *)n; (void)z;
    n->ev = n->evr = n->evnew = n->force = 0.f; n->pk0 = n->pk1 = n->pk2 = n->br = n->br2 = n->bk = n->wob = n->wtgt = 0.f;
    n->tlp = n->rh = n->rcnt = 0.f; n->lg = 0.3f; n->hold = n->vp = n->stv = 0.f; n->son = 1; n->hcnt = 0.f;
    n->clleft = n->nbur = 0; n->clwait = 0.f; n->nbmax = 1.f; n->zph = n->zsw = n->zcp = n->arc = n->hph = n->velv = 0.f;
    for (int i = 0; i < 6; i++) { n->mph[i] = rnd01(&n->rng); n->mr[i] = 1.f; n->mdet[i] = 1.f; }
    for (int b = 0; b < 2; b++) for (int i = 0; i < NZ_MODES; i++) n->rb1[b][i] = n->rb2[b][i] = n->ry1[b][i] = n->ry2[b][i] = n->rg[b][i] = 0.f;
    n->rbk = 0; n->rnm = 6; n->crdiv = 1.f; n->rdiv = 1.f; n->cnt = 0; n->amp = 0.f;
    n->spark.ic1 = n->spark.ic2 = n->mm.ic1 = n->mm.ic2 = 0.f; for (int i = 0; i < 4; i++) n->q[i].ic1 = n->q[i].ic2 = 0.f;
    n->rng = r ? r : 0x1234567u;
}

static const float NZ_MR[6] = { 1.f, 1.4833f, 1.7993f, 2.5482f, 2.6325f, 3.9f };      /* the 808 hat squares, relative */
static const float NZ_MODE[3][NZ_MODES] = {
    { 1.f, 1.58f, 2.13f, 2.29f, 2.62f, 3.12f },        /* CLATTER 0: pans, a plate */
    { 1.f, 1.50f, 1.74f, 2.00f, 2.54f, 3.00f },        /* 1: pots, a hollow body */
    { 1.f, 2.756f, 5.404f, 8.933f, 13.34f, 18.64f } }; /* 2: cutlery, a free bar */
static const float NZ_WOOD[NZ_MODES] = { 1.f, 1.83f, 2.9f, 4.1f, 5.3f, 7.0f };         /* SNAP: wood */

/* per block: every param read once */
static void noise_update(Noise *n, const float *p, float f0, float rate) {
    n->sr = rate;
    float ty = p[EFS_NZ_TYPE] * (float)NZ_TYPES; int ti = (int)ty; if (ti > NZ_TYPES - 1) ti = NZ_TYPES - 1; if (ti < 0) ti = 0;
    int vi = (int)(p[EFS_NZ_VAR] * 3.f); if (vi > 2) vi = 2; if (vi < 0) vi = 0;
    n->type = ti; n->var = vi;
    n->dens = p[EFS_NZ_DENS]; n->size = p[EFS_NZ_SIZE]; n->rate = p[EFS_NZ_RATE]; n->col = p[EFS_NZ_COL]; n->tune = p[EFS_NZ_TUNE];
    float f = f0 * efs_exp2((n->tune - 0.5f) * 4.f);
    n->f = efs_clamp(f, 20.f, 8000.f);
    static const float EB[NZ_TYPES] = { 0.5f, 0.5f, 0.5f, 0.5f, 0.f, 0.5f, 2.f, 60.f, 0.3f, 0.3f, 1.f, 0.5f };
    static const float EK[NZ_TYPES] = { 10.f, 10.f, 10.f, 10.f, 0.f, 10.f, 10.f, 6.f, 8.f, 7.f, 8.f, 8.f };
    float hz = EB[ti] * efs_exp2(n->dens * EK[ti]);
    n->evp = hz / rate; if (n->evp > 0.5f) n->evp = 0.5f;
    if (ti == NZ_METAL) n->evp = 0.f;
    float bl = 0.002f * efs_exp2(n->size * 10.f), pl = 0.0002f * efs_exp2(n->size * 8.f);   /* burst length 2 ms .. 2 s, pop length 0.2 .. 51 ms */
    n->evcoef = fall_coef(bl, rate); n->tpcoef = fall_coef(pl, rate);
    if (ti == NZ_CRACKLE || ti == NZ_VINTAGE || ti == NZ_STATIC || ti == NZ_ZAP || ti == NZ_BLACK) n->evcoef = n->tpcoef;
    /* COLOR: a tilt around a pivot (the TUNE moves the pivot when the type has no pitch of its own) */
    float c = (n->col - 0.5f) * 2.f;
    int tuned = ti == NZ_METAL || ti == NZ_CLATTER || ti == NZ_SNAP || ti == NZ_ZAP || ti == NZ_CRACKLE;
    n->pivot = 1000.f * (tuned ? 1.f : efs_exp2((n->tune - 0.5f) * 4.f));
    n->tiltc = c; n->tilta = onepole_c(efs_clamp(n->pivot * (c < 0.f ? efs_exp2(c * 2.f) : 1.f), 20.f, rate * 0.4f), rate);
    n->rdiv = n->rate < 0.01f ? 1.f : efs_exp2(n->rate * 7.5f);
    static const float RT[3] = { 8000.f, 4000.f, 0.f };
    if (ti == NZ_CRUNCH && vi < 2) n->crdiv = rate / RT[vi]; else if (ti != NZ_CRUNCH) n->crdiv = 1.f;
    for (int i = 0; i < 6; i++) n->mr[i] = efs_exp2(efs_log2(NZ_MR[i]) * (0.5f + n->size));
    /* filters */
    n->fmodel = (int)(p[EFS_NZ_FTYP] * 5.f); if (n->fmodel > 4) n->fmodel = 4; if (n->fmodel < 0) n->fmodel = 0;
    n->fcut = 20.f * efs_exp2(p[EFS_NZ_CUT] * 10.f); n->fres = p[EFS_NZ_RES]; n->fmorph = p[EFS_NZ_MORPH]; n->fdrv = p[EFS_NZ_FDRV];
    n->fenv = (p[EFS_NZ_FENV] - 0.5f) * 2.f; n->fmix = p[EFS_NZ_FMIX];
    n->qfrq = 20.f * efs_exp2(p[EFS_NZ_QFRQ] * 10.f); n->qq = p[EFS_NZ_QQ]; n->qrad = p[EFS_NZ_QRAD]; n->qshp = p[EFS_NZ_QSHP];
    n->qin = p[EFS_NZ_QIN]; n->qenv = (p[EFS_NZ_QENV] - 0.5f) * 2.f; n->qmix = p[EFS_NZ_QMIX];
}

static void noise_trigger(Noise *n, float vel) {
    n->ev = 1.f; n->evr = rnd01(&n->rng); n->force = 1.f; n->arc = 0.f; n->amp = vel;
    for (int i = 0; i < 6; i++) n->mdet[i] = 1.f + n->dens * 0.25f * rndpm(&n->rng);
    if (n->type == NZ_CRUNCH && n->var == 2) n->crdiv = n->sr / (1000.f + 11000.f * rnd01(&n->rng));
    n->hcnt = 0.f;
}

/* a bank of decaying sines (two-pole resonators), re-tuned on every event; two banks alternate so the old one rings out */
static void nz_bank(Noise *n, float f, const float *ratio, int nm, float t60, float amp) {
    n->rbk ^= 1; int b = n->rbk; n->rnm = nm;
    for (int i = 0; i < NZ_MODES; i++) {
        if (i >= nm) { n->rg[b][i] = 0.f; continue; }
        float fi = f * ratio[i]; if (fi > n->sr * 0.45f) { n->rg[b][i] = 0.f; continue; }
        float tt = t60 / (1.f + (float)i * 0.35f), r = efs_exp2(-9.9658f / (tt * n->sr)), w = fi / n->sr;
        float cs = efs_sin2pi(w + 0.25f);
        n->rb1[b][i] = 2.f * r * cs; n->rb2[b][i] = -r * r;
        n->rg[b][i] = amp / (1.f + (float)i * 0.6f);
    }
}

static inline float nz_bank_tick(Noise *n, float xin) {
    float y = 0.f;
    for (int b = 0; b < 2; b++) for (int i = 0; i < NZ_MODES; i++) {
        float g = n->rg[b][i]; if (g == 0.f) continue;
        float o = n->rb1[b][i] * n->ry1[b][i] + n->rb2[b][i] * n->ry2[b][i] + (b == n->rbk ? xin * g : 0.f);
        n->ry2[b][i] = n->ry1[b][i]; n->ry1[b][i] = o;
        if (o > -1e-12f && o < 1e-12f) { n->ry1[b][i] = 0.f; n->ry2[b][i] = 0.f; o = 0.f; }
        y += o;
    }
    return y;
}

/* the generator: one raw sample, about +-1 */
static inline float nz_gen(Noise *n) {
    float w = rndpm(&n->rng), x = 0.f; int ti = n->type, vi = n->var, en = n->evnew > 0.5f;
    switch (ti) {
    case NZ_WHITE:
        x = vi == 0 ? w : vi == 1 ? (w + rndpm(&n->rng) + rndpm(&n->rng)) * 0.6f : (rnd01(&n->rng) > 0.6f ? w * 1.7f : 0.f);
        break;
    case NZ_PINK:
        n->pk0 = 0.99765f * n->pk0 + w * 0.0990460f; n->pk1 = 0.96300f * n->pk1 + w * 0.2965164f; n->pk2 = 0.57000f * n->pk2 + w * 1.0526913f;
        x = (n->pk0 + n->pk1 + n->pk2 + w * 0.1848f) * 0.5f;
        if (vi == 1) { if (rnd01(&n->rng) < 0.0004f + n->dens * 0.01f) n->wtgt = rnd01(&n->rng); n->wob += (n->wtgt - n->wob) * 0.003f; x *= 0.25f + 0.9f * n->wob; }
        else if (vi == 2) x = efs_tanh(x * 3.f) * 0.7f;
        break;
    case NZ_BROWN:
        n->br = (n->br + 0.02f * w) * (1.f / 1.02f);
        if (vi == 0) x = n->br * 4.f;
        else if (vi == 1) x = efs_tanh(n->br * 14.f) * 0.8f;
        else { n->br2 = n->br2 * 0.9995f + n->br * 0.02f; x = n->br2 * 40.f; }
        break;
    case NZ_BLACK:
        if (vi == 0) { n->bk *= 0.9f; if (en) n->bk = rndpm(&n->rng) * 2.f; x = n->bk; }
        else if (vi == 1) { x = w * n->ev * n->ev * 1.5f; }
        else { n->br = n->br * 0.9985f + (en ? rndpm(&n->rng) * 0.6f : 0.f); x = n->br; }
        break;
    case NZ_METAL: {
        float sq[6], b = n->f * 2.f;
        for (int i = 0; i < 6; i++) sq[i] = n->mph[i] < 0.5f ? 1.f : -1.f;
        for (int i = 0; i < 6; i++) {
            float fr = b * n->mr[i] * n->mdet[i];
            if (vi == 2) fr += b * 0.6f * n->mr[(i + 1) % 6] * sq[(i + 1) % 6];
            n->mph[i] += fr / n->sr; n->mph[i] -= (float)(int)n->mph[i]; if (n->mph[i] < 0.f) n->mph[i] += 1.f;
        }
        x = vi == 1 ? (sq[0] * sq[1] + sq[2] * sq[3] + sq[4] * sq[5]) * 0.55f : (sq[0] + sq[1] + sq[2] + sq[3] + sq[4] + sq[5]) * 0.3f;
        break; }
    case NZ_CRUNCH: {
        static const float BB[3] = { 8.f, 4.f, 0.f };
        float bits = vi < 2 ? BB[vi] : 1.f + (float)(int)(n->evr * 3.f);
        bits = efs_clamp(bits * (1.4f - n->size * 0.8f), 1.f, 12.f);
        float q = efs_exp2(bits - 1.f), y = w; y = (float)(int)(y * q + (y < 0.f ? -0.5f : 0.5f)) / q;
        x = y; break; }
    case NZ_CRACKLE:
        if (vi == 0) { if (en) { n->ev = 0.3f + 0.7f * n->evr * n->evr; n->bk = rnd01(&n->rng) < 0.5f ? 1.f : -1.f; } x = w * n->ev * 1.4f + w * 0.02f; }
        else if (vi == 1) {
            if (en) { float fr = efs_clamp(n->f * (0.5f + 6.f * rnd01(&n->rng)), 200.f, 12000.f); svf_set(&n->spark, fr, 0.9f + n->size * 0.095f, n->sr); n->vp = rndpm(&n->rng) * 4.f; }
            float bp; svf_tick(&n->spark, n->vp, &bp, 0); n->vp = 0.f; x = bp * 1.5f + w * 0.01f;
        } else {
            int ch = 1 + (int)(n->size * 40.f); n->hcnt -= 1.f;
            if (n->hcnt <= 0.f) { n->lg = 1.f - (1.55f + 0.45f * n->evr) * n->lg * n->lg; if (n->lg > 1.f) n->lg = 1.f; if (n->lg < -1.f) n->lg = -1.f; n->hcnt += (float)ch; }
            x = n->lg * n->ev * 1.2f + w * 0.01f;
        }
        break;
    case NZ_VINTAGE: {
        float imp = en ? (rnd01(&n->rng) < 0.5f ? 1.f : -1.f) * (vi == 1 && rnd01(&n->rng) < 0.05f ? 4.f : 1.f) : 0.f;
        float c = efs_exp2(-n->size * 6.f); n->velv += c * (imp * 2.f - n->velv); x = n->velv;
        if (vi == 1) { n->pk0 = 0.99765f * n->pk0 + w * 0.099f; n->pk1 = 0.963f * n->pk1 + w * 0.2965f; x += (n->pk0 + n->pk1 + w * 0.2f) * 0.06f; }
        else if (vi == 2) { n->hph += 100.f / n->sr; n->hph -= (float)(int)n->hph; x += efs_sin2pi(n->hph) * 0.12f + efs_sin2pi(n->hph * 3.f - (float)(int)(n->hph * 3.f)) * 0.04f; }
        break; }
    case NZ_CLATTER: {
        float xin = 0.f;
        if (en) { float fb = n->f * efs_exp2(n->evr * 2.f - 0.5f); xin = 0.5f + 0.5f * rnd01(&n->rng);
                  nz_bank(n, fb, NZ_MODE[vi], 6, 0.04f * efs_exp2(n->size * 5.f), 0.6f); }
        x = nz_bank_tick(n, xin * (xin > 0.f ? 1.f : 0.f)) + w * n->ev * 0.15f;
        break; }
    case NZ_SNAP: {
        if (en) {
            n->clleft = vi == 0 ? 1 : vi == 1 ? 3 + (int)(rnd01(&n->rng) * 3.f) : 6 + (int)(rnd01(&n->rng) * 6.f);
            n->clwait = 0.f;
        }
        float xin = 0.f;
        if (n->clleft > 0 && n->clwait <= 0.f) {
            float fb = n->f * (vi == 2 ? 0.4f + 0.6f * rnd01(&n->rng) : 0.7f + 0.8f * rnd01(&n->rng)) * 3.f;
            nz_bank(n, fb, NZ_WOOD, 4, 0.01f * efs_exp2(n->size * 5.f), 0.8f);
            n->nbmax = (float)(int)(n->sr * (0.0006f + 0.0015f * rnd01(&n->rng))); n->nbur = (int)n->nbmax;
            n->clleft--; n->clwait = n->sr * (vi == 1 ? 0.003f + 0.022f * rnd01(&n->rng) : 0.005f + 0.035f * rnd01(&n->rng));
        }
        if (n->clwait > 0.f) n->clwait -= 1.f;
        if (n->nbur > 0) { xin = w * ((float)n->nbur / n->nbmax); n->nbur--; }
        x = nz_bank_tick(n, xin) + xin * 0.8f;
        break; }
    case NZ_STATIC:
        if (vi == 0) {
            n->hcnt -= 1.f;
            if (n->hcnt <= 0.f) { n->hold = rndpm(&n->rng); float r = rnd01(&n->rng); n->hcnt += 1.f + r * r * (2.f + n->size * 2000.f); }
            x = n->hold * (0.15f + n->ev);
        } else if (vi == 1) {
            n->hcnt -= 1.f;
            if (n->hcnt <= 0.f) { n->son = rnd01(&n->rng) < 0.25f + 0.65f * n->dens ? 1 : 0; n->stv = rndpm(&n->rng) * 0.5f;
                                  n->hcnt += 1.f + (0.002f + 0.4f * n->size * n->size) * n->sr * (0.2f + 1.6f * rnd01(&n->rng)); }
            x = n->son ? w * 0.6f + n->stv : 0.f;
        } else {
            n->hcnt -= 1.f;
            if (n->hcnt <= 0.f) { n->hold = (float)(int)(rnd01(&n->rng) * 4.f) * 0.5f - 0.75f; n->zcp = 400.f + 3600.f * rnd01(&n->rng); n->son = rnd01(&n->rng) < 0.4f;
                                  n->hcnt += (0.0015f + 0.05f * n->size) * n->sr; }
            n->hph += n->zcp / n->sr; n->hph -= (float)(int)n->hph;
            x = (n->hold * 0.8f + (n->son ? (n->hph < 0.5f ? 0.35f : -0.35f) : 0.f)) * (0.15f + n->ev);
        }
        break;
    case NZ_ZAP: {
        n->zph += n->f / n->sr; n->zph -= (float)(int)n->zph;
        float saw = n->zph * 2.f - 1.f;
        if (vi == 0) { n->arc += (rnd01(&n->rng) - n->arc) * 0.2f; x = (saw * 0.5f + w * 0.5f) * n->arc * 1.8f * (0.25f + 0.75f * n->ev); }
        else if (vi == 1) {
            if (en) n->zsw = 1.f;
            n->zsw *= n->tpcoef;
            n->zcp += (n->f * (1.f + 12.f * n->zsw * n->zsw)) / n->sr; n->zcp -= (float)(int)n->zcp;
            x = efs_sin2pi(n->zcp) * n->zsw + w * n->zsw * 0.25f + saw * 0.06f;
        } else { x = (n->zph < 0.5f ? 1.f : -1.f) * w * (0.3f + 1.2f * n->ev); }
        break; }
    }
    return x;
}

/* the multimode filter: SVF 0, STEINER 1, MS20 2, WASP 3, POLIVOKS 4 */
static inline float nz_mm(Noise *n, float x) {
    Svf *f = &n->mm;
    float gin = 1.f + n->fdrv * 7.f;
    x = efs_tanh(x * gin) * 0.9f;
    float v3 = x - f->ic2, v1 = f->a1 * f->ic1 + f->a2 * v3, v2 = f->ic2 + f->a2 * f->ic1 + f->a3 * v3;
    switch (n->fmodel) {
    case 1: v1 = efs_tanh(v1 * 1.2f) * 0.83f; break;
    case 2: v1 = efs_tanh(v1); v2 = efs_tanh(v2 * 0.8f) * 1.25f; break;
    case 3: v1 = efs_clamp(v1 + 0.04f, -0.7f, 0.7f); v2 = efs_clamp(v2, -0.9f, 0.9f); break;
    case 4: v1 = (efs_tanh(v1 * 1.3f + 0.4f) - 0.38f) * 0.8f; v2 = (efs_tanh(v2 * 1.1f + 0.2f) - 0.2f) * 0.9f; break;
    default: break;
    }
    f->ic1 = 2.f * v1 - f->ic1; f->ic2 = 2.f * v2 - f->ic2;
    if (f->ic1 > -1e-12f && f->ic1 < 1e-12f) f->ic1 = 0.f;
    float k = f->k, lp = v2, bp = v1 * (k > 0.3f ? k : 0.3f), hp = x - k * v1 - v2, o;
    if (n->fmodel == 1) lp += hp * 0.3f * n->fres;                                  /* the Steiner-Parker's high-pass bleed */
    float m = n->fmorph * 3.f;
    if (m < 1.f) o = lp + (bp - lp) * m; else if (m < 2.f) o = bp + (hp - bp) * (m - 1.f); else o = hp + (lp + hp - hp) * (m - 2.f);
    return o;
}

static inline void nz_core(Svf *f, float x, float *lp, float *bp, float *hp) { *lp = svf_tick(f, x, bp, hp); }

static inline float nz_shape(float lp, float bp, float hp, float s) {
    float m = s * 3.f;
    if (m < 1.f) return lp + (bp - lp) * m;
    if (m < 2.f) return bp + (hp - bp) * (m - 1.f);
    return hp + ((lp + hp) * 0.8f - hp) * (m - 2.f);                               /* SMILE: both flanks, a hollow in the middle */
}

static inline float nz_qpas(Noise *n, float x) {
    x = efs_tanh(x * (1.f + n->qin * 6.f)) * 0.9f;
    float lp, bp, hp, y[4];
    float *shp = &n->qshp;
    nz_core(&n->q[0], x, &lp, &bp, &hp); y[0] = nz_shape(lp, bp * 0.4f, hp, *shp);
    nz_core(&n->q[1], y[0], &lp, &bp, &hp); y[1] = nz_shape(lp, bp * 0.4f, hp, *shp);
    nz_core(&n->q[2], x, &lp, &bp, &hp); y[2] = nz_shape(lp, bp * 0.4f, hp, *shp);
    nz_core(&n->q[3], y[2], &lp, &bp, &hp); y[3] = nz_shape(lp, bp * 0.4f, hp, *shp);
    return (y[1] + y[3]) * 0.7f;
}

/* the filter coefficients follow the amp envelope every 16 samples */
static void nz_coef(Noise *n, float amp) {
    float a = efs_clamp(amp, 0.f, 1.f), rate = n->sr;
    float hz = efs_clamp(n->fcut * efs_exp2(n->fenv * 6.f * a), 20.f, rate * 0.45f);
    float g = efs_tanpi(hz / rate), res = n->fres, k;
    switch (n->fmodel) { case 1: k = 2.f - 1.85f * res; break; case 2: k = 1.9f - 2.15f * res; break; default: k = 2.f - 1.9f * res; break; }
    n->mm.k = k; n->mm.a1 = 1.f / (1.f + g * (g + k)); n->mm.a2 = g * n->mm.a1; n->mm.a3 = g * n->mm.a2;
    float q0 = efs_clamp(n->qfrq * efs_exp2(n->qenv * 6.f * a), 20.f, rate * 0.4f);
    static const float OC[4] = { -1.2f, -0.4f, 0.4f, 1.2f };
    for (int i = 0; i < 4; i++) svf_set(&n->q[i], q0 * efs_exp2(OC[i] * n->qrad * 1.6f), n->qq * 0.93f, rate);
}

/* one sample; amp = the voice envelope. Returns the sound without the envelope's own level (the caller multiplies) */
static inline float nzn_tick(Noise *n, float amp) {
    n->evnew = 0.f;
    n->ev *= n->evcoef;
    if (n->force > 0.5f) { n->evnew = 1.f; n->force = 0.f; }
    else if (rnd01(&n->rng) < n->evp) { n->ev = 0.3f + 0.7f * rnd01(&n->rng); n->evr = rnd01(&n->rng); n->evnew = 1.f; }
    float x = nz_gen(n);
    int cont = n->type == NZ_WHITE || n->type == NZ_PINK || n->type == NZ_BROWN || n->type == NZ_CRUNCH;
    if (cont && n->dens > 0.02f) x *= n->ev;                                          /* DENS: the continuous types become bursts */
    if (n->ev < 1e-6f) n->ev = 0.f;
    /* COLOR tilt */
    n->tlp += n->tilta * (x - n->tlp);
    if (n->tiltc < 0.f) x = x * (1.f + n->tiltc) + n->tlp * (-n->tiltc) * 1.6f;
    else if (n->tiltc > 0.f) x = x * (1.f - n->tiltc * 0.7f) + (x - n->tlp) * n->tiltc * 1.2f;
    /* RATE (and the CRUNCH clock): sample and hold */
    float rd = n->rdiv > n->crdiv ? n->rdiv : n->crdiv;
    if (rd > 1.001f) { n->rcnt -= 1.f; if (n->rcnt <= 0.f) { n->rh = x; n->rcnt += rd; } x = n->rh; }
    if ((n->cnt++ & 15) == 0) nz_coef(n, amp);
    float dry = x, mm = 0.f, qp = 0.f;
    float fm = n->fmix, qm = n->qmix;
    if (fm > 0.001f) mm = nz_mm(n, x);
    if (qm > 0.001f) qp = nz_qpas(n, x);
    float wd = fm + qm; if (wd > 1.f) wd = 1.f;
    return dry * (1.f - wd) + mm * fm + qp * qm;
}

#endif

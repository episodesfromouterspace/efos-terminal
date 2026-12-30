/* EFOS THUMP: engine 13, a kick drum with nine algorithms: the eight kick models of Omega
 * (github.com/james-fish/schwung-omega, MIT, James Fish), ported unchanged in core/thump/, and "808" (named "909"
 * before 0.118.164, Lef 25 nov) = the SyntheticBassDrum of Mutable Instruments Plaits (MIT, Emilie Gillet), core/thump/sbd.c.
 * The models keep their own envelopes (pitch sweep, body, click), so THUMP bypasses the track's envelope,
 * FILTER and noise layer; a model takes its parameters as text through its set_param, as in Omega,
 * and only when a knob moved. COLOR stays at Omega's default and the post-kick FX at its first type.
 * Knobs (SHIFT in brackets): PITCH (TUNE), DECAY (SUSTN), SWEEP (ALGO), CLICK (C.DEC),
 * two knobs of the algorithm (two more under SHIFT), DRIVE (C.TONE), LEVEL (PAN).
 * Included once by efs_core.c after the other engines. */
#ifndef EFS_THUMP_H
#define EFS_THUMP_H

#include "thump/omega.h"
extern float omega_pdec;   /* DEC.P for the Omega models (core/thump/dsp_primitives.c) */

#define THUMP_ENGINE 13
#define TH_ALGOS     9
#define TH_N         11                       /* parameters a knob reaches */

float omega_sr = 48000.f;

extern const kick_model_vtable_t g_fm2_vtable, g_fm4_vtable, g_wtr_vtable, g_phy_vtable,
                                 g_hrd_vtable, g_dig_vtable, g_trs_vtable, g_sbd_vtable, g_ana_vtable;
static const kick_model_vtable_t *const TH_VT[TH_ALGOS] = {
    &g_fm2_vtable, &g_fm4_vtable, &g_wtr_vtable, &g_phy_vtable, &g_hrd_vtable, &g_dig_vtable, &g_trs_vtable, &g_sbd_vtable, &g_ana_vtable };

/* the algorithm's own knobs: knob 5, knob 6, SHIFT + 5, SHIFT + 6; TH_ENUM > 0 = a choice of that many */
static const char *const TH_KEY[TH_ALGOS][4] = {
    { PK_FM_RATIO, PK_FM_INDEX, PK_OP2_WAVE, 0 },
    { PK_FM4_OPRATIO, PK_FM4_OPINDEX, PK_FM4_FEEDBACK, PK_FM4_ALGO },
    { PK_WTR_WAVE, PK_WTR_BODYPITCH, PK_WTR_TRANSDEC, PK_WTR_TRANSCOL },
    { PK_PHY_HEADTENS, PK_COLOR, PK_PHY_BEATER, PK_PHY_SHELL },
    { PK_HRD_MIX, PK_HRD_DRIVE, PK_HRD_CRUSH, PK_HRD_SAMPLE },
    { PK_DIG_SAMPLE, PK_DIG_BITDEPTH, PK_DIG_PITCHENV, PK_DIG_WAVEIDX },
    { PK_TRS_TONE, PK_TRS_TDEC, PK_TRS_WTCOL, PK_TRS_CURVE },
    { PK_SBD_TONE, PK_SBD_DIRT, PK_SBD_FMDEC, 0 },
    { PK_ANA_MORPH, PK_ANA_SUBLVL, PK_ANA_SUBDEC, PK_ANA_SAMPLE } };
static const int TH_ENUM[TH_ALGOS][4] = {
    { 0, 0, 3, 0 }, { 0, 0, 0, 4 }, { 0 }, { 0 }, { 0, 0, 0, 3 }, { 0, 0, 0, 3 }, { 0 }, { 0 }, { 0 } };
/* level match to the FM-PERC kick at the web app's defaults (between equal peak and equal loudness) */
static const float TH_GAIN[TH_ALGOS] = { 1.18f, 2.36f, 1.05f, 4.0f, 0.95f, 1.1f, 3.32f, 1.4f, 0.67f };   /* SLAM and BITS for their new defaults, Plaits' kick measured */
/* the shared keys, in the order of Thump.val: knob 2, SHIFT + 2, knob 3, knob 4, SHIFT + 4, SHIFT + 7, knob 7 */
static const char *const TH_COMMON[7] = { PK_LENGTH, PK_SUSTAIN, PK_CURVE, PK_ATTACK, PK_TRS_DEC, PK_TRS_TNE, PK_FX_AMT };

typedef struct {
    bohm_instance_t in;
    int   ok, algo;
    float rate, hz, env, val[TH_N];
    int   n;                                  /* samples since the hit */
    float cenv, ccoef, clp, cg; uint32_t crng; /* EFOS CLICK: a short noise burst on PURE, SLAM, BITS, 909 (ANA), whose own click is a soft thump (Lef 19 nov) */
} Thump;

static Thump thump[EFS_TRACKS];

/* v as Omega's set_param reads it: plain decimals, no exponent */
static void th_fmt(float v, char *b) {
    if (v < 0.f) { *b++ = '-'; v = -v; }
    unsigned long ip = (unsigned long)v, fp = (unsigned long)((v - (float)ip) * 100000.f + 0.5f);
    if (fp >= 100000ul) { ip++; fp -= 100000ul; }
    char d[24]; int k = 0;
    do { d[k++] = (char)('0' + ip % 10ul); ip /= 10ul; } while (ip);
    while (k) *b++ = d[--k];
    *b++ = '.';
    for (unsigned long q = 10000ul; q; q /= 10ul) { *b++ = (char)('0' + fp / q % 10ul); }
    *b = 0;
}

static void th_set(Thump *h, const char *key, float v) {
    char b[32]; th_fmt(v, b); TH_VT[h->algo]->set_param(&h->in, key, b);
}

static void thump_update(int ti, const Track *t, const float *m, float rate) {
    Thump *h = &thump[ti];
    int a = (int)(t->p[EFS_CVOICE] * (float)TH_ALGOS); a = a < 0 ? 0 : a >= TH_ALGOS ? TH_ALGOS - 1 : a;
    omega_sr = rate;
    if (!h->ok || a != h->algo || h->rate != rate) {      /* a fresh model: Omega's priming, then every knob */
        for (unsigned i = 0; i < sizeof h->in.model_state; i++) h->in.model_state[i] = 0;
        h->algo = a; h->rate = rate; h->ok = 1; h->hz = 0.f;
        th_set(h, PK_COLOR, 0.5f); th_set(h, PK_FX_TYPE, 0.f); th_set(h, PK_FILTER_ROUTE, 2.f);
        if (a == 3) th_set(h, PK_PHY_DAMPING, 0.5f);       /* SKIN: DAMPING stays in the middle, DECAY sets the length */
        for (int i = 0; i < TH_N; i++) h->val[i] = -1.f;
    }
    const float v[TH_N] = { m[EFS_DECAY], t->p[EFS_ATTACK], m[EFS_FILT], m[EFS_SHAPE], t->p[EFS_PWM], t->p[EFS_CURVE], m[EFS_NOISE],
                            m[EFS_SWEEP], m[EFS_DRIVE], t->p[EFS_COLOR], t->p[EFS_FATK] };
    for (int i = 0; i < TH_N; i++) {
        float x = efs_clamp(v[i], 0.f, 1.f);
        if (x == h->val[i]) continue;
        h->val[i] = x;
        if (i < 7) { th_set(h, TH_COMMON[i], x); continue; }
        const char *k = TH_KEY[a][i - 7]; int e = TH_ENUM[a][i - 7];
        if (a == 3 && i == 8) x = (50.f * efs_exp2(x * 8.3219f) - 50.f) / 15950.f;   /* TONE turns in octaves: 50 Hz .. 16 kHz */
        if (k) th_set(h, k, e ? (float)(int)(x * (float)(e - 1) + 0.5f) : x);
    }
}

static void thump_trigger(int ti, float hz, float vel) {
    Thump *h = &thump[ti];
    if (!h->ok) return;
    if (hz != h->hz) { h->hz = hz; th_set(h, PK_PITCH, hz); }     /* Omega keeps it within 30..200 Hz */
    int iv = (int)(vel * 127.f + 0.5f); iv = iv < 1 ? 1 : iv > 127 ? 127 : iv;
    TH_VT[h->algo]->trigger(&h->in, 60, iv);
    h->n = 0; h->env = 1.f;
    if (h->algo == 0 || h->algo == 4 || h->algo == 5 || h->algo == 8) {   /* CLICK amount, DEC.C 1..30 ms, TONE.C 500 Hz..16 kHz */
        float ms = 1.f + efs_clamp(h->val[4], 0.f, 1.f) * 29.f, fc = 500.f * efs_exp2(efs_clamp(h->val[5], 0.f, 1.f) * 5.f);
        h->cenv = efs_clamp(h->val[3], 0.f, 1.f) * vel; h->ccoef = efs_exp(-1.f / (ms * 0.001f * h->rate));
        h->cg = 1.f - efs_exp(-6.2831853f * fc / h->rate); h->clp = 0.f; h->crng = 0x9E3779B9u ^ (uint32_t)iv;
    } else h->cenv = 0.f;
}

/* one sample of the kick; *alive = 0 once it has died away */
static inline float thump_tick(int ti, int *alive) {
    Thump *h = &thump[ti];
    if (!h->ok) { *alive = 0; return 0.f; }
    float l, r;
    TH_VT[h->algo]->render(&h->in, &l, &r, 1);
    float a = l < 0.f ? -l : l;
    h->env = a > h->env ? a : h->env * 0.9995f;
    if (h->n < 1 << 30) h->n++;
    if (h->n > (int)(0.03f * h->rate) && h->env < 1e-5f) *alive = 0;
    float c = 0.f;
    if (h->cenv > 1e-4f) {
        uint32_t x = h->crng; x ^= x << 13; x ^= x >> 17; x ^= x << 5; h->crng = x;
        float nz = (float)(int32_t)x * (1.f / 2147483648.f);
        h->clp += h->cg * (nz - h->clp); c = h->clp * h->cenv * 0.6f; h->cenv *= h->ccoef;
        *alive = 1;
    }
    return l * TH_GAIN[h->algo] + c;
}

static void thump_reset(int ti) { thump[ti].ok = 0; thump[ti].env = 0.f; }
#endif

/* sbd.c — THUMP "909": SyntheticBassDrum of Mutable Instruments Plaits (Emilie Gillet, MIT), added by EFOS Terminal,
 * not part of Omega. Plaits' own note on it: "Naive bass drum model (modulated oscillator with FM + envelope).
 * Inadvertently 909-ish." Ported unchanged in its signal flow (FM pulse, distorted sine, transistor VCA, click and
 * attack noise, tone low-pass), with these changes to fit THUMP's knobs and the running rate:
 *  - the per-sample one-pole coefficients of Plaits (48 kHz) are converted to the running rate;
 *  - Plaits ties the transient level to TONE; here CLICK (PK_ATTACK) sets it, so 0.5 = Plaits at TONE 0.5;
 *  - SWEEP (PK_CURVE) = FM envelope amount, SHIFT + 5 (DEC.P) = FM envelope decay, knob 6 = DIRT (dirtiness),
 *    C.DEC (PK_TRS_DEC) = transient decay (0.5 = Plaits' 5 ms), C.TONE (PK_TRS_TNE) = click filter (0.5 = Plaits' 5 kHz);
 *  - SUSTN scales the body (0.5 + 0.5 * sustain) as in the Omega models; the sustain (gate) mode of Plaits is left out;
 *  - DRIVE is the post-kick FX of the Omega models (diode, dry at 0).
 *
 * Plaits: Copyright 2016 Emilie Gillet (emilie.o.gillet@gmail.com).
 * Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation
 * files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy,
 * modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software
 * is furnished to do so, subject to the following conditions:
 * The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES
 * OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE
 * LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR
 * IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */
#include "omega.h"
#include "dsp_primitives.h"
#include "thump_libc.h"

typedef struct {
    float f0, tone, decay, dirt, fm_amt, fm_dec, sustain, tlevel, tdec_v, ctone_v, fx_amt;
    float phase, phase_noise, fm, fm_lp, body_env, body_env_lp, trans_env, trans_env_lp, tone_lp;
    int   body_pw, fm_pw;
    float click_lp, click_hp, nlp, nhp;
    float sg, sr, sh, s1, s2;                  /* stmlib Svf, low-pass, for the click */
    uint32_t rng;
    /* per-sample coefficients, made at control rate */
    float c_fm, c_body, c_trans, c_tone, k_env, k_pn, k_s1, k_s2, k_chp, k_nlp, k_nhp;
    fx_state_t fx;
} sbd_state;

_Static_assert(sizeof(sbd_state) <= 4096, "sbd_state fits model_state");

static float sbd_parse(const char *s) {
    if (!s) return 0.0f;
    float sign = 1.0f; if (*s == '-') { sign = -1.0f; s++; }
    float ip = 0.0f, fp = 0.0f, sc = 0.1f;
    while (*s >= '0' && *s <= '9') { ip = ip * 10.0f + (float)(*s - '0'); s++; }
    if (*s == '.') { s++; while (*s >= '0' && *s <= '9') { fp += (float)(*s - '0') * sc; sc *= 0.1f; s++; } }
    return sign * (ip + fp);
}
static inline float sbd_clamp(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
/* a one-pole coefficient of Plaits (per sample at 48 kHz) at the running rate */
static inline float sbd_k(float k48) { return 1.0f - powf(1.0f - k48, 48000.0f / OMEGA_SR); }
static inline float sbd_semi(float s) { return powf(2.0f, s / 12.0f); }
static inline float sbd_rand(sbd_state *d) { uint32_t x = d->rng ? d->rng : 0x9E3779B9u; x ^= x << 13; x ^= x >> 17; x ^= x << 5; d->rng = x; return (float)(x >> 8) * (1.0f / 16777216.0f); }
static inline float sbd_sine(float ph) { return wt_read(g_sine_table, ph - floorf(ph)); }

static void sbd_coeffs(sbd_state *d) {
    float f0 = d->f0 / OMEGA_SR, decay = d->decay * d->decay, fmd = d->fm_dec * d->fm_dec;
    d->c_fm    = 1.0f - 1.0f / (0.008f * (1.0f + fmd * 4.0f) * OMEGA_SR);
    d->c_body  = 1.0f - 1.0f / (0.02f * OMEGA_SR) * sbd_semi(-decay * 60.0f);
    float tms  = 0.005f * powf(2.0f, (d->tdec_v - 0.5f) * 4.0f);            /* 1.25 .. 20 ms, Plaits 5 ms in the middle */
    d->c_trans = 1.0f - 1.0f / (tms * OMEGA_SR);
    d->c_tone  = sbd_clamp(4.0f * f0 * sbd_semi(d->tone * 108.0f) * (48000.0f / OMEGA_SR), 0.0f, 1.0f);
    d->c_tone  = d->c_tone >= 1.0f ? 1.0f : sbd_k(d->c_tone);
    d->k_env = sbd_k(0.1f); d->k_pn = sbd_k(0.002f); d->k_s1 = sbd_k(0.5f); d->k_s2 = sbd_k(0.1f);
    d->k_chp = sbd_k(0.04f); d->k_nlp = sbd_k(0.05f); d->k_nhp = sbd_k(0.005f);
    float fc = 5000.0f * powf(2.0f, (d->ctone_v - 0.5f) * 4.0f) / OMEGA_SR;   /* 1.25 .. 20 kHz, Plaits 5 kHz in the middle */
    if (fc > 0.45f) fc = 0.45f;
    d->sg = tanf((float)M_PI * fc); d->sr = 1.0f / 2.0f; d->sh = 1.0f / (1.0f + d->sr * d->sg + d->sg * d->sg);
}

static void sbd_set_param(bohm_instance_t *inst, const char *key, const char *val) {
    sbd_state *d = (sbd_state *)inst->model_state;
    float v = sbd_clamp(sbd_parse(val), 0.0f, 1.0f);
    if (d->f0 <= 0.0f) { d->f0 = 50.0f; d->tone = 0.5f; d->decay = 0.5f; d->dirt = 0.3375f; d->fm_amt = 1.0f; d->sustain = 1.0f; d->tlevel = 0.5f; d->tdec_v = 0.5f; d->ctone_v = 0.5f; }
    if      (strcmp(key, PK_PITCH) == 0)      d->f0 = sbd_clamp(sbd_parse(val), 30.0f, 200.0f);
    else if (strcmp(key, PK_LENGTH) == 0)     d->decay = v;
    else if (strcmp(key, PK_SUSTAIN) == 0)    d->sustain = v;
    else if (strcmp(key, PK_CURVE) == 0)      d->fm_amt = v;
    else if (strcmp(key, PK_ATTACK) == 0)     d->tlevel = v;
    else if (strcmp(key, PK_TRS_DEC) == 0)    d->tdec_v = v;
    else if (strcmp(key, PK_TRS_TNE) == 0)    d->ctone_v = v;
    else if (strcmp(key, PK_SBD_TONE) == 0)   d->tone = v;
    else if (strcmp(key, PK_SBD_DIRT) == 0)   d->dirt = v;
    else if (strcmp(key, PK_SBD_FMDEC) == 0)  d->fm_dec = v;
    else if (strcmp(key, PK_FX_AMT) == 0)     { d->fx_amt = v; fx_config(&d->fx, FX_DIODE, v); return; }
    else return;
    sbd_coeffs(d);
}

static void sbd_trigger(bohm_instance_t *inst, int note, int velocity) {
    (void)note;
    sbd_state *d = (sbd_state *)inst->model_state;
    float accent = (float)velocity / 127.0f;
    sbd_coeffs(d);
    d->fm = 1.0f;
    d->body_env = d->trans_env = 0.3f + 0.7f * accent;
    d->body_pw = (int)(OMEGA_SR * 0.001f);
    d->fm_pw = (int)(OMEGA_SR * 0.0013f);
    d->fx.last = 0.0f; d->fx.hold_ctr = 0;
}

/* Plaits DistortedSine and TransistorVCA */
static inline float sbd_dsin(float phase, float pn, float dirt) {
    phase += pn * dirt; phase -= floorf(phase);
    float tri = (phase < 0.5f ? phase : 1.0f - phase) * 4.0f - 1.0f;
    float sine = 2.0f * tri / (1.0f + fabsf(tri));
    return sine + (1.0f - dirt) * (sbd_sine(phase + 0.75f) - sine);
}
static inline float sbd_vca(float s, float gain) { s = (s - 0.6f) * gain; return 3.0f * s / (2.0f + fabsf(s)) + gain * 0.3f; }

static void sbd_render(bohm_instance_t *inst, float *out_l, float *out_r, int frames) {
    sbd_state *d = (sbd_state *)inst->model_state;
    float f0 = d->f0 / OMEGA_SR, dirt = d->dirt * (f0 < 0.125f ? 1.0f - 8.0f * f0 : 0.0f), body_gain = 0.5f + 0.5f * d->sustain;
    for (int n = 0; n < frames; n++) {
        d->phase_noise += d->k_pn * (sbd_rand(d) - 0.5f - d->phase_noise);
        if (d->fm_pw) { --d->fm_pw; d->phase = 0.25f; }
        else {
            d->fm *= d->c_fm;
            float fm = 1.0f + d->fm_amt * 3.5f * d->fm_lp;
            float inc = f0 * fm; d->phase += inc < 0.5f ? inc : 0.5f;
            if (d->phase >= 1.0f) d->phase -= 1.0f;
        }
        if (d->body_pw) --d->body_pw; else { d->body_env *= d->c_body; d->trans_env *= d->c_trans; }
        d->body_env_lp  += d->k_env * (d->body_env - d->body_env_lp);
        d->trans_env_lp += d->k_env * (d->trans_env - d->trans_env_lp);
        d->fm_lp        += d->k_env * (d->fm - d->fm_lp);
        float body = sbd_dsin(d->phase, d->phase_noise, dirt);
        /* click: SLOPE, ONE_POLE high-pass, Svf low-pass; attack noise: band of noise */
        float cin = d->body_pw ? 0.0f : 1.0f, e = cin - d->click_lp;
        d->click_lp += (e > 0.0f ? d->k_s1 : d->k_s2) * e;
        d->click_hp += d->k_chp * (d->click_lp - d->click_hp);
        float x = d->click_lp - d->click_hp;
        float hp = (x - d->sr * d->s1 - d->sg * d->s1 - d->s2) * d->sh, bp = d->sg * hp + d->s1; d->s1 = d->sg * hp + bp;
        float lp = d->sg * bp + d->s2; d->s2 = d->sg * bp + lp;
        d->nlp += d->k_nlp * (sbd_rand(d) - d->nlp);
        d->nhp += d->k_nhp * (d->nlp - d->nhp);
        float transient = lp + (d->nlp - d->nhp);
        float mix = -sbd_vca(body, d->body_env_lp) * body_gain - transient * d->trans_env_lp * d->tlevel;
        d->tone_lp += d->c_tone * (mix - d->tone_lp);
        float s = fx_process(FX_DIODE, d->tone_lp, d->fx_amt, &d->fx);
        out_l[n] = out_r[n] = s;
    }
}

static int sbd_p2_slot_desc(bohm_instance_t *inst, char *buf, int buf_len) { (void)inst; if (buf_len > 0) buf[0] = 0; return 0; }

const kick_model_vtable_t g_sbd_vtable = {
    .name         = "SBD",
    .trigger      = sbd_trigger,
    .render       = sbd_render,
    .set_param    = sbd_set_param,
    .set_p2       = sbd_set_param,
    .p2_slot_desc = sbd_p2_slot_desc,
};

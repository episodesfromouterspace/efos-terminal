/* EFOS GRAIN: the granular mode of Mutable Instruments Clouds, ported to C for the FX slots and the GRAIN send.
 *
 * Ported from clouds/dsp (granular_processor, granular_sample_player, grain, audio_buffer, fx/diffuser,
 * fx/reverb, fx/fx_engine) and stmlib (Svf, SoftLimit), Copyright 2014 Emilie Gillet, MIT License:
 *
 *   Permission is hereby granted, free of charge, to any person obtaining a copy of this software and
 *   associated documentation files (the "Software"), to deal in the Software without restriction,
 *   including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense,
 *   and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so,
 *   subject to the following conditions:
 *   The above copyright notice and this permission notice shall be included in all copies or substantial
 *   portions of the Software.
 *   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT
 *   LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO
 *   EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
 *   WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
 *   SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 *
 * Mono in (as Clouds in mono mode, 40 grains), stereo out. Like the module, the effect itself runs at 32 kHz:
 * the input is resampled down to 32 kHz and the output back up to the running rate (windowed-sinc filters at 14.5 kHz,
 * the band of the module's codec), so every delay, grain and coefficient has the module's own value (k = 1).
 * The record buffer keeps 16-bit samples (59392 of them in mono, as on the module) and the reverb its 12-bit memory.
 * Work is done in blocks of 32 samples, so the effect is 32 samples (at 32 kHz) plus the resampling filters late. */
#ifndef EFS_CLOUDS_H
#define EFS_CLOUDS_H
#include "efs_math.h"

#define CL_GRAINS 40
#define CL_BLOCK 32
#define CL_TAIL 8                       /* samples mirrored past the end of the record buffer for interpolation */
#define CL_XFADE 256                    /* crossfade when recording resumes after FREEZE */
#define CL_DIF 8192                     /* diffuser memory (floats), enough up to 96 kHz */
#define CL_REV 65536                    /* reverb memory (12-bit words), enough up to 96 kHz */
#define CL_SR 32000.f                   /* the module's sample rate */
#define CL_MONO 59392                   /* the module's record buffer in mono, 16-bit: 118784 bytes */
#define CL_WD 32                        /* half width of the down filter, in samples at the running rate */
#define CL_WU 24                        /* half width of the up filter, in samples at 32 kHz */
#define CL_PH 512                       /* table steps per sample */
#define CL_RS 128                       /* resampler rings (power of two) */

typedef struct {
    int active, quality, pre;
    int32_t first, width; uint32_t phase, inc;
    float esm, eslope, eph, einc, gl, gr;
} ClGrain;

typedef struct { float g, r, h, s1, s2; } ClSvf;

typedef struct {
    /* the knobs, 0..1; pitch in semitones */
    float position, size, pitch, density, texture, dry_wet, spread, feedback, reverb;
    float prnd;                         /* EFOS: random pitch per grain, up to +- this many semitones (0 = as on the module) */
    int   freeze;
    /* record buffer (16-bit values kept as float) */
    float *buf; int32_t bsize, head; int xf; float tail[CL_XFADE];
    /* granular player */
    ClGrain g[CL_GRAINS];
    int   avail[CL_GRAINS];
    float ngr, gnorm, hint, phasor;
    /* processor */
    float k;                             /* rate / 32000 */
    float freeze_lp, dw;
    ClSvf fbf[2];
    float in[CL_BLOCK], outl[CL_BLOCK], outr[CL_BLOCK], fbl[CL_BLOCK], fbr[CL_BLOCK], env[CL_BLOCK];
    float yl[CL_BLOCK], yr[CL_BLOCK];
    int   n;                             /* position in the current block */
    /* diffuser and reverb */
    float dif[CL_DIF]; int dw_ptr; int dlen[8], dbase[8];
    int16_t rev[CL_REV]; int rw_ptr; int rlen[10], rbase[10];
    float lfo_ph[2], lfo_inc[2], lfo_v[2], lp1, lp2;
    /* per-rate coefficients */
    float c_gn, c_frz, c_up, c_down;
    uint32_t rng;
    /* NEBULA engine only: the playback mode, a hit this block, the state of the other modes (0 = GRANULAR only) */
    int mode, prev_mode, trigger;
    struct ClModes *mx;
    /* resampling between the running rate (hr) and 32 kHz */
    float hr, r;                         /* r = hr / 32000 */
    float din[CL_RS], uol[CL_RS], uor[CL_RS];
    int   ni, no;                        /* samples written into din (running rate) and uol/uor (32 kHz) */
    double dt, ut;                       /* when the next 32 kHz sample is taken (running-rate units) and where the next output reads (32 kHz units) */
} Clouds;

static inline float cl_soft(float x) { return x * (27.f + x * x) / (27.f + 9.f * x * x); }
static inline float cl_clip(float x) { return x < -3.f ? -1.f : x > 3.f ? 1.f : cl_soft(x); }
static inline float cl_q16(float x) {             /* store as a 16-bit sample */
    float s = x * 32767.f; if (s > 32767.f) s = 32767.f; else if (s < -32768.f) s = -32768.f;
    return (float)(int32_t)s * (1.f / 32768.f);
}
/* a one-pole step made at 32 kHz, at the running rate: 1 - (1 - c)^(1 / k) */
static float cl_coef(float c, float k) {
    float ln;
    if (c < 0.3f) { float t = c; ln = 0.f; for (int i = 1; i <= 14; i++) { ln -= t / (float)i; t *= c; } }
    else ln = efs_log2(1.f - c) * 0.6931472f;
    return 1.f - efs_exp(ln / k);
}

static inline void cl_svf_hp(ClSvf *f, float fc) {           /* stmlib Svf, FREQUENCY_FAST, Q = 1 */
    const float a = 3.260e-01f * 31.00627668f, b = 1.823e-01f * 306.0196848f;
    float f2 = fc * fc; f->g = fc * (3.14159265f + f2 * (a + b * f2)); f->r = 1.f; f->h = 1.f / (1.f + f->r * f->g + f->g * f->g);
}
static inline float cl_svf_hp_tick(ClSvf *f, float in) {
    float hp = (in - f->r * f->s1 - f->g * f->s1 - f->s2) * f->h, bp = f->g * hp + f->s1;
    f->s1 = f->g * hp + bp; float lp = f->g * bp + f->s2; f->s2 = f->g * bp + lp;
    return hp;
}

static void cl_init(Clouds *c, float *buf, int32_t bsize, float rate, uint32_t seed) {
    float *b = buf; uint32_t r = seed;
    for (unsigned i = 0; i < sizeof *c; i++) ((char *)c)[i] = 0;
    if (bsize > CL_MONO + CL_TAIL) bsize = CL_MONO + CL_TAIL;
    c->buf = b; c->bsize = bsize - CL_TAIL; c->rng = r;
    for (int i = 0; i < bsize; i++) b[i] = 0.f;
    c->hr = rate; c->r = rate / CL_SR;
    c->dt = (double)CL_WD; c->ut = -(double)CL_WD / (double)c->r - (double)CL_WU - 2.0;
    rate = CL_SR;                        /* from here on everything is the module at 32 kHz */
    c->k = 1.f;
    c->gnorm = 1.f; c->hint = 1024.f * c->k; c->dw = 0.f;
    for (int i = 0; i < CL_GRAINS; i++) c->g[i].eph = 2.f;
    static const int DL[8] = { 126, 180, 269, 444, 151, 205, 245, 405 };
    static const int RL[10] = { 113, 162, 241, 399, 1653, 2038, 3411, 1913, 1663, 4782 };
    int base = 0;
    for (int i = 0; i < 8; i++) { c->dlen[i] = (int)((float)DL[i] * c->k + 0.5f); c->dbase[i] = base; base += c->dlen[i] + 1; }
    base = 0;
    for (int i = 0; i < 10; i++) { c->rlen[i] = (int)((float)RL[i] * c->k + 0.5f); c->rbase[i] = base; base += c->rlen[i] + 1; }
    c->lfo_inc[0] = 0.5f / rate; c->lfo_inc[1] = 0.3f / rate;
    c->c_gn = cl_coef(0.01f, c->k);
    c->c_frz = cl_coef(0.0005f, c->k);
    c->c_up = cl_coef(0.9f, c->k); c->c_down = cl_coef(0.2f, c->k);
}

/* ---------- record buffer ---------- */
static inline void cl_write(Clouds *c, float in) {
    float s = cl_q16(in);
    c->buf[c->head] = s;
    if (c->head < CL_TAIL) c->buf[c->head + c->bsize] = s;
    if (++c->head >= c->bsize) c->head = 0;
}
static void cl_write_fade(Clouds *c, const float *in, int n, int write) {
    if (!write) {                        /* keep recording a little to crossfade with when recording resumes */
        for (int i = 0; i < n && c->xf < CL_XFADE; i++) c->tail[c->xf++] = cl_q16(in[i]);
        return;
    }
    for (int i = 0; i < n; i++) {
        float s = in[i];
        if (c->xf) {
            --c->xf;
            int ti = CL_XFADE - c->xf; if (ti > CL_XFADE - 1) ti = CL_XFADE - 1;
            s += (c->tail[ti] - s) * ((float)c->xf * (1.f / (float)CL_XFADE));
        }
        cl_write(c, s);
    }
}
static inline float cl_read(const Clouds *c, int32_t i, uint32_t frac, int q) {
    if (i >= c->bsize) i -= c->bsize;
    const float *b = c->buf;
    float t = (float)frac * (1.f / 65536.f);
    if (q == 0) return b[i];
    if (q == 1) return b[i] + (b[i + 1] - b[i]) * t;
    float xm1 = b[i], x0 = b[i + 1], x1 = b[i + 2], x2 = b[i + 3];        /* Laurent de Soras' Hermite */
    float cc = (x1 - xm1) * 0.5f, v = x0 - x1, w = cc + v, a = w + v + (x2 - x0) * 0.5f, bn = w + a;
    return (((a * t) - bn) * t + cc) * t + x0;
}

/* ---------- grains ---------- */
static void cl_grain_start(ClGrain *g, int pre, int32_t bsize, int32_t start, int32_t width, uint32_t inc,
                           float shape, float gl, float gr, int q) {
    g->pre = pre; g->width = width;
    g->first = (start + bsize) % bsize;
    g->inc = inc; g->phase = 0;
    g->eph = 0.f; g->einc = 2.f / (float)width;
    if (shape >= 0.5f) { g->esm = (shape - 0.5f) * 2.f; g->eslope = 0.f; }
    else { g->esm = 0.f; g->eslope = 0.5f / (shape + 0.01f); }
    g->active = 1; g->gl = gl; g->gr = gr; g->quality = q;
}

static void cl_grain_add(Clouds *c, ClGrain *g, float *l, float *r, int n) {
    if (!g->active) return;
    int o = 0;
    while (g->pre && o < n) { o++; g->pre--; }
    float *e = c->env; int m = n - o, k = 0;
    {   float ph = g->eph;                                       /* render the envelope */
        for (; k < m; k++) {
            float gain = ph >= 1.f ? 2.f - ph : ph;
            if (g->esm != 0.f) {
                if (g->quality == 2) {
                    float wi = 0.5f - 0.5f * efs_sin2pi(gain * 0.5f + 0.25f);      /* the window table: 1 - (cos(pi x) + 1) / 2 */
                    gain += g->esm * (wi - gain);
                }
            } else if (g->quality >= 1) { gain *= g->eslope; if (gain >= 1.f) gain = 1.f; }
            ph += g->einc;
            if (ph >= 2.f) { e[k] = -1.f; break; }
            e[k] = gain;
        }
        g->eph = ph; }
    uint32_t ph = g->phase;
    for (int j = 0; j < m; j++) {
        float gain = e[j];
        if (gain == -1.f) { g->active = 0; break; }
        float s = cl_read(c, g->first + (int32_t)(ph >> 16), ph & 65535u, g->quality) * gain;
        l[o + j] += s * g->gl; r[o + j] += s * g->gr;
        ph += g->inc;
    }
    g->phase = ph;
}

static void cl_schedule(Clouds *c, ClGrain *g, int pre, int32_t head, int q, float shape) {
    float size = 1024.f * efs_exp2(4.f * c->size);
    size = (float)(int)size * c->k;                              /* lut_grain_size, in samples at the running rate */
    float pt = c->pitch + (c->prnd > 0.f ? (rnd01(&c->rng) * 2.f - 1.f) * c->prnd : 0.f);
    float ratio = efs_exp2(pt * (1.f / 12.f)), inv = 1.f / ratio;
    float pan = 0.5f + c->spread * (rnd01(&c->rng) - 0.5f);
    float gl = efs_sin2pi(pan * 0.25f), gr = efs_sin2pi(pan * 0.25f + 0.25f);
    if (ratio > 1.f) { float mx = (float)c->bsize * 0.25f * inv; if (size > mx) size = mx; }
    float eat = size * ratio, avail = (float)c->bsize - eat - size;
    int32_t w = (int32_t)size & ~1; if (w < 2) w = 2;
    int32_t start = head - (int32_t)(c->position * avail + eat);
    cl_grain_start(g, pre, c->bsize, start, w, (uint32_t)(ratio * 65536.f), shape, gl, gr, q);
    c->hint += 0.1f * (size - c->hint);
}

static void cl_play(Clouds *c, float overlap_in, int det, float shape, float *l, float *r, int n, int trig) {
    float overlap = overlap_in * overlap_in * overlap_in;
    float target = (float)CL_GRAINS * overlap;
    float p = target > 0.f ? target / c->hint : 0.f, space = target > 0.f ? c->hint / target : 1e30f;
    if (det) p = -1.f; else c->phasor = -1000.f;
    int na = 0;
    for (int i = 0; i < CL_GRAINS; i++) if (!c->g[i].active) c->avail[na++] = i;
    for (int t = 0; t < n; t++) {
        c->phasor += 1.f;
        int seed = (rnd01(&c->rng) < p && target > c->ngr) || c->phasor >= space || trig;
        if (na && seed) {
            --na;
            cl_schedule(c, &c->g[c->avail[na]], t, c->head - n + t, na < 3 * CL_GRAINS / 4 ? 1 : 2, shape);
            c->phasor = 0.f; trig = 0;
        }
    }
    for (int i = 0; i < n; i++) l[i] = r[i] = 0.f;
    for (int i = 0; i < CL_GRAINS; i++) cl_grain_add(c, &c->g[i], l, r, n);
    float act = (float)(CL_GRAINS - na), err = act - c->ngr;
    c->ngr += (err > 0.f ? c->c_up : c->c_down) * err;
    float gn = c->ngr > 2.f ? 1.f / efs_sqrt(c->ngr - 1.f) : 1.f;
    float wg = efs_clamp(1.f + 2.f * shape, 1.f, 2.f);
    gn *= 1.f + (wg - 1.f) * overlap_in;
    for (int i = 0; i < n; i++) { c->gnorm += c->c_gn * (gn - c->gnorm); l[i] *= c->gnorm; r[i] *= c->gnorm; }
}

/* ---------- diffuser: 4 allpasses per side, float memory ---------- */
static void cl_diffuse(Clouds *c, float *l, float *r, int n, float amount) {
    const float kap = 0.625f; const int M = CL_DIF - 1;
    for (int s = 0; s < n; s++) {
        if (--c->dw_ptr < 0) c->dw_ptr += CL_DIF;
        int w = c->dw_ptr;
        for (int side = 0; side < 2; side++) {
            float acc = side ? r[s] : l[s];
            for (int a = 0; a < 4; a++) {
                int d = side * 4 + a;
                float rd = c->dif[(w + c->dbase[d] + c->dlen[d] - 1) & M];
                acc += rd * kap;
                c->dif[(w + c->dbase[d]) & M] = acc;
                acc = acc * -kap + rd;
            }
            if (side) r[s] += amount * (acc - r[s]); else l[s] += amount * (acc - l[s]);
        }
    }
}

/* ---------- reverb: Griesinger / Dattorro topology, 12-bit memory ---------- */
static inline float cl_rd(const Clouds *c, int i) { return (float)c->rev[i & (CL_REV - 1)] * (1.f / 4096.f); }
static inline void cl_wr(Clouds *c, int i, float v) {
    int32_t q = (int32_t)(v * 4096.f); if (q > 32767) q = 32767; else if (q < -32768) q = -32768;
    c->rev[i & (CL_REV - 1)] = (int16_t)q;
}
static inline float cl_interp(const Clouds *c, int line, float off) {
    int oi = (int)off; float of = off - (float)oi;
    int b = c->rw_ptr + oi + c->rbase[line];
    float a = cl_rd(c, b), d = cl_rd(c, b + 1);
    return a + (d - a) * of;
}
static void cl_reverb(Clouds *c, float *l, float *r, int n, float amount, float krt, float kap, float gain, float klp) {
    float lp1 = c->lp1, lp2 = c->lp2, k = c->k;
    for (int s = 0; s < n; s++) {
        if (--c->rw_ptr < 0) c->rw_ptr += CL_REV;
        for (int q = 0; q < 2; q++) {                            /* the LFOs move every 32 samples at 32 kHz */
            c->lfo_ph[q] += c->lfo_inc[q]; if (c->lfo_ph[q] >= 1.f) c->lfo_ph[q] -= 1.f;
            c->lfo_v[q] = 0.5f + 0.5f * efs_sin2pi(c->lfo_ph[q] + 0.25f);
        }
        int w = c->rw_ptr;
#define TAILI(i) (w + c->rbase[i] + c->rlen[i] - 1)
#define HEADI(i) (w + c->rbase[i])
        float acc, prev, wet, apout;
        /* smear AP1 inside the loop */
        acc = cl_interp(c, 0, 10.f * k + 60.f * k * c->lfo_v[0]);
        cl_wr(c, HEADI(0) + (int)(100.f * k), acc); acc = 0.f;
        acc = (l[s] + r[s]) * gain;
        for (int a = 0; a < 4; a++) {                            /* four input allpasses */
            prev = cl_rd(c, TAILI(a)); acc += prev * kap;
            cl_wr(c, HEADI(a), acc); acc = acc * -kap + prev;
        }
        apout = acc;
        /* main loop, first half */
        acc = apout + cl_interp(c, 9, 4680.f * k + 100.f * k * c->lfo_v[1]) * krt;
        lp1 += klp * (acc - lp1); acc = lp1;
        prev = cl_rd(c, TAILI(4)); acc += prev * -kap; cl_wr(c, HEADI(4), acc); acc = acc * kap + prev;
        prev = cl_rd(c, TAILI(5)); acc += prev * kap;  cl_wr(c, HEADI(5), acc); acc = acc * -kap + prev;
        cl_wr(c, HEADI(6), acc); acc *= 2.f;
        wet = acc;
        l[s] += (wet - l[s]) * amount;
        /* second half */
        acc = apout + cl_rd(c, TAILI(6)) * krt;
        lp2 += klp * (acc - lp2); acc = lp2;
        prev = cl_rd(c, TAILI(7)); acc += prev * kap;  cl_wr(c, HEADI(7), acc); acc = acc * -kap + prev;
        prev = cl_rd(c, TAILI(8)); acc += prev * -kap; cl_wr(c, HEADI(8), acc); acc = acc * kap + prev;
        cl_wr(c, HEADI(9), acc); acc *= 2.f;
        wet = acc;
        r[s] += (wet - r[s]) * amount;
#undef TAILI
#undef HEADI
    }
    c->lp1 = lp1; c->lp2 = lp2;
}

#include "efs_clouds_modes.h"

/* a switch to or from SPECTRAL starts from silence, as on the module */
static void cl_mode_reset(Clouds *c) {
    ClModes *m = c->mx; uint32_t lcg = m->lcg;
    for (int i = 0; i < c->bsize + CL_TAIL; i++) c->buf[i] = 0.f;
    c->head = 0; c->xf = 0;
    for (int i = 0; i < CL_GRAINS; i++) { c->g[i].active = 0; c->g[i].eph = 2.f; }
    for (int i = 0; i < CL_DIF; i++) c->dif[i] = 0.f;
    for (int i = 0; i < CL_REV; i++) c->rev[i] = 0;
    for (int i = 0; i < CL_BLOCK; i++) c->fbl[i] = c->fbr[i] = 0.f;
    c->fbf[0].s1 = c->fbf[0].s2 = c->fbf[1].s1 = c->fbf[1].s2 = 0.f;
    c->lp1 = c->lp2 = 0.f;
    cl_modes_init(m, lcg);
}

/* ---------- one block ---------- */
static void cl_block(Clouds *c) {
    const int n = CL_BLOCK;
    float *in = c->in, *ol = c->outl, *orr = c->outr;
    float dry[CL_BLOCK];
    ClModes *m = c->mx;
    int mode = m ? c->mode : CL_GRANULAR;
    if (m && mode != c->prev_mode) {
        int spec = mode == CL_SPECTRAL || c->prev_mode == CL_SPECTRAL;
        if (spec) cl_mode_reset(c);
        else { for (int i = 0; i < 2; i++) { m->lp[i].s1 = m->lp[i].s2 = m->hp[i].s1 = m->hp[i].s2 = 0.f; }
               for (int i = 0; i < CL_PS; i++) m->psl[i] = m->psr[i] = 0.f; }
        c->prev_mode = mode;
        for (int i = 0; i < n; i++) c->yl[i] = c->yr[i] = 0.f;   /* the block of the switch is silent */
        c->trigger = 0;
        return;
    }
    for (int i = 0; i < n; i++) dry[i] = in[i];
    /* feedback, high-passed against build-ups at very low frequencies */
    c->freeze_lp += c->c_frz * ((c->freeze ? 1.f : 0.f) - c->freeze_lp);
    float fb = c->feedback, cut = (20.f + 100.f * fb * fb) / (32000.f * c->k);
    cl_svf_hp(&c->fbf[0], cut); c->fbf[1].g = c->fbf[0].g; c->fbf[1].r = c->fbf[0].r; c->fbf[1].h = c->fbf[0].h;
    float fbg = fb * (1.f - c->freeze_lp);
    for (int i = 0; i < n; i++) {
        float fl = cl_svf_hp_tick(&c->fbf[0], c->fbl[i]);
        cl_svf_hp_tick(&c->fbf[1], c->fbr[i]);
        in[i] += fbg * (cl_soft(fbg * 1.4f * fl + in[i]) - in[i]);   /* mono: the left channel feeds the buffer */
    }
    if (mode != CL_SPECTRAL) cl_write_fade(c, in, n, !c->freeze);    /* SPECTRAL keeps no record buffer */
    if (mode == CL_GRANULAR) {
        /* granular: DENSITY and TEXTURE are meta parameters */
        float d = c->density, ov = d >= 0.53f ? (d - 0.53f) * 2.12f : d <= 0.47f ? (0.47f - d) * 2.12f : 0.f;
        float shape = c->texture < 0.75f ? c->texture * 1.333f : 1.f;
        cl_play(c, ov, d < 0.5f, shape, ol, orr, n, c->trigger);
        cl_diffuse(c, ol, orr, n, c->texture > 0.75f ? (c->texture - 0.75f) * 4.f : 0.f);
    } else if (mode == CL_SPECTRAL) cl_spectral(c, m, in, ol, orr, n);
    else {
        if (mode == CL_STRETCH) cl_ws_play(c, m, ol, orr, n); else cl_loop_play(c, m, ol, orr, n);
        cl_diffuse(c, ol, orr, n, c->density);                       /* DENSITY = diffusion in these two modes */
        if (mode == CL_LOOPING && (!c->freeze || m->lsync)) cl_pitch_shift(c, m, ol, orr, n, efs_exp2(c->pitch / 12.f), c->size);
        cl_tex_filters(c, m, ol, orr, n);
    }
    for (int i = 0; i < n; i++) { c->fbl[i] = ol[i]; c->fbr[i] = orr[i]; }   /* what is fed back; the reverb is not */
    float ra = c->reverb * 0.95f + fb * (2.f - fb) * c->freeze_lp;
    ra = efs_clamp(ra, 0.f, 1.f);
    float klp = cl_coef(0.6f + 0.37f * fb, c->k);
    cl_reverb(c, ol, orr, n, ra * 0.54f, 0.35f + 0.63f * ra, 0.7f, 0.2f, klp);
    /* BLEND: equal-power crossfade (the module's tables scaled back to unity) */
    float dw0 = c->dw, dw1 = c->dry_wet, step = (dw1 - dw0) / (float)n;
    for (int i = 0; i < n; i++) {
        float x = dw0 + step * (float)(i + 1);
        float t = efs_clamp(1.04f * x - 0.02f, 0.f, 1.f);
        float fi = efs_sin2pi(t * 0.25f), fo = efs_sin2pi(t * 0.25f + 0.25f);
        float L = dry[i] * fo + ol[i] * 1.2f * fi, R = dry[i] * fo + orr[i] * 1.2f * fi;
        c->yl[i] = cl_clip(L * 0.5f) * 2.f; c->yr[i] = cl_clip(R * 0.5f) * 2.f;   /* the module's soft conversion to 16 bit */
    }
    c->dw = dw1;
    if (mode == CL_STRETCH) { cl_ws_load(c, m); cl_cor_search(m); }   /* the module does this in its main loop */
    c->trigger = 0;
}

/* one sample at 32 kHz in, one stereo sample out (32 samples late) */
static inline void cl_tick32(Clouds *c, float x, float *L, float *R) {
    *L = c->yl[c->n]; *R = c->yr[c->n];
    c->in[c->n] = x;
    if (++c->n >= CL_BLOCK) { c->n = 0; cl_block(c); }
}

/* the resampling filters: windowed sinc (Blackman) with its cut at 14.5 kHz; hd in samples of the running rate, hu in samples at 32 kHz */
static float cl_hd[2 * CL_WD * CL_PH + 1], cl_hu[2 * CL_WU * CL_PH + 1], cl_hd_rate;
static void cl_sinc(float *h, int w, float fc) {                /* fc: cut / sample rate of the filter's own samples */
    for (int i = 0; i <= 2 * w * CL_PH; i++) {
        float t = (float)i / (float)CL_PH - (float)w, a = 2.f * fc * t;
        float s = t == 0.f ? 1.f : efs_sin2pi(a * 0.5f) / (3.14159265f * a);
        float u = t / (float)w, win = 0.42f + 0.5f * efs_sin2pi(u * 0.5f + 0.25f) + 0.08f * efs_sin2pi(u + 0.25f);
        h[i] = 2.f * fc * s * win;
    }
}
static inline float cl_tap(const float *h, int w, double t) {      /* the filter at t samples from its centre */
    int i = (int)((t + (double)w) * (double)CL_PH + 0.5);
    return i < 0 || i > 2 * w * CL_PH ? 0.f : h[i];
}

/* one sample in at the running rate, one stereo sample out */
static inline void cl_tick(Clouds *c, float x, float *L, float *R) {
    if (c->hr == CL_SR) { cl_tick32(c, x, L, R); return; }
    if (cl_hd_rate != c->hr) { cl_sinc(cl_hd, CL_WD, 14500.f / c->hr); cl_sinc(cl_hu, CL_WU, 14500.f / CL_SR); cl_hd_rate = c->hr; }
    c->din[c->ni & (CL_RS - 1)] = x; c->ni++;
    while (c->dt + (double)CL_WD <= (double)(c->ni - 1)) {          /* down: a 32 kHz sample, centred on dt */
        int m0 = (int)c->dt; double acc = 0.0;
        for (int m = m0 - CL_WD + 1; m <= m0 + CL_WD; m++) acc += (double)(c->din[m & (CL_RS - 1)] * cl_tap(cl_hd, CL_WD, (double)m - c->dt));
        float l, r; cl_tick32(c, (float)acc, &l, &r);
        c->uol[c->no & (CL_RS - 1)] = l; c->uor[c->no & (CL_RS - 1)] = r; c->no++;
        c->dt += (double)c->r;
    }
    {   int j0 = (int)c->ut; if ((double)j0 > c->ut) j0--;          /* up: read the 32 kHz output at ut */
        float al = 0.f, ar = 0.f;
        for (int j = j0 - CL_WU + 1; j <= j0 + CL_WU; j++) {
            if (j < 0 || j >= c->no) continue;
            float h = cl_tap(cl_hu, CL_WU, (double)j - c->ut);
            al += c->uol[j & (CL_RS - 1)] * h; ar += c->uor[j & (CL_RS - 1)] * h;
        }
        *L = al; *R = ar;
        c->ut += 1.0 / (double)c->r; }
    if (c->ni >= (1 << 24)) {                                        /* keep the counters small; the rings stay aligned (multiples of CL_RS) */
        int sh = 1 << 23; c->ni -= sh; c->dt -= (double)sh;
        int so = (c->no - (1 << 20)) & ~(CL_RS - 1); if (so > 0) { c->no -= so; c->ut -= (double)so; } }
}
#endif

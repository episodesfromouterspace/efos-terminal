/* TANK (Lef 20 nov): a dual filter after the Sherman Filterbank 2 and Malefond's court-cirKuit, own code.
 * Two state-variable filters (12 dB, low / band / high) that are CLOCKED like switched-capacitor chips: the filter only moves
 * on the ticks of a clock that runs R times its cutoff, and holds its output in between. GRIT sets R: 100 (the LTC1060's
 * ratio: warm grain at low cutoffs) down to 4 (stair steps and clock whine). Above the clock the filter runs smooth.
 * Overdrive before the filters (they fight for headroom), resonance up to self-oscillation (held by a soft clip in the loop),
 * HARMONICS (filter 2 = filter 1 / 1, 1.5, 2, 3 .. 16, then X: filter 1 modulates filter 2), PAR <> SER, MODE L-B-H,
 * CORR (-B .. -B+LH), FM, AM from filter 2, FEEDBACK of the output through a band (FB.HZ) back into the input,
 * VOICES: up to 8 detuned copies of filter 1.
 * Used by the TANK engine (efs_core.c) and the TANK effect of the GRID FX library (efs_fx.h). */
#ifndef EFS_TANK_H
#define EFS_TANK_H

#define TANK_V 8
#define TK_DL 2048
typedef struct { float s1, s2, lp, bp, hp, ph; } TkSvf;
typedef struct {
    TkSvf f1[TANK_V], f2;
    float hp1, lp1, fbo, fdl;          /* the feedback band, the last output, the loop delay in samples */
    float env;                         /* the envelope follower (effect) */
    float exc, nz, nph, pw;            /* engine: the noise burst, the held clock noise, its clock phase, ping samples left */
    uint32_t rng; int clk;             /* noise, the clock whine (flips on every tick of filter 1) */
    float dl[TK_DL]; int dw;           /* the feedback loop's delay line: one period of filter 2, so the howl locks to the filters (Lef 22 nov) */
    float wv, wt; int wn;              /* drift of that delay above 85 % FDBK: a slow random walk (unstable feedback) */
    /* the knobs, set by tk_set */
    float drive, reso1, reso2, harm, par, mode, corr, grit, fb, fbhz, fm, am, det, excite; int voices;
} TankCore;

static const float TK_DIV[17] = { 1.f, 1.5f, 2.f, 3.f, 4.f, 5.f, 6.f, 7.f, 8.f, 9.f, 10.f, 11.f, 12.f, 13.f, 14.f, 15.f, 16.f };
static inline float tk_rnd(uint32_t *s) { uint32_t x = *s ? *s : 0x7A4C2Eu; x ^= x << 13; x ^= x >> 17; x ^= x << 5; *s = x; return (float)(x >> 8) * (2.f / 16777216.f) - 1.f; }

/* one TPT state-variable step (Simper), the band state soft-clipped so a self-oscillating filter stays put */
static inline void tk_step(TkSvf *s, float x, float g, float k) {
    float a1 = 1.f / (1.f + g * (g + k)), a2 = g * a1, a3 = g * a2;
    float v3 = x - s->s2, v1 = a1 * s->s1 + a2 * v3, v2 = s->s2 + a2 * s->s1 + a3 * v3;
    s->s1 = 2.f * v1 - s->s1; s->s2 = 2.f * v2 - s->s2;
    if (s->s1 > 1.5f || s->s1 < -1.5f) s->s1 = 1.5f * efs_tanh(s->s1 * 0.6667f);
    s->lp = v2; s->bp = v1; s->hp = x - k * v1 - v2;
}
/* the filter at cutoff fc: clocked at fc * R while that is below the sample rate, else every sample */
static inline int tk_run(TkSvf *s, float x, float fc, float R, float gR, float k, float isr) {
    float fclk = fc * R;
    if (fclk * isr >= 1.f) { tk_step(s, x, efs_tanpi(fc * isr), k); return 0; }
    s->ph += fclk * isr; int n = 0;
    while (s->ph >= 1.f && n < 2) { s->ph -= 1.f; tk_step(s, x, gR, k); n++; }
    if (s->ph >= 1.f) s->ph -= (float)(int)s->ph;
    return n;
}
static inline float tk_mode(const TkSvf *s, float m, float c) {
    float y = m < 0.5f ? s->lp + (s->bp - s->lp) * m * 2.f : s->bp + (s->hp - s->bp) * (m - 0.5f) * 2.f;
    if (c < 0.5f) y -= s->bp * (0.5f - c) * 2.f;                       /* -B */
    else y += (s->lp + s->hp - s->bp) * (c - 0.5f) * 2.f;              /* -B+LH */
    return y;
}

/* knobs 0..1 */
static void tk_set(TankCore *t, float drive, float reso1, float reso2, float harm, float par, float mode, float corr,
                     float grit, float fb, float fbhz, float fm, float am, float voices, float det, float excite) {
    t->drive = drive; t->reso1 = reso1; t->reso2 = reso2; t->harm = harm; t->par = par; t->mode = mode; t->corr = corr;
    t->grit = grit; t->fb = fb; t->fbhz = 40.f * efs_exp2(fbhz * 8.f); t->fm = fm; t->am = am; t->det = det; t->excite = excite;
    t->voices = 1 + (int)(voices * (TANK_V - 1) + 0.5f);
}
static void tk_hit(TankCore *t) { t->exc = 1.f; }

/* one sample: x = the input, f1 = the cutoff of filter 1 in Hz; ping = 1 on the sample of an engine hit */
static inline float tk_tick(TankCore *t, float x, float f1, float ping, float isr) {
    float R = 100.f * efs_exp2(-t->grit * 4.64f), gR = efs_tanpi(1.f / R);
    float k1 = 2.f - 2.04f * t->reso1, k2 = 2.f - 2.07f * t->reso2;   /* filter 2 a little more resonance, as on the Sherman */
    /* engine: a ping, or noise held at the clock of filter 1 (pitched noise, as the Sherman's noise generator) */
    if (ping > 0.f) t->pw = 0.5f / (f1 * isr);                          /* the ping: half a cycle of filter 1, so it rings at any pitch */
    if (t->pw > 0.f) { x += 1.2f * (1.f - t->excite); t->pw -= 1.f; }
    if (t->exc > 0.0005f) {
        float fc = f1 * R; t->nph += (fc * isr < 1.f ? fc : 1.f / isr) * isr;
        if (t->nph >= 1.f) { t->nph -= (float)(int)t->nph; t->nz = tk_rnd(&t->rng); }
        x += t->nz * t->exc * t->excite * 2.5f;
        t->exc *= 0.9985f;                                            /* the burst: about 15 ms */
    }
    /* the feedback: the output of one period of filter 2 ago (t->fdl, set at the end), through a band from FB.HZ / 2 to FB.HZ * 2 */
    float fg = t->fb < 0.85f ? t->fb / 0.85f * 0.55f : 0.55f + (t->fb - 0.85f) * 6.f;   /* the top 15 % runs away */
    if (fg > 0.f) {
        float dd = t->fdl;
        if (t->fb > 0.85f) {                                          /* above 85 %: the loop wanders, up to +-4 % */
            if (--t->wn <= 0) { t->wn = (int)(0.15f / isr * (0.5f + 0.5f * (tk_rnd(&t->rng) + 1.f))); t->wt = tk_rnd(&t->rng); }
            t->wv += 0.0004f * (t->wt - t->wv); dd *= 1.f + 0.04f * (t->fb - 0.85f) / 0.15f * t->wv;
        }
        if (dd < 1.f) dd = 1.f; if (dd > (float)(TK_DL - 2)) dd = (float)(TK_DL - 2);
        int di = (int)dd; float fr = dd - (float)di;
        float a0 = t->dl[(t->dw - di) & (TK_DL - 1)], a1 = t->dl[(t->dw - di - 1) & (TK_DL - 1)], fo = a0 + (a1 - a0) * fr;
        float ah = efs_clamp(6.2832f * t->fbhz * 0.5f * isr, 0.f, 0.9f), al = efs_clamp(6.2832f * t->fbhz * 2.f * isr, 0.f, 0.95f);
        t->hp1 += ah * (fo - t->hp1); t->lp1 += al * ((fo - t->hp1) - t->lp1);
        x += t->lp1 * fg;
    }
    /* the input stage: overdrive before the filters */
    float g = 1.f + t->drive * t->drive * 24.f;
    float u = efs_tanh(x * g) * (1.f + t->drive * 0.5f) / (1.f + t->drive * 1.5f);
    /* envelope follower (effect) moves both filters up */
    float a = u < 0.f ? -u : u; t->env += (a > t->env ? 0.01f : 0.0005f) * (a - t->env);
    /* FM: the input and filter 2 move the cutoffs */
    float fmv = efs_exp2(t->fm * 4.f * (x * 0.5f + t->f2.bp));
    float c1 = efs_clamp(f1 * fmv, 8.f, 0.45f / isr);
    /* HARMONICS: filter 2 follows filter 1; the last part (X) lets filter 1 modulate filter 2 */
    float h = t->harm, xm = 0.f, div;
    if (h < 0.85f) div = TK_DIV[(int)(h / 0.85f * 16.99f)]; else { div = 2.f; xm = (h - 0.85f) / 0.15f; }
    /* filter 1, VOICES copies spread by DETUNE (up to +-50 cents) */
    float y1 = 0.f; int n = t->voices; float sp = t->det * t->det * 0.0833f;   /* 1/12 octave = 100 cents across all */
    for (int v = 0; v < n; v++) {
        float d = n > 1 ? ((float)v / (float)(n - 1) - 0.5f) * sp : 0.f;
        if (tk_run(&t->f1[v], u, c1 * (d != 0.f ? efs_exp2(d) : 1.f), R, gR, k1, isr) && v == 0) t->clk = !t->clk;
        y1 += tk_mode(&t->f1[v], t->mode, t->corr);
    }
    if (n > 1) y1 *= 1.f / efs_sqrt((float)n);
    /* filter 2: parallel takes the input, series takes filter 1 */
    float c2 = efs_clamp(c1 / div * (xm > 0.f ? efs_exp2(xm * 3.f * t->f1[0].bp) : 1.f), 8.f, 0.45f / isr);
    float in2 = u + (y1 - u) * t->par;
    tk_run(&t->f2, in2, c2, R, gR, k2, isr);
    float y2 = tk_mode(&t->f2, t->mode, t->corr);
    float y = y1 * (1.f - t->par) + y2;
    y += (y * efs_clamp(y2 * 2.f, -1.f, 1.f) - y) * t->am;            /* AM from filter 2 */
    y += (t->clk ? 1.f : -1.f) * t->grit * t->grit * 0.012f * efs_clamp(t->env * 8.f, 0.f, 1.f);   /* the clock whine leaks through while there is sound */
    y = efs_tanh(y * 0.8f);
    t->fbo = y; t->dl[t->dw] = y; t->dw = (t->dw + 1) & (TK_DL - 1);
    t->fdl = 1.f / (c2 * isr);                                        /* one period of filter 2 */
    return y;
}
#endif

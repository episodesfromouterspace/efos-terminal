/* EFOS SOPHIE: engine 14, metallic percussion. A port of the voice of Sophie by mestela
 * (github.com/mestela/schwung-sophie, sophie.c, MIT; PIPE and BOOM after soejrd/digisophie, MIT).
 * Six models of FM / phase modulation with oscillator feedback: FUSE STACK SPLIT SHARD PIPE BOOM.
 * Ported as in the original: the operators and their ratios, feedback, the metal and pitch envelopes,
 * CRUSH (sample-and-hold plus bit reduction), DRIVE and the per-voice filter (LP HP NOTCH DJ BP).
 * Changed to fit EFOS:
 *  - one voice per track (a new hit takes over with Sophie's 1.5 ms steal crossfade); the pitch comes from the track;
 *  - the amplitude envelope is the track's (ATTACK, DECAY, CURVE, VAR.D) instead of Sophie's fixed exponential;
 *  - the 16-pad kit, its kick architecture on pad 1, the ring delay (an FX slot RESO or DELAY does that) and
 *    the Hit / Live tail mode (knobs always act live) are left out;
 *  - DRIVE and the filter sound more analog (Lef's wish): DRIVE is an asymmetric tanh with a DC blocker instead of
 *    x / (1 + |x|), and the filter's band state saturates softly.
 * Knobs: ENGINE p1 ATTACK DECAY CURVE VAR.D CUTOFF (SHIFT RESO) ENV.P (= SWEEP, middle 0) VAR.S LEVEL;
 * ENGINE p2 ALGO (model) COLOR METAL FDBK (SHIFT MODE: RAW / SMOOTH) DEC.M CRUSH DRIVE TYPE.F.
 * Included once by efs_core.c after the other engines. */
#ifndef EFS_SOPHIE_H
#define EFS_SOPHIE_H

#define SOPHIE_ENGINE 14
#define SO_TAU 6.2831853f
#define SO_MODELS 6
#define SO_GAIN 0.7f                          /* level match with FM-PERC (measured) */

typedef struct {
    float car, m1p, m2p, m3p, subp, upp, splp;   /* phases in radians */
    float metal_env, metal_mul, pitch_env, pitch_mul, attack;
    float fbz, noise_z, crush_hold; int crush_count;
    float flow, fband, dcx, dcy;
    float last, steal_tail; int steal_left, steal_n;
    uint32_t rng;
    /* per block */
    int   model, smooth, ftype;
    float color, metal, feedback, sweep, crush, drive, cutoff, reso, fslew, mdec;
    float rate;
} Sophie;

static Sophie sophie[EFS_TRACKS];

static inline float so_sin(float x) { return efs_sin2pi(x * 0.15915494f); }
static inline float so_wrap(float x) { float c = x * 0.15915494f; c -= (float)(int)c; if (c < 0.f) c += 1.f; return c * SO_TAU; }
static inline float so_floor(float x) { int i = (int)x; return (float)(x < (float)i ? i - 1 : i); }
static inline float so_noise(uint32_t *s) {
    uint32_t x = *s ? *s : 0x6d2b79f5u; x ^= x << 13; x ^= x >> 17; x ^= x << 5; *s = x;
    return (float)(x & 0x00ffffffu) * (2.f / 16777215.f) - 1.f;
}
static inline float so_soft(float x) { float a = x < 0.f ? -x : x; return x / (1.f + a); }   /* the oscillator feedback keeps Sophie's own */
/* the analog-leaning saturation for DRIVE: tanh with a small offset (even harmonics), the offset taken out again */
static inline float so_sat(float x, float b) { return efs_tanh(x + b) - efs_tanh(b); }

static void sophie_update(int ti, const Track *t, const float *m, float rate) {
    Sophie *s = &sophie[ti];
    int md = (int)(t->p[EFS_CVOICE] * (float)SO_MODELS); s->model = md < 0 ? 0 : md >= SO_MODELS ? SO_MODELS - 1 : md;
    s->color = efs_clamp(t->p[EFS_COLOR], 0.f, 1.f) * 100.f;
    s->metal = efs_clamp(m[EFS_NOISE], 0.f, 1.f) * 100.f;
    s->feedback = efs_clamp(t->p[EFS_PWM], 0.f, 1.f) * 100.f;
    s->smooth = t->p[EFS_FATK] > 0.5f;
    s->sweep = (efs_clamp(m[EFS_SWEEP], 0.f, 1.f) - 0.5f) * 200.f;             /* -100 .. 100 */
    { float c = efs_clamp(t->p[EFS_GDRIVE], 0.f, 1.f); s->crush = c * 100.f; }
    s->drive = efs_clamp(m[EFS_DRIVE], 0.f, 1.f) * 100.f;
    s->cutoff = efs_clamp(m[EFS_FILT], 0.f, 1.f) * 100.f;
    s->reso = efs_clamp(m[EFS_SHAPE], 0.f, 1.f) * 100.f;
    { int f = (int)(t->p[EFS_NFILT] * 5.f); s->ftype = f < 0 ? 0 : f > 4 ? 4 : f; }
    { float d = t->p[EFS_TATK]; s->mdec = d > 0.f ? 2000.f * d * d : 0.f; }     /* DEC.M: 0 = Sophie's own contour */
    s->fslew = 1.f - efs_exp(efs_log2(0.875f) * 0.6931472f * 24000.f / rate);
    s->rate = rate;
}

static void sophie_trigger(int ti) {
    Sophie *s = &sophie[ti];
    float tail = s->last; int stolen = s->steal_n > 0 || tail != 0.f;
    uint32_t r = s->rng ? s->rng : 0x534f5048u ^ (uint32_t)ti;
    float rate = s->rate > 0.f ? s->rate : 48000.f;
    s->car = s->m1p = s->subp = s->upp = s->splp = 0.f;
    s->fbz = s->noise_z = s->crush_hold = 0.f; s->crush_count = 0;
    s->flow = s->fband = 0.f;
    s->steal_tail = tail; s->steal_n = (int)(0.0015f * rate); if (s->steal_n < 1) s->steal_n = 1;
    s->steal_left = stolen ? s->steal_n : 0;
    s->pitch_mul = efs_exp(-1.f / (0.028f * efs_exp2((tr[ti].p[EFS_DECP] - 0.5f) * 4.f) * rate));   /* DEC.P (Lef 19 nov) */
    float ms = s->mdec > 0.f ? (s->mdec > 5.f ? s->mdec : 5.f) : 135.f;
    s->metal_mul = efs_exp(-1.f / (ms * 0.001f * rate));
    s->metal_env = 1.f; s->pitch_env = 1.f; s->attack = 0.f;
    s->m2p = so_noise(&r) * 0.12f;             /* slight phase variation: impact without machine-gun repeats */
    s->m3p = so_noise(&r) * 0.08f;
    s->rng = r;
}

/* one sample; env = the track envelope without velocity, vel = the hit's velocity */
static inline float sophie_tick(int ti, float hz0, float env, float vel) {
    Sophie *s = &sophie[ti];
    float rate = s->rate;
    int shaped = s->mdec > 0.f || s->model >= 4, smooth = s->smooth;
    s->pitch_env *= s->pitch_mul;
    s->metal_env *= s->metal_mul; if (s->metal_env < 0.000001f) s->metal_env = 0.f;
    s->attack += (1.f - s->attack) * 0.085f;
    float color = s->color * 0.01f, metal = s->metal * 0.01f, feedback = s->feedback * 0.01f;
    if (smooth) feedback *= feedback;
    float brightness = shaped ? s->metal_env : s->pitch_env;
    float sweep_oct = s->sweep * 0.01f * 4.5f * s->pitch_env;
    float hz = efs_clamp(efs_clamp(hz0, 20.f, 10000.f) * efs_exp2(sweep_oct), 18.f, 18000.f);
    /* deliberately non-integer ratios: COLOR moves through useful clang zones */
    float r1 = 0.47f + color * color * 7.6f;
    if (s->model == 4) r1 = 1.31f + color * 6.f;
    if (s->model == 5) r1 = 0.60f + color * 4.2f;
    float r2 = 1.31f + color * 11.17f, r3 = 2.07f + (1.f - color) * 15.73f;
    float inc = SO_TAU * hz / rate;
    s->car = so_wrap(s->car + inc); s->m1p = so_wrap(s->m1p + inc * r1);
    s->m2p = so_wrap(s->m2p + inc * r2); s->m3p = so_wrap(s->m3p + inc * r3);
    if (smooth) {
        s->subp = so_wrap(s->subp + inc * 0.501f);
        s->upp = so_wrap(s->upp + inc * 1.997f);
        s->splp = so_wrap(s->splp + inc * 1.003f);
    }
    float fb = s->fbz * feedback * (2.f + metal * 10.f);
    float m1 = so_sin(s->m1p + fb), m2 = so_sin(s->m2p + m1 * metal * 2.5f), m3 = so_sin(s->m3p);
    float index = metal * metal * (2.f + 24.f * (0.25f + brightness * 0.75f));
    if (smooth) {                                  /* heuristic FM bandwidth ceiling */
        float bw = rate * 0.45f - hz; if (bw < 100.f) bw = 100.f;
        float rt = hz * r1 * (1.f + metal * 2.5f); if (rt < 1.f) rt = 1.f;
        if (index > bw / rt) index = bw / rt;
    }
    float out;
    switch (s->model) {
    default:                                       /* FUSE: two modulators in series, very responsive feedback */
        out = so_sin(s->car + index * (m2 * 0.72f + m1 * 0.28f));
        break;
    case 1:                                        /* STACK: dense additive / FM stack */
        out = so_sin(s->car + index * 0.62f * m1)
            + 0.55f * so_sin((smooth ? s->subp : s->car * 0.501f) + index * 0.35f * m2)
            + 0.32f * so_sin((smooth ? s->upp : s->car * 1.997f) + index * 0.22f * m3);
        out *= 0.56f;
        break;
    case 2:                                        /* SPLIT: parallel operators, asymmetric modulation */
        out = 0.62f * so_sin(s->car + index * m1)
            + 0.38f * so_sin((smooth ? s->splp : s->car * 1.003f) - index * 0.71f * m2)
            + 0.18f * m3;
        break;
    case 3: {                                      /* SHARD: 12-bit wavetable / noise hybrid */
        float stair = so_floor((s->car / SO_TAU) * 32.f) * (SO_TAU / 32.f);
        float n = so_noise(&s->rng);
        s->noise_z += (n - s->noise_z) * (0.02f + color * 0.35f);
        out = so_sin(stair + index * 0.55f * m1) * (0.85f - metal * 0.25f) + s->noise_z * metal * 0.42f * (shaped ? brightness : 1.f);
        break; }
    case 4: {                                      /* PIPE: FM carrier mixed with an inharmonic ring */
        float body = so_sin(s->car + index * m1), rm = 0.3125f + metal * 0.5f + brightness * 0.125f;
        out = (body * (1.f - rm) + body * m1 * rm) * 1.25f;
        break; }
    case 5: {                                      /* BOOM: clean fundamental with a receding metallic skin */
        float body = so_sin(s->car), edge = so_sin(s->car + index * m1), em = 0.0625f + metal * brightness * 0.5f;
        out = body * (1.f - em) + edge * em;
        break; }
    }
    float fo = so_soft(out * 1.4f);
    s->fbz = smooth ? s->fbz + (fo - s->fbz) * s->fslew : fo;
    out *= env * s->attack;
    float crush = s->crush * 0.01f;
    if (crush >= 0.005f) {
        int div = 1 + (int)(crush * crush * 31.f);
        if (s->crush_count <= 0) { s->crush_hold = out; s->crush_count = div; }
        out = s->crush_hold; s->crush_count--;
        float lv = efs_exp2(15.f - crush * 12.f);
        out = so_floor(out * lv + 0.5f) / lv;
    }
    /* DRIVE: Sophie's curve and normalisation, through an analog-leaning saturation */
    float dr = efs_clamp(s->drive * 0.01f, 0.f, 1.f);
    float du = dr <= 0.5f ? dr * 100.f : 50.f + 250.f * efs_exp2(1.5f * efs_log2((dr - 0.5f) * 2.f + 1e-9f));
    float dg = 1.f + du * 0.075f, bias = 0.15f * dr;
    float norm = so_sat(dg, bias);
    if (dr > 0.5f) norm += (1.f - norm) * 0.72f * (dr - 0.5f) * 2.f;
    float y = so_sat(out * dg, bias) / norm;
    s->dcy = y - s->dcx + 0.9995f * s->dcy; s->dcx = y; y = s->dcy;          /* the offset makes DC: take it out */
    out = y * vel;
    /* the filter, last: LP HP NOTCH DJ BP; the band state saturates softly, as an analog one would */
    float fc = 40.f * efs_exp2(s->cutoff * 0.01f * 8.6438562f);            /* 40 Hz * 400^x */
    float f = efs_clamp(2.f * efs_sin2pi(0.5f * fc / rate), 0.001f, 0.95f);
    float q = efs_clamp(1.f - s->reso * 0.009f, 0.05f, 1.f);
    s->flow += f * s->fband;
    float high = out - s->flow - q * s->fband;
    s->fband = 1.5f * efs_tanh((s->fband + f * high) * 0.6667f);
    float notch = high + s->flow;
    switch (s->ftype) {
    case 0: out = s->flow; break;
    case 1: out = high; break;
    case 2: out = notch; break;
    case 4: out = s->fband; break;
    default: {                                     /* DJ: LP at the left, BP in the middle, HP at the right */
        float pos = efs_clamp(s->cutoff * 0.01f, 0.f, 1.f);
        if (pos < 0.5f) { float u = pos * 2.f; out = s->flow * (1.f - u) + s->fband * u; }
        else { float u = (pos - 0.5f) * 2.f; out = s->fband * (1.f - u) + high * u; }
    } }
    if (s->steal_left) { float u = (float)s->steal_left-- / (float)s->steal_n; out = out * (1.f - u) + s->steal_tail * u; }
    s->last = out;
    return out;
}
#endif

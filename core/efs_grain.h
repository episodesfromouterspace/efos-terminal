/* EFOS GRAINBRAIN: engine 25 (Lef 10 dec), a granular sampler for the TEXTURE group.
 * The source is the track's own sample buffer (sm_buf, loaded with LOAD or recorded with REC, the SAMPLE machinery of
 * efs_sample.h). Grains of SIZE (5 ms .. 500 ms) start DENS times a second (1 .. 200 / s) while the envelope runs,
 * HEADS (1 .. 4) playheads are spread evenly over the sample, SPREAD apart (also in the stereo field); POS is where the
 * first head reads, FREEZE off = the heads move on through the sample at its own speed, on = they stay. TEXT shapes the
 * grain window (soft Hann > flat top > percussive), JITTER scatters the position, P.SPRD gives every grain a random pitch.
 * The reverb is the Clouds reverb (efs_clouds.h), run at the running rate on the Clouds structure of this track's
 * NEBULA instance (a track is one engine or the other; ce_owner says which one set it up).
 * Included once by efs_core.c after efs_sample.h. No allocation. */
#ifndef EFS_GRAIN_H
#define EFS_GRAIN_H

#define GB_G 64                            /* grains in the pool of a track */
#define GB_W 128                           /* window table steps */
typedef struct { float pos, inc, ph, dph, pl, pr; int on; } GbG;
typedef struct {
    int ok; float rate;
    GbG g[GB_G];
    float win[GB_W + 2]; int wtex;          /* the window table and the TEXT it was built for (quantised) */
    float timer, period, dur, norm, head, base, ratio, pspr, jit, spread, rev, pos;
    int heads, hk, frz; uint32_t rng;
    float gate, side;
} Gb;
static Gb gb[EFS_TRACKS];
static float gbo[EFS_TRACKS];

static void gb_win(Gb *q, float tex) {
    int k = (int)(tex * 64.f + 0.5f); if (k == q->wtex) return; q->wtex = k;
    float f = tex < 0.5f ? 0.5f - 0.84f * tex : 0.08f, m = tex > 0.5f ? (tex - 0.5f) * 2.f : 0.f;
    for (int i = 0; i <= GB_W + 1; i++) {
        float x = (float)i / (float)GB_W; if (x > 1.f) x = 1.f;
        float s = x < f ? x / f : x > 1.f - f ? (1.f - x) / f : 1.f, a = efs_sin2pi(s * 0.25f), w = a * a;   /* Tukey, sin^2 edges */
        float pe = (x < 0.03f ? x / 0.03f : 1.f) * efs_exp(-4.f * x) * 1.6f;                                   /* percussive: fast attack, exponential decay */
        q->win[i] = (1.f - m) * w + m * pe;
    }
}
static void gb_rev_init(int ti, float rate) {   /* the Clouds reverb at the running rate: every length scaled by rate / 32 kHz */
    Clouds *c = &ceng[ti];
    cl_init(c, cebuf[ti], 64, rate, 0xB4A11u + (uint32_t)ti * 7919u);
    float k = rate / CL_SR; c->k = k;
    static const int RL[10] = { 113, 162, 241, 399, 1653, 2038, 3411, 1913, 1663, 4782 };
    int base = 0;
    for (int i = 0; i < 10; i++) { c->rlen[i] = (int)((float)RL[i] * k + 0.5f); c->rbase[i] = base; base += c->rlen[i] + 1; }
    c->lfo_inc[0] = 0.5f / rate; c->lfo_inc[1] = 0.3f / rate;
    ce_owner[ti] = 2; cet[ti].ok = 0;
}
static void gb_update(int ti, const Track *t, float rate) {
    Gb *q = &gb[ti];
    if (!q->ok || q->rate != rate || ce_owner[ti] != 2) {
        gb_rev_init(ti, rate); q->ok = 1; q->rate = rate; q->wtex = -1;
        if (!q->rng) q->rng = 0x6B41Fu + (uint32_t)ti * 2654435761u;
    }
    const float *p = t->p; const Smp *s = &smp[ti];
    q->pos = p[EFS_GB_POS];
    q->dur = 0.005f * efs_exp2(p[EFS_GB_SIZE] * 6.644f) * rate;                 /* 5 ms .. 500 ms, in samples */
    float hz = efs_exp2(p[EFS_GB_DENS] * 7.644f);                                /* 1 .. 200 grains a second */
    q->period = rate / hz;
    float ov = hz * q->dur / rate; q->norm = 0.9f / efs_sqrt(ov > 1.f ? ov : 1.f);   /* the overlap does not add up to a louder sound */
    int h = 1 + (int)(p[EFS_GB_HEADS] * 3.999f); q->heads = h > 4 ? 4 : h;
    q->spread = p[EFS_GB_SPREAD]; q->jit = p[EFS_GB_JIT]; q->pspr = p[EFS_GB_PSPR] * 12.f; q->rev = p[EFS_GB_REV];
    q->frz = p[EFS_GB_FRZ] > 0.5f; gb_win(q, p[EFS_GB_TEXT]);
    float tu = 0.f;                                                              /* PITCH like the SAMPLE engine: whole semitones, +-24, 64 = 0, plus the lane and modulation */
    float pb = p[EFS_PITCH] * 127.f - 64.f;
    float semi = (float)(int)(pb / 63.f * 24.f + (pb < 0 ? -.5f : .5f)) + t->ps + tu;
    q->ratio = efs_exp2(semi / 12.f) * t->v.cp * efs_exp2(t->oct * t->v.penv);
    q->base = s->div > 0 ? 1.f / (float)s->div : 1.f;
}
static void gb_trigger(int ti) {
    Gb *q = &gb[ti]; q->head = 0.f; q->timer = 0.f; q->hk = 0;
}
static inline void gb_spawn(Gb *q, int L) {
    GbG *g = 0; for (int i = 0; i < GB_G; i++) if (!q->g[i].on) { g = &q->g[i]; break; }
    if (!g) return;
    int H = q->heads, k = q->hk++ % H;
    float off = (float)k * q->spread * (float)L / (float)H;
    float jit = rndpm(&q->rng) * q->jit * 0.25f * (float)L;
    float x = q->pos * (float)(L - 1) + off + jit + (q->frz ? 0.f : q->head);
    x = x - (float)L * (float)(int)(x / (float)L); if (x < 0.f) x += (float)L;
    float semi = rndpm(&q->rng) * q->pspr;
    g->pos = x; g->inc = q->base * q->ratio * efs_exp2(semi / 12.f);
    g->ph = 0.f; g->dph = 1.f / (q->dur > 8.f ? q->dur : 8.f);
    float pan = H > 1 ? ((float)k / (float)(H - 1) - 0.5f) * 2.f * q->spread * 0.9f : 0.f;   /* the heads spread over the stereo field with SPREAD */
    float a = (pan * 0.5f + 0.5f) * 0.25f;                                                   /* equal power */
    g->pl = efs_sin2pi(a + 0.25f) * 1.4142f * q->norm; g->pr = efs_sin2pi(a) * 1.4142f * q->norm; g->on = 1;
}
/* one sample: the mono output (the side signal in gb[ti].side); on = the track's envelope runs */
static inline float gb_tick(int ti, int on) {
    Gb *q = &gb[ti]; if (!q->ok) return 0.f;
    Smp *s = &smp[ti]; int L = SM_LEN(s); const int16_t *buf = sm_buf[ti];
    q->gate += ((on ? 1.f : 0.f) - q->gate) * 0.02f;
    float l = 0.f, r = 0.f;
    if (L >= 64) {
        if (on) { q->timer -= 1.f; if (q->timer <= 0.f) { gb_spawn(q, L); q->timer += q->period * (0.75f + 0.5f * rnd01(&q->rng)); } }
        q->head += q->base * q->ratio; if (q->head >= (float)L) q->head -= (float)L;
        for (int i = 0; i < GB_G; i++) {
            GbG *g = &q->g[i]; if (!g->on) continue;
            float wp = g->ph * (float)GB_W; int wi = (int)wp; float wf = wp - (float)wi;
            float w = q->win[wi] + (q->win[wi + 1] - q->win[wi]) * wf;
            int j = (int)g->pos; if (j >= L) j = L - 1; int j1 = j + 1 >= L ? 0 : j + 1;
            float f = g->pos - (float)j, x = ((float)buf[j] + ((float)buf[j1] - (float)buf[j]) * f) * (1.f / 32768.f) * w;
            l += x * g->pl; r += x * g->pr;
            g->pos += g->inc; if (g->pos >= (float)L) g->pos -= (float)L;
            g->ph += g->dph; if (g->ph >= 1.f) g->on = 0;
        }
    }
    if (q->rev > 0.003f) {
        Clouds *c = &ceng[ti]; float ra = q->rev * 0.95f, klp = cl_coef(0.6f, c->k);
        cl_reverb(c, &l, &r, 1, ra * 0.54f, 0.35f + 0.63f * ra, 0.7f, 0.2f, klp);
    }
    q->side = (l - r) * 0.5f;
    return (l + r) * 0.5f;
}
static void gb_reset(int ti) {
    Gb *q = &gb[ti]; for (int i = 0; i < GB_G; i++) q->g[i].on = 0;
    q->ok = 0; q->gate = 0.f; q->side = 0.f; q->timer = 0.f; q->head = 0.f; q->wtex = -1; gbo[ti] = 0.f;
}
#endif

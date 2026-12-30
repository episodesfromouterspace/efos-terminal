/* EFOS SPRING: a spring reverb after the parametric model of Valimaki, Parker and Abel,
 * "Parametric spring reverberation effect", J. Audio Eng. Soc. 58(7/8), 2010.
 * Two feedback loops as in the paper: C_lf makes the low "drip" chirps with a cascade of stretched
 * first-order allpasses A(z^K) (K from the transition frequency fC, about 4.4 kHz) and a sharp low-pass at fC;
 * C_hf makes the faint high chirps with plain allpasses. Both loops have a long delay with a slow random ripple.
 * Fewer allpasses than the paper (CPU), a soft clip on the input (a driven tank), a DC filter on the output.
 * Used as a track effect slot (mono, in the slot buffer) and as a send (stereo, two read points).
 * Included once by efs_core.c after efs_fx.h. */
#ifndef EFS_SPRING_H
#define EFS_SPRING_H

#define SP_LF 60                           /* stretched allpasses in the low loop (the paper: 100) */
#define SP_HF 50                           /* allpasses in the high loop (the paper: 200) */
#define SP_FBK 0.8f                        /* FEEDBK at three quarters: 80 % of the gain where the tank rings forever; above it, it runs away (held by a tanh) */
#define SP_HIST 16
#define SP_TANK_G 0.75f                     /* the 3-spring send as loud as one spring was (measured) */                         /* history per stretched allpass: K <= 15 */

typedef struct {
    float *bl, *bh; int mask, w;           /* low and high loop delay lines (in a caller's buffer) */
    float xs[SP_LF][SP_HIST], ys[SP_LF][SP_HIST]; int hp; int K;
    float hz[SP_HF];                       /* high loop allpass states */
    Svf   e1, e2;                          /* low-pass at fC after the stretched cascade */
    float len, len_t, glf, ghf, hmix, drive, tc, tz, tz2, dcz, dcz2, flf, fhf;
    float rip, rip_t; uint32_t rng;
    float fbk, last;                       /* FEEDBK: the output back into the tank (Shift + MIX on a slot) */
    float lr, fcm, hpc, hz1, hz2;          /* a tank of 3 springs (send): length ratio and transition-frequency factor per spring (0 = 1); TONE high-pass */
    float rate; int idle;                  /* idle: samples of silence in and out; after a second the tank sleeps */
} Spring;

static void spring_init(Spring *s, float *buf, int n, float rate) {
    s->bl = buf; s->bh = buf + n / 2; s->mask = n / 2 - 1; s->w = 0;
    for (int i = 0; i < n; i++) buf[i] = 0.f;
    for (int i = 0; i < SP_LF; i++) for (int j = 0; j < SP_HIST; j++) s->xs[i][j] = s->ys[i][j] = 0.f;
    for (int i = 0; i < SP_HF; i++) s->hz[i] = 0.f;
    s->hp = 0;
    float fc = 4400.f * (s->fcm > 0.f ? s->fcm : 1.f);
    int K = (int)(rate / (2.f * fc) + 0.5f); if (K < 1) K = 1; if (K > SP_HIST - 1) K = SP_HIST - 1;
    s->K = K;
    svf_set(&s->e1, fc, 0.f, rate); svf_set(&s->e2, fc, 0.29f, rate);   /* no peak: the loop gain stays below 1 */
    s->e1.ic1 = s->e1.ic2 = s->e2.ic1 = s->e2.ic2 = 0.f;
    s->tz = s->tz2 = s->dcz = s->dcz2 = s->flf = s->fhf = s->hz1 = s->hz2 = 0.f; s->rip = s->rip_t = 0.f;
    s->rate = rate; s->len = 0.f; s->idle = 0; s->fbk = s->last = 0.f;
}

/* SIZE: loop delay 20..200 ms (the length of the spring); DECAY: loop gain;
   TONE: a real filter on the reverb, left dark (low-pass down to 500 Hz), right bright (more high chirps, high-pass up to 800 Hz); drive 0..1 */
static void spring_set(Spring *s, float size, float decay, float tone, float drive) {
    s->len_t = 0.02f * efs_exp2(size * 3.32f) * (s->lr > 0.f ? s->lr : 1.f) * s->rate;
    if (s->len_t > (float)(s->mask - 8)) s->len_t = (float)(s->mask - 8);
    if (s->len <= 0.f) s->len = s->len_t;
    s->glf = -(0.55f + 0.4f * decay);       /* negative as in the paper */
    s->ghf = s->glf * 0.92f;
    s->hmix = 0.02f + 0.45f * tone;
    s->tc = onepole_c(500.f * efs_exp2(tone * 5.f), s->rate);
    s->hpc = onepole_c(30.f * efs_exp2(tone * 4.7f), s->rate);
    s->drive = 1.f + 6.f * drive * drive;
}

/* one sample: mono in; l / r = two read points of the same tank */
static inline void spring_tick(Spring *s, float in, float *l, float *r) {
    in -= efs_tanh(s->fbk * s->last * 4.f) * 0.25f;   /* inverted: the tank's loops are negative too, so this adds up; the tanh holds a runaway */
    int quiet = in < 1e-9f && in > -1e-9f;      /* the core adds a tiny offset against denormals: count that as silence */
    if (quiet) { if (s->idle > (int)s->rate) { *l = *r = 0.f; return; } }
    else s->idle = 0;
    s->len += (s->len_t - s->len) * 0.0005f;
    if ((s->w & 255) == 0) s->rip_t = rndpm(&s->rng);
    s->rip += (s->rip_t - s->rip) * 0.001f;
    float x = efs_tanh(in * s->drive) / s->drive * 1.5f;
    float L = s->len * (1.f + 0.004f * s->rip);
    /* C_lf */
    float u = x + s->glf * s->flf;
    int K = s->K, hp = s->hp, hk = (hp - K) & (SP_HIST - 1);
    for (int i = 0; i < SP_LF; i++) {           /* y[n] = a x[n] + x[n-K] - a y[n-K], a = 0.75 */
        float y = 0.75f * (u - s->ys[i][hk]) + s->xs[i][hk];
        s->xs[i][hp] = u; s->ys[i][hp] = y; u = y;
    }
    s->hp = (hp + 1) & (SP_HIST - 1);
    u = svf_tick(&s->e2, svf_tick(&s->e1, u, 0, 0), 0, 0);
    s->bl[s->w & s->mask] = efs_tanh(u);
    s->flf = buf_read(s->bl, s->w, L, s->mask);
    float olf = buf_read(s->bl, s->w, L * 0.93f, s->mask);
    /* C_hf */
    float v = x + s->ghf * s->fhf;
    for (int i = 0; i < SP_HF; i++) { float y = -0.6f * v + s->hz[i]; s->hz[i] = v + 0.6f * y; v = y; }
    s->bh[s->w & s->mask] = efs_tanh(v);
    s->fhf = buf_read(s->bh, s->w, L / 2.3f, s->mask);
    s->w++;
    float a = s->flf + s->fhf * s->hmix, b = olf + s->fhf * s->hmix;
    a = onepole(&s->tz, a, s->tc); b = onepole(&s->tz2, b, s->tc);
    a -= onepole(&s->hz1, a, s->hpc); b -= onepole(&s->hz2, b, s->hpc);
    a -= onepole(&s->dcz, a, 0.002f); b -= onepole(&s->dcz2, b, 0.002f);
    s->last = a;
    *l = a * 0.7f; *r = b * 0.7f;
    if (quiet) { if (a * a + b * b < 1e-14f) s->idle++; else s->idle = 0; }
}
/* the send: a tank of 3 springs of different length and chirp, as in a real reverb tank; they fill in each other's echoes */
#define SP_N 3
static const float SP_LR[SP_N] = { 1.f, 1.27f, 1.53f }, SP_FCM[SP_N] = { 1.f, 0.9f, 1.12f };
static void tank_init(Spring *s, float *bl, float *br, int n, float rate, uint32_t rng) {   /* bl, br: n floats each */
    for (int i = 0; i < SP_N; i++) { s[i].lr = SP_LR[i]; s[i].fcm = SP_FCM[i]; s[i].rng = rng * (2u * (uint32_t)i + 1u) | 1u; }
    spring_init(&s[0], bl, n / 2, rate); spring_init(&s[1], bl + n / 2, n / 2, rate); spring_init(&s[2], br, n / 2, rate);
}
static void tank_set(Spring *s, float size, float decay, float tone, float drive, float fbk) {
    for (int i = 0; i < SP_N; i++) { spring_set(&s[i], size, decay, tone, drive); s[i].fbk = fbk; }
}
static inline void tank_tick(Spring *s, float in, float *l, float *r) {
    float a[SP_N], b[SP_N];
    for (int i = 0; i < SP_N; i++) spring_tick(&s[i], in, &a[i], &b[i]);
    *l = (a[0] + 0.85f * a[1] + 0.7f * b[2]) * SP_TANK_G;
    *r = (0.7f * b[0] + b[1] + 0.85f * a[2]) * SP_TANK_G;
}
#endif

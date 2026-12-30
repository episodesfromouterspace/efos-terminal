/* EFOS NEBULA: engine 12, a Clouds (efs_clouds.h, efs_clouds_modes.h) with its input taken from another track.
 * SOURCE picks a track (its sound after its effect slots, before its LEVEL, so a source with LEVEL 0 still feeds the
 * nebula), PING (an impulse into a resonant filter at this track's pitch), OSC (an oscillator of its own at this track's
 * pitch: SINE, TRI, SAW, PULSE, picked with RESO) or NOISE (white noise); the hits and the envelope gate them.
 * The track's hits are gates: while the envelope runs the source goes into the Clouds, and the nebula's output
 * goes through the same envelope (ATTACK, DECAY, CURVE) as a VCA. A hit is also the module's TRIG: a grain in
 * GRANULAR, a restart of the window drift in STRETCH, the loop length in LOOPING DELAY, a glitch in SPECTRAL.
 * Knobs on NEBULA: PITCH (Shift = TUNE), DECAY (ATTACK), POS (ALGO: GRANULAR, STRETCH, LOOPING DELAY, SPECTRAL),
 * SIZE (RESO of the PING, the WAVE of the OSC), DENS (TEX), FEEDBK, its right end = FREEZE (REVERB), SOURCE (CURVE), LEVEL (PAN).
 * The main knobs take modulation, SOURCE too: a change of source crossfades in NB_XF seconds, so it never clicks.
 * The record buffer is the module's (59392 samples at 32 kHz, 1.86 s), scaled to the running rate.
 * Included once by efs_core.c after the other engines. */
#ifndef EFS_NEBULA_H
#define EFS_NEBULA_H

#define NEBULA_ENGINE 12
#define CE_LEN 59392                          /* the module's mono record buffer, in samples at 32 kHz */
#define CE_BUF (CE_LEN + CL_TAIL)            /* the Clouds runs at 32 kHz at every rate */
#define CE_PING 8                             /* SOURCE: 0..7 = a track, 8 = PING, 9 = OSC, 10 = NOISE */
#define CE_OSC  9
#define CE_NOISE 10
#define NB_XF   0.005f                        /* source crossfade, seconds */

typedef struct {
    int   ok, src, old;                      /* old: the source that fades out */
    float rate, side, pulse, gate, ping_q, xf;   /* ping_q: impulse gain for the PING; xf: 0..1 into src */
    Svf   ping;
    float ph, inc, osc_amp; int wave; uint32_t rng;   /* OSC: phase, step, wave 0..3 (SINE TRI SAW PULSE); NOISE: its generator */
} NebT;

static Clouds  ceng[EFS_TRACKS];
static ClModes cemx[EFS_TRACKS];
static float   cebuf[EFS_TRACKS][CE_BUF];
static NebT  cet[EFS_TRACKS];
static float   ctap[EFS_TRACKS];             /* each track after its slots, before LEVEL: what a NEBULA hears */
static int     ce_owner[EFS_TRACKS];         /* who set up ceng[ti]: 1 NEBULA, 2 GRAINBRAIN (its reverb at the running rate) */
static float   cey[EFS_TRACKS];              /* the nebula's output this sample, before the envelope */

static void nebula_update(int ti, const Track *t, const float *m, float rate) {
    NebT *q = &cet[ti]; Clouds *c = &ceng[ti];
    if (!q->ok || q->rate != rate || ce_owner[ti] != 1) {
        int n = CE_LEN; if (n > CE_BUF - CL_TAIL) n = CE_BUF - CL_TAIL;   /* the Clouds runs at 32 kHz at every rate */
        cl_init(c, cebuf[ti], n + CL_TAIL, rate, 0xC10D5u ^ (uint32_t)(ti * 2246822519u + 13));
        c->mx = &cemx[ti]; cl_modes_init(c->mx, 0x2F6B1u + (uint32_t)ti * 7919u);
        q->ok = 1; q->rate = rate; q->xf = 1.f; ce_owner[ti] = 1;
    }
    c->position = m[EFS_FILT]; c->size = m[EFS_SHAPE]; c->density = m[EFS_SWEEP]; c->texture = t->p[EFS_COLOR];
    float fb = m[EFS_DRIVE];
    c->freeze = fb > GR_FREEZE;
    c->feedback = c->freeze ? 1.f : fb / GR_FREEZE;
    c->reverb = t->p[EFS_FATK];
    c->pitch = efs_clamp(t->pst, -48.f, 48.f);
    c->dry_wet = 1.f; c->spread = 0.5f;
    int md = (int)(t->p[EFS_CVOICE] * (float)CL_MODES); c->mode = md < 0 ? 0 : md >= CL_MODES ? CL_MODES - 1 : md;
    int k = (int)(m[EFS_NOISE] * 10.f); k = k < 0 ? 0 : k > 9 ? 9 : k;    /* the other seven tracks in order, then PING, OSC, NOISE */
    int s = k == 7 ? CE_PING : k == 8 ? CE_OSC : k == 9 ? CE_NOISE : k < ti ? k : k + 1;
    if (s != q->src) { q->old = q->xf < 0.5f ? q->old : q->src; q->src = s; q->xf = 0.f; }
    float rq = t->p[EFS_PWM];
    q->wave = (int)(rq * 4.f); q->wave = q->wave < 0 ? 0 : q->wave > 3 ? 3 : q->wave;
    q->inc = efs_clamp(t->f0 / rate, 0.f, 0.45f);
    svf_set(&q->ping, t->f0, 0.6f + 0.399f * rq, rate);
    q->ping_q = 0.5f / (q->ping.a2 + 1e-4f);            /* the impulse that rings the band-pass to about 0.5, at any pitch */
}

static void nebula_trigger(int ti, float vel) {
    NebT *q = &cet[ti]; Clouds *c = &ceng[ti];
    c->trigger = 1;
    if (c->mx) c->mx->gate_n = CL_HOP + CL_BLOCK;      /* SPECTRAL: the hit glitches the next frame */
    q->pulse = vel;
}

/* source s for track ti: a track gated by the envelope, or the PING (the hit itself is its gate) */
static inline float nebula_osc(NebT *q) {
    float p = q->ph, dt = q->inc, y;
    switch (q->wave) {
    case 0:  y = efs_sin2pi(p); break;
    case 1:  y = p < 0.5f ? 4.f * p - 1.f : 3.f - 4.f * p; break;
    case 2:  { float b = 0.f; if (p < dt) { float x = p / dt; b = x + x - x * x - 1.f; } else if (p > 1.f - dt) { float x = (p - 1.f) / dt; b = x * x + x + x + 1.f; }
               y = 2.f * p - 1.f - b; break; }
    default: { float p2 = p + 0.5f; if (p2 >= 1.f) p2 -= 1.f; float b1 = 0.f, b2 = 0.f;
               if (p < dt) { float x = p / dt; b1 = x + x - x * x - 1.f; } else if (p > 1.f - dt) { float x = (p - 1.f) / dt; b1 = x * x + x + x + 1.f; }
               if (p2 < dt) { float x = p2 / dt; b2 = x + x - x * x - 1.f; } else if (p2 > 1.f - dt) { float x = (p2 - 1.f) / dt; b2 = x * x + x + x + 1.f; }
               y = (p < 0.5f ? 1.f : -1.f) + b1 - b2; break; }
    }
    q->ph += dt; if (q->ph >= 1.f) q->ph -= 1.f;
    return y * 0.5f;
}
static inline float nebula_noise(NebT *q) {
    q->rng ^= q->rng << 13; q->rng ^= q->rng >> 17; q->rng ^= q->rng << 5;
    return ((float)(q->rng & 0xFFFFFF) * (1.f / 8388608.f) - 1.f) * 0.5f;
}
static inline float nebula_in(int ti, int s, float ping) {
    if (s == CE_PING) return ping;
    if (s == CE_OSC) return nebula_osc(&cet[ti]) * cet[ti].gate;
    if (s == CE_NOISE) return nebula_noise(&cet[ti]) * cet[ti].gate;
    int loop = s == ti || (tr[s].engine == NEBULA_ENGINE && cet[s].src == ti);   /* no loop through two nebulas */
    return loop ? 0.f : ctap[s] * cet[ti].gate;
}

/* one sample: the nebula's mono output (its side signal in cet[ti].side); on = the track's envelope runs */
static inline float nebula_tick(int ti, int on) {
    NebT *q = &cet[ti]; Clouds *c = &ceng[ti];
    if (!q->ok) return 0.f;
    float bp; svf_tick(&q->ping, q->pulse * q->ping_q, &bp, 0); q->pulse = 0.f;
    q->gate += ((on ? 1.f : 0.f) - q->gate) * 0.02f;    /* about 1 ms, no click */
    float x = nebula_in(ti, q->src, bp);
    if (q->xf < 1.f) {
        q->xf += 1.f / (NB_XF * q->rate); if (q->xf > 1.f) q->xf = 1.f;
        x = x * q->xf + nebula_in(ti, q->old, bp) * (1.f - q->xf);
    }
    float l, r;
    cl_tick(c, x, &l, &r);
    q->side = (l - r) * 0.5f;
    return (l + r) * 0.5f;
}

static void nebula_reset(int ti) {
    cet[ti].ok = 0; cet[ti].gate = 0.f; cet[ti].xf = 1.f; cet[ti].side = 0.f; cet[ti].pulse = 0.f;
    cet[ti].ping.ic1 = cet[ti].ping.ic2 = 0.f; ctap[ti] = 0.f; cet[ti].ph = 0.f; cet[ti].rng = 0x9E3779B9u + (uint32_t)ti * 2654435761u;
}
#endif

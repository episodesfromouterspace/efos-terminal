/* EFOS core: FM-perc engine with noise layer, modulation and sequencer.
 * See efs_core.h. No libc, no allocation; all state is static. */
#include "efs_core.h"
#include "efs_math.h"
static inline float env_shape(float x, float c);

#define BLACK_CENTER_HZ 6000.f

typedef struct {
    /* oscillators */
    float pc, pm, mprev, mfb;
    /* envelopes */
    float amp, peak, aph, ainc, a0, dcoef, atk;   /* attack: phase 0 -> 1, its step, the level it started from */
    float ex, ph, dph;                      /* decay: exponential part, linear phase 1 -> 0 and its step (CURVE blends them) */
    float penv, pcoef, ienv, icoef;
    float fy, fy0, fex, fph, faph, fainc, fdcoef, fdph;   /* filter envelope (CHORD, SHARK): level, attack start, decay parts, attack phase */
    int   fst;                              /* filter envelope stage: 0 off, 1 attack, 2 decay */
    float hold;                             /* HOLD: samples left at full level after the attack, < 0 = until the sound ends */
    int   attacking, active, drop;          /* drop: a drone fades out (track muted or transport stopped) */
    float vel;
    /* noise layer */
    float pk0, pk1, pk2, brown;
    float ic1, ic2, a1, a2, a3, k, bgain;   /* black noise filter */
    float lf, lc;                           /* log2 cutoff now / centre */
    float pop_rate;
    float cp, cd;                           /* CHAOS, VAR.P, VAR.D: pitch factor and DECAY knob offset of this hit */
    float taph;                             /* THUMP ATTACK: how far the fade-in is, 0..1 */
    float ta[3], tb, tprev;                 /* Textuur: phases of the three A voices and of B, last output */
} Voice;

typedef struct {
    float p[EFS_PARAM_COUNT];
    int   mute;
    uint8_t route[8];                       /* sources per macro, see efs_set_route */
    int   mdst[8];                          /* a source's destination beyond the 8 macros: a param, EFS_MD_TUNE, or -1 (efs_set_mdest) */
    int   mon[8]; float msv[8], mmod[8];    /* this block: param moved by source k, its value before and after (put back after the block) */
    /* modulation */
    struct { long cyc; float a, b; double fph; } lfo[4];   /* fph: phase of a free-running LFO */
    struct { long cyc; float ring[16]; int idx; float out, target; } rnd[2];
    float menv, menv2;
    int   menv_stage, menv2_stage;                       /* 0 off, 1 attack, 2 decay */
    /* derived per block */
    float f0, f0n, ratio, idx, fb, oct, drive, nmix, level, level_cur;   /* f0n: f0 without the CHAOS pitch */
    float pst;                             /* the pitch in semitones from C4, with the lane (NEBULA) */
    int   ncolor;
    int   engine;                          /* 0 FM-PERC, 1..4 Textuur FM RING SYNC SWARM */
    float morph, warp, spread, xmod;       /* Textuur macros, derived per block */
    float curve, penv, fold;               /* CURVE (all), P.ENV and FOLD (Textuur) */
    float gdrive, tatk;                    /* DRIVE of the engines without one of their own; THUMP ATTACK in s */
    float fcur;                            /* FILTER knob, smoothed per block */
    signed char mo[EFS_MAX_STEPS];         /* TURING+ live hits (Lef 17 dec): the step plays this many hundredths of a step late, 0 = on the grid */
    unsigned char sv[EFS_MAX_STEPS];       /* its velocity 1..127, 0 = as the pattern plays it */
    double pend; int pend_rd, pend_pass;   /* a hit waiting for its delay: samples left, the step it belongs to */
    int   ufst;                            /* universal filter envelope: 0 off, 1 attack, 2 decay, 3 sustain, 4 release */
    float ufv, uft, ufg, ufr0;             /* its level, time in the stage (s), gate length from the hit (s), level at the release */
    float lpi, lpo, lg, lgt;               /* FX level match: power in / out of the two slots, gain and its target */
    /* sequencer */
    uint32_t st[4];                        /* the steps, 32 per word (128) */
    uint32_t gs[4];                        /* VAR.2: steps that are added ghost notes, played softer */
    uint32_t sl[4], ac[4];                 /* ACID: slide and accent steps */
    int   len, pos, loops;
    unsigned char cond[EFS_MAX_STEPS];     /* TRIG CONDITIONS per step, 0 = none (see cond_pass) */
    unsigned char prio[EFS_MAX_STEPS];     /* TRIG.D: the rank of each step that is on, 0 = stays longest */
    int   arp_on, arp_n, arp_k, arp_dir, arp_par, arp_mode; float arp_l[32], arp_vel, arp_cnt, arp_gap, arp_gcnt, arp_sw; double arp_left;   /* ARP (PITCH 3): the notes, where it is, samples to the next note and to the gate end, to the end of the step */
    int   rd;                              /* the step read for the step now (pos shifted by TRIG.R) */
    int   rot_e, keep_e;                   /* TRIG.R / TRIG.D read at the start of each loop: shift of the reading position, number of ranks that play (-1 = all) */
    int   cpre;                            /* result of the last condition met on this track (PRE, and NEI of the track after it) */
    int   fill;                            /* FILL held for this track */
    int   cdi;                             /* clock divider index of the last block */
    float notes[EFS_MAX_STEPS];            /* pitch lane in semitones */
    float scl[EFS_MAX_STEPS]; int nscl;    /* RANGE on: the scale notes within the range; random pitch and pitch modulation snap to them (0 = free) */
    int   plen, ppos;
    float ps, pt;                          /* pitch now (glides) and target, semitones */
    float acc[EFS_MAX_STEPS];              /* RND VOL: a fixed random accent per step, 0..1 */
    long  trig_clk;                        /* frame of the last hit: a listened hit on the same frame is not doubled */
    long  vd_idx; float vd_r;              /* VAR.D: the grid cell of CLK.D and its random value */
    int   fxw[2], fxl[2];                  /* TYPE.1 / TYPE.2 modulated: the slot type wanted now, and the one sounding (taken over on a hit; -1 = the knob's type) */
    float tymod[2];                        /* this block's modulation on the slot types */
    int   rat_n;                           /* CHAOS roll: hits still to come, samples between them, to the next, their velocity */
    float rat_gap, rat_cnt, rat_vel;
    int   rep;                             /* REPEAT pad + 1 held on this track, 0 = none */
    float tw, twt, twc;                    /* TUNE: the drift now (-1..1), where it heads, samples until it picks a new target */
    double count, sdur;                     /* samples to the next step, and the length of this step (PLOCK.G) */
    uint32_t rng;
    uint32_t hrng, hrng_loop;              /* the random draws of a hit (PROB, conditions, VAR.D ...): apart from rng, so a loop can be replayed (LOOP LOCK) */
    int lloop;                             /* LOOP LOCK: every pass starts from the draws of the last pass */
    Voice v;
} Track;

static Track tr[EFS_TRACKS];
static float sr = 44100.f, inv_sr = 1.f / 44100.f;
static float out_l[EFS_MAX_BLOCK], out_r[EFS_MAX_BLOCK];
static float bpm = 120.f, volume = 0.8f, vgain = 0.64f;
static float scenv[EFS_TRACKS], scg[EFS_TRACKS], screl;   /* SIDECHAIN: level follower of each track, duck gain of each track, release */
static float scraw[EFS_TRACKS], scfz[EFS_TRACKS], scfe[EFS_TRACKS], scte[EFS_TRACKS] = { 9, 9, 9, 9, 9, 9, 9, 9 }; static long sclast[EFS_TRACKS]; static float fxsh[EFS_TRACKS][3];   /* FX slot 2 twin for the right side of a GRAIN / SPRING in slot 1: filter state, crush hold */   /* SIDECHAIN: each track's output, the detector filter, its follower, the per-hit duck phase (>= 1 = idle), the last source hit seen */
#define HR 0.25f                           /* master headroom: -12 dB (Lef 4 dec; was -6 dB): 8 tracks peak about +10 dB on the bus */
/* ANALOG SUMMING (Lef 4 dec): the mix bus as a summing amp: linear at normal levels, a soft, slightly asymmetric rounding
   (even harmonics) only when many loud tracks pile up, about -0.6 dB at +10 dB of sum; a DC blocker takes the offset away */
static float tpk[EFS_TRACKS];   /* per-track peak (after LEVEL and effects, before the master) since the screen last asked */
static float sumx[2], sumy[2], opk;   /* opk: the output peak since the screen last asked (before the ceiling) */
static inline float sum_amp(float x, int c) {
    float y = (efs_tanh(0.6f * x + 0.04f) - 0.0399787f) * (1.f / 0.6f);
    float o = y - sumx[c] + 0.9995f * sumy[c]; sumx[c] = y; sumy[c] = o; return o; }
/* OUTPUT (Lef 4 dec): clean up to -3 dBFS, above it a soft knee that never passes -0.3 dBFS (was a tanh on everything) */
static inline float out_ceil(float x) {
    const float t = 0.708f, c = 0.966f; float a = x < 0.f ? -x : x;
    if (a <= t) return x;
    a = t + (c - t) * efs_tanh((a - t) / (c - t));
    return x < 0.f ? -a : a; }
static int   playing, gpos;
static int   mlen;                         /* MASTER LENGTH in 16ths, 0 = off */
static long  fclk;                        /* frames since start, for trig_clk */
static uint32_t hits;                    /* tracks that fired since efs_hits(), for the pad flash */
static int   gsince;                      /* samples since the last 16th, for the stutter start */
static double gcount;
static uint32_t gen_lo, gen_hi;

static float g[EFS_G_COUNT];
static double steppos;                      /* 16th notes since play, with fraction; free-running when stopped */

static const float CDIV[8] = { 8.f, 4.f, 3.f, 2.f, 1.f, 0.5f, 1.f / 3.f, 0.25f };

/* ---------- helpers ---------- */
static inline uint32_t xr(uint32_t *s) { uint32_t x = *s; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return *s = x; }
static inline float rnd01(uint32_t *s) { return (float)(xr(s) >> 8) * (1.f / 16777216.f); }
static inline float rndpm(uint32_t *s) { return rnd01(s) * 2.f - 1.f; }

/* coefficient for an exponential fall to -60 dB in t seconds */
static inline float fall_coef(float t, float rate) { return efs_exp2(-9.9658f / (t * rate)); }

#define BIT4(a, s) ((int)(((a)[((s) >> 5) & 3] >> ((s) & 31)) & 1u))
static inline int step_on(const Track *t, int s) {
    return BIT4(t->st, s);
}

#include "efs_fx.h"
#include "efs_send.h"
#include "efs_strip.h"
static Strip strip[EFS_TRACKS];
#include "efs_stutter.h"
#include "efs_acid.h"
#include "efs_dust.h"
#include "efs_chord.h"
#include "efs_shark.h"
#include "efs_hive.h"
#include "efs_sid.h"
#include "efs_matter.h"
#include "efs_hands.h"
#include "efs_nebula.h"
#include "efs_thump.h"
#include "efs_sophie.h"
#include "efs_snare.h"
#include "efs_sample.h"
#include "efs_grain.h"
#include "efs_wt.h"
#include "efs_noise.h"
static Noise nzs[EFS_TRACKS];
#include "efs_s101.h"
#include "efs_korg.h"
#define TANK_ENGINE 19
static TankCore tankst[EFS_TRACKS];   /* TANK engine (efs_tank.h, via efs_fx.h) */
static float tkping[EFS_TRACKS];
/* a source on a param: added and kept in 0..1; on SAMPLE INDEX it wraps round (past the last slice = slice 1 again),
   so a full-depth LFO reaches every slice from any knob position (Lef 18 nov) */
static inline float mod_add(int d, float p, float x) {
    if (d == EFS_SM_START) { float y = p + x; y -= (float)(int)y; if (y < 0.f) y += 1.f; return y; }   /* START goes round: a RAMP runs through the whole sample, RANDOM jumps anywhere (Lef 26 nov) */
    if (d != EFS_SM_INDEX) return efs_clamp(p + x, 0.f, 1.f);
    float y = p * (127.f / 128.f) + x; y -= (float)(int)y; if (y < 0.f) y += 1.f;    /* sm_idx reads p x 127/128: wrap in that range */
    return efs_clamp(y * (128.f / 127.f), 0.f, 1.f);
}

/* tiny values that decay forever become denormals, which are very slow (also in WebAssembly): flush them per block */
static float dn = 1e-15f;
static float lm_c;                          /* FX level match: about 0.8 s */
static inline void ftz(float *x) { if (*x > -1e-15f && *x < 1e-15f) *x = 0.f; }

static float fbz[EFS_TRACKS], fblp[EFS_TRACKS];   /* FB.AUX: last output and the tone filter state */
static Svf tflp[EFS_TRACKS], tfhp[EFS_TRACKS];   /* FILTER per track: low-pass then high-pass in series, both open in the middle */

static Fx     fx[EFS_TRACKS][2];
static Vt fxvt[EFS_TRACKS][2];               /* VOCODER, AUTOTUNE */
static AwState fxaw[EFS_TRACKS][2];          /* GRID FX LIBRARY: the Airwindows state of each slot */
static Dust   dust[EFS_TRACKS];
static Chord  chord[EFS_TRACKS];
static Matter matter[EFS_TRACKS];
static Hands  hands[EFS_TRACKS];
#define LK_LANES 16
#define GL_STEPS 256                       /* global lanes: up to 16 bars */
typedef struct { int par[LK_LANES]; float base[LK_LANES]; float v[LK_LANES][GL_STEPS]; } Lanes;
static Lanes lk[EFS_TRACKS + 1];           /* REC: motion lanes per track (64 steps used), then the global lanes */
static int gl_len = 64;                    /* global lanes: steps of the master clock before they repeat */
static inline void lanes_step(Lanes *l, float *p, int s) {   /* this step's recorded values, or back to the normal value */
    for (int k = 0; k < LK_LANES; k++) { int q = l->par[k]; if (q < 0) continue; float x = l->v[k][s]; p[q] = x >= 0.f ? x : l->base[k]; }
}
static int lanes_set(Lanes *l, float *p, int q, float v, int s) {      /* a normal value comes in: 1 = this step keeps its recording */
    int keep = 0;
    for (int k = 0; k < LK_LANES; k++) if (l->par[k] == q) { l->base[k] = v; if (s >= 0 && l->v[k][s] >= 0.f) keep = 1; }
    if (!keep) p[q] = v;
    return keep;
}
/* a track lane's value on step s (Lef 22 nov): its lock; else the lock of the last trigger before it, held over empty steps,
   while a trigger without a lock plays the knob again; PLOCK.H: held over every step until the next lock (round the pattern) */
static inline float lane_val(const Lanes *l, int k, int s, int len, int hold, const Track *t) {
    float x = l->v[k][s]; if (x >= 0.f) return x;
    if (!hold && step_on(t, s)) return l->base[k];
    for (int j = 1; j < len; j++) { int q = s - j; if (q < 0) q += len; x = l->v[k][q]; if (x >= 0.f) return x; if (!hold && step_on(t, q)) break; }
    return l->base[k];
}
static inline void track_lanes_step(Lanes *l, float *p, int s, int len, const Track *t) {
    int hold = p[EFS_LK_HOLD] > 0.5f; if (len < 1) len = 1;
    for (int k = 0; k < LK_LANES; k++) { int q = l->par[k]; if (q >= 0) p[q] = lane_val(l, k, s, len, hold, t); }
}
static void lanes_lane(Lanes *l, float *p, int n, int k, int q) {
    if (k < 0 || k >= LK_LANES) return;
    if (q < 0 || q >= n) q = -1;
    if (l->par[k] == q) return;
    if (l->par[k] >= 0) p[l->par[k]] = l->base[k];                      /* off or another param: the old one goes back to normal */
    l->par[k] = q;
    if (q < 0) return;
    l->base[k] = p[q];
    for (int j = 0; j < LK_LANES; j++) if (j != k && l->par[j] == q) l->base[k] = l->base[j];   /* already recorded elsewhere: same normal value */
    for (int s = 0; s < GL_STEPS; s++) l->v[k][s] = -1.f;
}
static float  fxbuf[EFS_TRACKS][2][FX_BUF];
static Clouds clouds[EFS_TRACKS][2], clsend[2];   /* GRAIN state per slot and per send */
static ClModes fxmx[EFS_TRACKS][2];             /* NEBULA (GRID FX) modes per slot */
static Spring springs[EFS_TRACKS][2], spsend[2][SP_N];  /* SPRING state per slot and per send */
static Loop   loops[2];
static Master mst;
static Plate  plates[2];
static float  sdbuf[2][2][SD_BUF];
static Send   snd[2];
static CloudSeed csrev[2];                   /* CLOUDSEED state per send */
static Comp   comp;
static Stut   stu[EFS_TRACKS + 1];           /* 8 tracks, then the master repeat */
static float  stbuf[EFS_TRACKS + 2][ST_BUF];
static StP    stp[EFS_TRACKS + 1];           /* each track's stutter settings, then the master repeat's */
/* PROB (was AUTO): counts down the 16ths of a running PROB stutter; the stutter itself starts on a hit (prob_hit) */
static uint32_t auto_rng = 0xA170u;
static void stut_auto(void) {
    for (int i = 0; i < EFS_TRACKS; i++) {
        Stut *s = &stu[i]; float a = tr[i].p[EFS_STAUTO];
        if (s->auto16 > 0 && --s->auto16 == 0 && !s->held) stut_set(s, 0);
        (void)a;
    }
}
static const float REP16[8] = { 0.5f, 1.f, 2.f, 3.f, 4.f, 8.f, 16.f, 4.f };

/* ---------- Textuur: wavetable built at start-up, 8 frames from sine to metal ---------- */
#define WT_N 512
#define WT_F 8
static float wt[WT_F][WT_N + 1];          /* one extra sample for interpolation */
static void wt_build(void) {
    uint32_t r = 0x7E57u;
    for (int f = 0; f < WT_F; f++) {
        float peak = 0.f;
        for (int i = 0; i < WT_N; i++) wt[f][i] = 0.f;
        for (int h = 1; h <= 32; h++) {
            float a = 0.f, ph = 0.f, fh = (float)h;
            switch (f) {
            case 0: a = h == 1 ? 1.f : 0.f; break;                                 /* sine */
            case 1: a = (h & 1) ? ((h & 2) ? -1.f : 1.f) / (fh * fh) : 0.f; break;  /* triangle */
            case 2: a = 1.f / fh; break;                                           /* saw */
            case 3: a = (h & 1) ? 1.f / fh : 0.f; break;                           /* square */
            case 4: a = efs_sin2pi(fh * 0.125f) / fh; break;                       /* 25 % pulse */
            case 5: a = (h == 1 ? 0.6f : 0.f) + efs_exp(-(fh - 6.f) * (fh - 6.f) / 4.f); break;    /* formant low */
            case 6: a = (h == 1 ? 0.5f : 0.f) + efs_exp(-(fh - 13.f) * (fh - 13.f) / 6.f) * ((h & 1) ? 1.f : 0.4f); break;
            default: a = rnd01(&r) / efs_exp2(efs_log2(fh) * 0.7f); ph = rnd01(&r); break;   /* metal */
            }
            if (a == 0.f) continue;
            for (int i = 0; i < WT_N; i++) wt[f][i] += a * efs_sin2pi(fh * (float)i / (float)WT_N + ph);
        }
        for (int i = 0; i < WT_N; i++) { float x = wt[f][i] < 0.f ? -wt[f][i] : wt[f][i]; if (x > peak) peak = x; }
        for (int i = 0; i < WT_N; i++) wt[f][i] /= peak;
        wt[f][WT_N] = wt[f][0];
    }
}
/* read at phase 0..1 and morph 0..1 (between frames) */
static inline float wt_read(float ph, float morph) {
    float fp = morph * (float)(WT_F - 1); int f = (int)fp; if (f > WT_F - 2) f = WT_F - 2; float ff = fp - (float)f;
    float ip = ph * (float)WT_N; int i = (int)ip; if (i > WT_N - 1) i = WT_N - 1; float fi = ip - (float)i;
    float a = wt[f][i] + (wt[f][i + 1] - wt[f][i]) * fi, b = wt[f + 1][i] + (wt[f + 1][i + 1] - wt[f + 1][i]) * fi;
    return a + (b - a) * ff;
}
/* SHAPE: bend the phase (phase distortion); w = 0.5 is straight */
static inline float warp(float ph, float w) { return ph < w ? ph * 0.5f / w : 0.5f + (ph - w) * 0.5f / (1.f - w); }
static inline float wrap1(float x) { return x - (float)(int)x + (x < 0.f ? 1.f : 0.f); }

/* clock divider choices for EFS_CDIV, slowest first: 0..7 = /8 /4 /3 /2 1 x2 x3 x4 */
static int efs_cdiv_index(float v) { int i = (int)(v * 8.f); return i < 0 ? 0 : (i > 7 ? 7 : i); }

/* black noise filter: black_coefs and black_tick live in efs_matter.h, shared with the MATTER engine */

/* ---------- block-rate parameters and modulation ---------- */
static float scl_snap(const Track *t, float st) {          /* the nearest note of the track's range in its scale */
    float best = st, e = 1e9f;
    for (int i = 0; i < t->nscl; i++) { float d = t->scl[i] - st; if (d < 0.f) d = -d; if (d < e) { e = d; best = t->scl[i]; } }
    return best;
}

static inline int follow_src(const Track *t) {            /* -1 off, else the track whose lane position picks this track's note */
    int l = (int)(t->p[EFS_FOLLOW] * 9.f); if (l > 8) l = 8;
    return l - 1;
}

static void update_track(Track *t, int frames) {
    float dt = (float)frames * inv_sr;
    {   /* PLOCK.G: over the last part of a step every P-locked knob moves to the next step's value */
        float gl = t->p[EFS_LK_GLIDE]; Lanes *l = &lk[t - tr];
        if (playing && gl > 0.002f && t->pos >= 0 && t->sdur > 0.0) {
            int len = t->len < 1 ? 1 : t->len, s = t->pos % len, sn = (s + 1) % len, hold = t->p[EFS_LK_HOLD] > 0.5f;
            float f = 1.f - (float)(t->count / t->sdur), g0 = 1.f - gl;
            if (f < 0.f) f = 0.f; if (f > 1.f) f = 1.f;
            for (int k = 0; k < LK_LANES; k++) { int q = l->par[k]; if (q < 0) continue;
                float vs = lane_val(l, k, s, len, hold, t), vn = lane_val(l, k, sn, len, hold, t);
                t->p[q] = f > g0 ? vs + (vn - vs) * (f - g0) / gl : vs; }
        }
    }
    float m[8], src[8];                      /* sources in route-bit order: LFO1 LFO2 ENV RND-A RND-B LFO3 LFO4 ENV2 */
    int ncyc[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };         /* a source started a new cycle this block (for the REC destination) */
    /* tempo-synced LFOs: one cycle lasts d sixteenths (PAT = this track's pattern) */
    static const float RATE_STEPS[EFS_RATES] = { 0.f, 128.f, 64.f, 32.f, 16.f, 8.f, 4.f, 2.f, 1.f, 0.5f, 0.25f, 0.125f, 0.0625f };
    float pat = (float)t->len * CDIV[efs_cdiv_index(t->p[EFS_CDIV])];
    float step_s = 60.f / (bpm * 4.f);
    for (int i = 0; i < 6; i++) {           /* i: 0 LFO1, 1 LFO2, 2 RND-A, 3 RND-B, 4 LFO3, 5 LFO4 */
        int lf = i < 2 || i >= 4, li = i >= 4 ? i - 2 : i;
        int pRT = li >= 2 ? (li == 2 ? EFS_L3RT : EFS_L4RT) : EFS_L1RT + 2 * li, pDP = li >= 2 ? (li == 2 ? EFS_L3DP : EFS_L4DP) : EFS_L1DP + 2 * li,
            pHZ = li >= 2 ? (li == 2 ? EFS_L3HZ : EFS_L4HZ) : EFS_L1HZ + li, pPH = li >= 2 ? (li == 2 ? EFS_L3PH : EFS_L4PH) : EFS_L1PH + li,
            pWV = li >= 2 ? (li == 2 ? EFS_L3WV : EFS_L4WV) : EFS_L1WV + li, pOF = li >= 2 ? (li == 2 ? EFS_L3OF : EFS_L4OF) : EFS_L1OF + li;
        float rv = lf ? t->p[pRT] : t->p[i == 2 ? EFS_RART : EFS_RBRT];
        int ri = (int)(rv * (float)EFS_RATES); if (ri > EFS_RATES - 1) ri = EFS_RATES - 1;
        double d = ri == 0 ? pat : RATE_STEPS[ri];
        double x = steppos / d;
        if (lf && t->p[pHZ] > 0.f) {                                       /* free in Hz, off the clock */
            t->lfo[li].fph += (double)(0.05f * efs_exp2(t->p[pHZ] * 10.97f) * dt);   /* 0.05..100 Hz */
            x = t->lfo[li].fph;
        }
        if (lf) x += (double)t->p[pPH];                                    /* PHASE: the wave starts further on in its cycle */
        long cyc = (long)x; if ((double)cyc > x) cyc--;
        float ph = (float)(x - (double)cyc);
        if (lf) {
            int so = li >= 2 ? li + 3 : li;
            if (cyc != t->lfo[li].cyc) { ncyc[so] = 1; t->lfo[li].cyc = cyc; t->lfo[li].a = t->lfo[li].b; t->lfo[li].b = rndpm(&t->rng); }
            int wv = (int)(t->p[pWV] * 7.f); if (wv > 6) wv = 6;
            float y;
            switch (wv) {
            case 0: y = efs_sin2pi(ph); break;
            case 1: y = 1.f - 4.f * (ph < 0.5f ? 0.5f - ph : ph - 0.5f); break;
            case 2: y = 2.f * ph - 1.f; break;
            case 3: y = 1.f - 2.f * ph; break;
            case 4: y = ph < 0.5f ? 1.f : -1.f; break;
            case 5: y = t->lfo[li].b; break;
            default: y = t->lfo[li].a + (t->lfo[li].b - t->lfo[li].a) * ph; break;
            }
            src[so] = (y + t->p[pOF] * 2.f - 1.f) * t->p[pDP] * 0.5f;   /* OFFSET moves the swing, AMOUNT 0 = nothing */
        } else {
            int k = i - 2, base = k ? EFS_RBRT : EFS_RART;
            int len = 1 + (int)(t->p[base + 3] * 15.99f);
            if (cyc != t->rnd[k].cyc) {
                ncyc[3 + k] = 1; t->rnd[k].cyc = cyc;
                int j = t->rnd[k].idx % len;
                if (t->p[k ? EFS_RBLOOP : EFS_RALOOP] > 0.5f) t->rnd[k].target = t->rnd[k].ring[j];
                else t->rnd[k].target = t->rnd[k].ring[j] = rndpm(&t->rng);
                t->rnd[k].idx = (j + 1) % len;
            }
            float sl = t->p[base + 2];
            float c = sl <= 0.f ? 1.f : 1.f - efs_exp(-dt / (sl * (float)d * step_s));
            t->rnd[k].out += (t->rnd[k].target - t->rnd[k].out) * c;
            src[3 + k] = t->rnd[k].out * t->p[base + 1] * 0.5f;
        }
    }
    {   /* mod ENV and ENV2: each hit rises to 1 over ATTACK, then falls to 0 over DECAY (both 4 s x value squared, linear) */
        for (int e = 0; e < 2; e++) {
            float *mv = e ? &t->menv2 : &t->menv; int *st = e ? &t->menv2_stage : &t->menv_stage;
            float vA = t->p[e ? EFS_E2ATK : EFS_EATK], vD = t->p[e ? EFS_E2DCY : EFS_EDCY];
            float at = 4.f * vA * vA, dc = 4.f * vD * vD;
            if (at <= 0.f && dc <= 0.f) { *mv = 0.f; *st = 0; }   /* both OFF: no envelope */
            else if (*st == 1) { *mv = at > dt ? *mv + dt / at : 1.f; if (*mv >= 1.f) { *mv = 1.f; *st = 2; } }
            else if (*st == 2) { *mv = dc > dt ? *mv - dt / dc : 0.f; if (*mv <= 0.f) { *mv = 0.f; *st = 0; } }
        }
    }
    src[2] = t->menv * t->p[EFS_EDEPTH];
    src[7] = t->menv2 * t->p[EFS_E2DEPTH];
    { Smp *q = &smp[t - tr]; ncyc[2] = q->env_new; ncyc[7] = q->env_new; q->env_new = 0; }
    float tune_mod = 0.f;                    /* sources on TUNE: a stepless pitch offset, +-12 semitones at full depth */
    t->tymod[0] = t->tymod[1] = 0.f;
    for (int k = 0; k < 8; k++) {           /* sources on a param beyond the macros: it moves for this block only (efs_render puts it back) */
        int d = t->mdst[k]; t->mon[k] = 0;
        if (d == EFS_MD_TUNE) { tune_mod += src[k]; continue; }
        if (d == EFS_MD_REC) {               /* SAMPLE: a new cycle with some depth starts a recording */
            static const int DEP[8] = { EFS_L1DP, EFS_L2DP, EFS_EDEPTH, EFS_RADP, EFS_RBDP, EFS_L3DP, EFS_L4DP, EFS_E2DEPTH };
            if (ncyc[k] && SM_ENG(t->engine) && t->p[DEP[k]] > 0.01f) sm_start((int)(t - tr));
            continue; }
        if (d == EFS_FX1_TYPE || d == EFS_FX2_TYPE) { t->tymod[d == EFS_FX2_TYPE] += src[k]; continue; }   /* TYPE.1 / TYPE.2: handled with the slots */
        if (d < 8 || d >= EFS_PARAM_COUNT) continue;
        int j = 0; while (j < k && !(t->mon[j] && t->mdst[j] == d)) j++;
        if (j < k) { t->p[d] = mod_add(d, t->p[d], src[k]); t->mmod[j] = t->p[d]; continue; }
        t->mon[k] = 1; t->msv[k] = t->p[d]; t->p[d] = mod_add(d, t->p[d], src[k]); t->mmod[k] = t->p[d];
    }
    for (int i = 0; i < 8; i++) {
        float x = t->p[i];
        for (int k = 0; k < 8; k++) if ((t->route[i] >> k) & 1) x += src[k];
        m[i] = efs_clamp(x, 0.f, 1.f);
    }

    Voice *v = &t->v;
    float gl = t->p[EFS_GLIDE];                                           /* pitch lane glide */
    t->ps = gl <= 0.f ? t->pt : t->ps + (t->pt - t->ps) * (1.f - efs_exp(-dt / (gl * gl * (2.f / 3.f))));   /* PORTA: arrives in about 2 s x knob squared (max 2 s) */
    t->f0n   = 20.f * efs_exp2(m[EFS_PITCH] * 8.f + t->ps / 12.f);           /* 20 Hz..5 kHz, plus the pitch lane */
    t->f0    = t->f0n * v->cp;
    t->pst   = m[EFS_PITCH] * 96.f + t->ps - 44.5137f;                 /* semitones from C4 (12 log2(261.63 / 20) = 44.51) */
    if (t->nscl > 0) {                     /* RANGE on: pitch modulation steps through the notes of the range */
        float mod = (m[EFS_PITCH] - t->p[EFS_PITCH]) * 96.f;
        if (mod > 0.01f || mod < -0.01f) {
            t->f0 = 20.f * efs_exp2(t->p[EFS_PITCH] * 8.f + (t->ps + scl_snap(t, t->pt + mod) - t->pt) / 12.f) * v->cp;
            t->f0n = t->f0 / v->cp;
            t->pst = t->p[EFS_PITCH] * 96.f + t->ps + scl_snap(t, t->pt + mod) - t->pt - 44.5137f;
        }
    }
    {   float tu = t->p[EFS_TUNE];          /* TUNE: every 0.3..1.5 s a new target, glided to slowly, so the pitch howls around its note */
        t->twc -= dt;
        if (t->twc <= 0.f) { t->twt = rndpm(&t->rng); t->twc = 0.3f + 1.2f * rnd01(&t->rng); }
        t->tw += (t->twt - t->tw) * (1.f - efs_exp(-dt * 1.2f));
        if (tu > 0.f) { float c = t->tw * tu * tu * 0.6f; t->f0 *= efs_exp2(c / 12.f); t->f0n *= efs_exp2(c / 12.f); t->pst += c; }
        if (tune_mod != 0.f) { float c = tune_mod * 24.f; t->f0 *= efs_exp2(c / 12.f); t->f0n *= efs_exp2(c / 12.f); t->pst += c; } }
    if (v->cd != 0.f && t->engine != SID_ENGINE) m[EFS_DECAY] = efs_clamp(m[EFS_DECAY] + v->cd, 0.f, 1.f);   /* VAR.D: knob steps added to DECAY, so it also works from DECAY 0 (Lef 20 nov); every engine reads this m */
    float d = m[EFS_DECAY];
    int e = t->engine, lng = e == 1 || e == 2 || e == 3 || e == 4 || e == DUST_ENGINE || e == CHORD_ENGINE || e == SHARK_ENGINE
                           || e == HIVE_ENGINE || e == NEBULA_ENGINE || e == WAVE_ENGINE || e == SAMPLE_ENGINE || e == NOISE_ENGINE || e == GRAIN_ENGINE;   /* SAMPLE up to 8 s too (Lef 4 dec) */
    float decay = lng ? 8.f * d * d * d : (e ? 4.f : 2.f) * d * d;     /* 0 = off, then 4 s (FM percussion 2 s, Lef 14 nov) x knob squared;
                                                                          the synths (TEX, DUST, J60, SHARK, HIVE, NEBULA, WAVETABLE) 8 s x knob cubed: the middle stays 1 s (Lef 25 nov) */
    float a = t->p[EFS_ATTACK];                                            /* Shift + DECAY */
    v->atk = 4.f * a * a;                                                  /* 0..4 s, same curve */
    if (!(t->p[EFS_DECAY] > 0.996f && t->engine && t->engine != HANDS_ENGINE && t->engine != THUMP_ENGINE && t->engine != SNARE_ENGINE && t->engine != WDRUM_ENGINE && t->engine != TANK_ENGINE) && v->atk > decay)
        v->atk = decay;                    /* the attack never outlasts the decay: a short DECAY always sounds short (a drone keeps its attack) */
    v->dcoef = decay > 0.0002f ? fall_coef(decay, sr) : 0.f;
    v->icoef = decay > 0.0002f ? fall_coef(decay * 0.5f, sr) : 0.f;
    v->dph = decay > 0.0002f ? inv_sr / decay : 1.f;
    {   /* CURVE turned while a note rings (1.0.8, Lef: ticks on SHARK): the shape moves in small steps, so the level never jumps; a big jump (P-lock, preset) or silence snaps */
        float ct = t->p[EFS_CURVE], dc = ct - t->curve, mx = 0.00002f * (float)frames;
        if (!t->v.active || dc > 0.25f || dc < -0.25f || (dc >= -mx && dc <= mx)) t->curve = ct; else t->curve += dc > 0.f ? mx : -mx; }
    t->fold = t->p[EFS_FOLD];
    t->gdrive = 1.f + 19.f * t->p[EFS_GDRIVE] * t->p[EFS_GDRIVE];
    t->tatk = 4.f * t->p[EFS_TATK] * t->p[EFS_TATK];
    {   float fa = t->p[EFS_FATK], fd = m[EFS_SWEEP], fat = 4.f * fa * fa, fdec = 4.f * fd * fd;   /* CHORD, SHARK: the filter envelope, same times as the amp */
        v->fainc = fat > 0.0005f ? inv_sr / fat : 2.f;
        v->fdcoef = fdec > 0.0002f ? fall_coef(fdec, sr) : 0.f;
        v->fdph = fdec > 0.0002f ? inv_sr / fdec : 1.f; }
    t->engine = (int)(t->p[EFS_ENGINE] * (float)EFS_ENGINES); if (t->engine >= EFS_ENGINES) t->engine = EFS_ENGINES - 1;
    if (t->engine) {                       /* Textuur: same macros, its own meaning */
        t->morph = t->p[EFS_COLOR];
        t->warp = 0.5f - m[EFS_SHAPE] * 0.45f;
        t->spread = m[EFS_SWEEP] * m[EFS_SWEEP] * 0.03f;                  /* up to about +-50 cents */
        t->xmod = m[EFS_DRIVE];
        t->penv = t->p[EFS_PENV];
        if (t->p[EFS_DECAY] > 0.996f && t->engine != HANDS_ENGINE && t->engine != THUMP_ENGINE && t->engine != SNARE_ENGINE && t->engine != WDRUM_ENGINE && t->engine != TANK_ENGINE) {       /* the knob fully open: a drone (modulation never makes one) */
            v->dcoef = v->drop ? fall_coef(0.15f, sr) : 1.f;
            v->dph = v->drop ? inv_sr / 0.15f : 0.f;
            if (v->drop) v->attacking = 0;
        }
    }
    t->ratio = 0.5f * efs_exp2(m[EFS_SHAPE] * 4.f);                       /* 0.5..8 */
    float co = t->p[EFS_COLOR];                                           /* Shift + FILTER */
    t->idx   = co * (0.25f + co) * 2.f;                                    /* 0..2.5 cycles, audible from the start */
    t->fb    = co > 0.35f ? (co - 0.35f) * (co - 0.35f) * 0.7f : 0.f;      /* grows gently up to ~0.3 */
    /* FILTER: left = low-pass 20 kHz down to 60 Hz, middle (0.47..0.53) open, right = high-pass 20 Hz up to 14 kHz */
    t->fcur += ((t->engine == ACID_ENGINE || t->engine == CHORD_ENGINE || t->engine == SHARK_ENGINE || t->engine == SID_ENGINE || t->engine == S101_ENGINE || t->engine == MS20_ENGINE || t->engine == KP6_ENGINE || t->engine == HIVE_ENGINE ? 0.5f : t->engine == THUMP_ENGINE ? t->p[EFS_SH_FILT] : t->engine == NEBULA_ENGINE ? t->p[EFS_NFILT] : m[EFS_FILT]) - t->fcur) * (1.f - efs_exp(-dt * 60.f));
    float fk = t->fcur;
    int ufsyn = t->engine == CHORD_ENGINE || t->engine == SHARK_ENGINE || t->engine == HIVE_ENGINE;   /* 1.0.8: their filter envelope IS this one (voice_tick reads t->ufv); the track filter stays open */
    if (t->ufst && !(t->engine == ACID_ENGINE || t->engine == SID_ENGINE || t->engine == S101_ENGINE || t->engine == MS20_ENGINE || t->engine == KP6_ENGINE)) {
        /* the universal filter envelope (Lef 17 dec): ATTACK, DECAY to SUSTAIN, RELEASE after the gate (the HOLD time, at least attack + decay), CURVE of its own */
        float ta = 4.f * t->p[EFS_UF_ATK] * t->p[EFS_UF_ATK], td = 4.f * t->p[EFS_UF_DEC] * t->p[EFS_UF_DEC], trl = 4.f * t->p[EFS_UF_REL] * t->p[EFS_UF_REL];
        float su = t->p[EFS_UF_SUS], cv = t->p[EFS_UF_CRV];
        t->uft += dt;
        if (t->ufst < 4 && t->uft >= t->ufg) { t->ufr0 = t->ufv; t->ufst = 4; t->uft = 0.f; }
        if (t->ufst == 1) {
            if (ta < 0.002f || t->uft >= ta) { t->ufv = 1.f; t->ufst = 2; t->uft = 0.f; }
            else t->ufv = t->ufr0 + (1.f - t->ufr0) * env_shape(t->uft / ta, cv);
        }
        if (t->ufst == 2) {
            if (td < 0.002f || t->uft >= td) { t->ufv = su; t->ufst = 3; t->uft = 0.f; }
            else { float x = 1.f - t->uft / td, f = cv < 0.5f ? x * (x + (1.f - x) * cv * 2.f) : x + (efs_sqrt(x) - x) * (cv - 0.5f) * 2.f; t->ufv = su + (1.f - su) * f; }   /* left: exponential fall, middle: linear, right: it holds, then drops */
        }
        if (t->ufst == 3) t->ufv = su;
        if (t->ufst == 4) {
            if (trl < 0.002f || t->uft >= trl) { t->ufv = 0.f; t->ufst = 0; }
            else { float x = 1.f - t->uft / trl; t->ufv = t->ufr0 * (cv < 0.5f ? x * (x + (1.f - x) * cv * 2.f) : x + (efs_sqrt(x) - x) * (cv - 0.5f) * 2.f); }
        }
        float dd = (t->p[EFS_UF_AMT] - 0.5f) * 2.f * t->ufv;                    /* -1 .. +1: how far the envelope opens (+) or closes (-) the filter */
        if (!ufsyn && (dd > 0.001f || dd < -0.001f)) {
            int hp = fk > 0.53f; float o = hp ? 1.f - fk : fk; if (o > 0.5f) o = 0.5f;
            o = efs_clamp(o + 0.5f * dd, 0.f, 0.5f);
            fk = hp ? 1.f - o : o;
        }
    }
    float fq = 0.3f + 0.55f * t->p[EFS_SH_RES];                              /* RESO on ENGINE 3: 0 = as it was (0.3) */
    svf_set(&tflp[t - tr], fk < 0.47f ? 20000.f * efs_exp2(-(0.47f - fk) / 0.47f * 8.4f) : 20000.f, fq, sr);
    svf_set(&tfhp[t - tr], fk > 0.53f ? 20.f * efs_exp2((fk - 0.53f) / 0.47f * 9.45f) : 20.f, fq, sr);
    t->oct   = m[EFS_SWEEP] * 4.f;
    float st = t->p[EFS_STIME];
    v->pcoef = fall_coef(st > 0.f ? 0.005f + st * st * 0.395f : 0.01f + m[EFS_SWEEP] * 0.08f, sr);
    if (t->engine == WDRUM_ENGINE) v->pcoef = fall_coef((0.01f + m[EFS_SWEEP] * 0.08f) * efs_exp2((t->p[EFS_DECP] - 0.5f) * 4.f), sr);   /* DEC.P: 4x shorter .. 4x longer */
    t->drive = 1.f + 19.f * m[EFS_DRIVE] * m[EFS_DRIVE];
    t->nmix  = t->engine == CHORD_ENGINE || t->engine == SHARK_ENGINE || t->engine == SID_ENGINE || t->engine == S101_ENGINE || t->engine == MS20_ENGINE || t->engine == KP6_ENGINE || t->engine == HIVE_ENGINE || t->engine == NEBULA_ENGINE || t->engine == THUMP_ENGINE || t->engine == SOPHIE_ENGINE || t->engine == SNARE_ENGINE || t->engine == SAMPLE_ENGINE || t->engine == GRAIN_ENGINE || t->engine == WAVE_ENGINE || t->engine == WDRUM_ENGINE || t->engine == TANK_ENGINE || t->engine == NOISE_ENGINE ? 0.f : m[EFS_NOISE];   /* their NOISE knob is CHORUS / DRIVE / CHAR / SOURCE / DRIVE */
    t->level = m[EFS_LEVEL] * m[EFS_LEVEL];
    t->ncolor = (int)(t->p[EFS_NCOLOR] * 4.f); if (t->ncolor > 3) t->ncolor = 3;

    if (t->ncolor == 3) {
        v->pop_rate = 0.5f * efs_exp2(t->p[EFS_BDENS] * 9.6439f);         /* 0.5..400 per s */
        v->lc = 12.55f - t->p[EFS_BSIZE] * 6.f;                            /* log2(6 kHz) down 6 oct */
        v->lf += rndpm(&t->rng) * t->p[EFS_BFMOD] * 0.15f + (v->lc - v->lf) * 0.02f;
        black_coefs(v, t->p[EFS_BRESO]);
    }

    /* effect slots */
    int ti = (int)(t - tr);
    if (t->engine == ACID_ENGINE) { acid_update(&acid[ti], m, t->p[EFS_COLOR], t->p[EFS_PWM], t->f0, sr); acid[ti].crv = t->p[EFS_CURVE];
        acid[ti].slc = 1.f - efs_exp(-1.f / (0.010f * efs_exp2(t->p[EFS_ACID_SLT] * 5.644f) * sr));   /* TIME.S: 10..500 ms */
        acid[ti].accamt = t->p[EFS_ACID_ACC] * 2.f; }                                                  /* AMT.A: 0..2 x */
    if (t->engine == DUST_ENGINE) dust_update(&dust[ti], m, t->p[EFS_COLOR], t->f0, sr);
    if (t->engine == MATTER_ENGINE) matter_update(&matter[ti], m, t->p[EFS_COLOR], t->p[EFS_CVOICE], t->p[EFS_CCHOR], t->p[EFS_CHPF], t->f0, sr);
    { Matter *u = &matter[ti]; ftz(&u->f1.ic1); ftz(&u->f1.ic2); ftz(&u->f2.ic1); ftz(&u->f2.ic2); ftz(&u->cz); ftz(&u->rbz); ftz(&u->rlz); ftz(&u->bk.ic1); ftz(&u->bk.ic2); }
    if (t->engine == HANDS_ENGINE) hands_update(&hands[ti], m, 50.f / 127.f, 70.f / 127.f, t->ps, sr, v->atk, t->p[EFS_CURVE]);   /* v118: clap band fixed (TONE and COLOR gone), the track FILTER shapes it */
    if (t->engine == HANDS_ENGINE) hands_noise(&hands[ti], t->p[EFS_HN_MIX], t->p[EFS_HN_TYPE], t->p[EFS_HN_ATK], t->p[EFS_HN_DEC], t->p[EFS_HN_FLT], sr);
    { Hands *u = &hands[ti]; ftz(&u->b1.ic1); ftz(&u->b1.ic2); ftz(&u->b2.ic1); ftz(&u->b2.ic2); ftz(&u->z1); ftz(&u->z2); ftz(&u->burst); ftz(&u->tl); }
    if (t->engine == CHORD_ENGINE) { chord_update(&chord[ti], m, t->p[EFS_COLOR], t->p[EFS_CVOICE], t->p[EFS_PWM], t->f0, sr); chord[ti].amt = t->p[EFS_CHAMT]; chord_dco(&chord[ti], &t->p[EFS_J6_WAVE], sr); }
    if (t->engine == SHARK_ENGINE) { shark_update(&shark[ti], m, t->p[EFS_COLOR], t->p[EFS_PWM], t->p[EFS_CVOICE], t->f0); chord_set_chorus(&chord[ti], t->p[EFS_SCHOR], sr); chord[ti].amt = t->p[EFS_CHAMT]; }   /* SHARK borrows the J60 chorus (Lef 17 nov) */
    strip_update(&strip[ti], t->p[EFS_SEQ_L], t->p[EFS_SEQ_M], t->p[EFS_SEQ_F], t->p[EFS_SEQ_H], t->p[EFS_SCOMP], t->p[EFS_BMONO], t->p[EFS_BMONO_F], t->p[EFS_SSAT], t->p[EFS_SCON], sr);
    { Shark *u = &shark[ti]; ftz(&u->y1); ftz(&u->y2); ftz(&u->y3); ftz(&u->y4); }
    if (t->engine == SID_ENGINE) sid_update(&sidv[ti], m, t->p, t->f0, 60.f / (bpm * 4.f) * CDIV[efs_cdiv_index(t->p[EFS_CDIV])] * sr, sr);
    if (t->engine == HIVE_ENGINE) hive_update(&hive[ti], m, t->p[EFS_COLOR], t->p[EFS_PWM], t->p[EFS_CVOICE], t->f0, sr);
    if (t->engine == NEBULA_ENGINE) nebula_update(ti, t, m, sr);
    if (t->engine == MS20_ENGINE) { Ms20 *u = &ms20[ti]; ms20_update(u, m, t->p, t->f0, 60.f / (bpm * 4.f) * CDIV[efs_cdiv_index(t->p[EFS_CDIV])] * sr, sr); ftz(&u->hp.s1); ftz(&u->hp.s2); ftz(&u->lp.s1); ftz(&u->lp.s2); }
    if (t->engine == KP6_ENGINE) { Kp6 *u = &kp6[ti]; kp6_update(u, m, t->p, t->f0, 60.f / (bpm * 4.f) * CDIV[efs_cdiv_index(t->p[EFS_CDIV])] * sr, sr); for (int k = 0; k < K6_V; k++) { for (int q = 0; q < 4; q++) ftz(&u->v[k].z[q]); ftz(&u->v[k].y4); } ftz(&u->lp1); ftz(&u->lp2); }
    if (t->engine == S101_ENGINE) { S101 *u = &s101[ti]; s101_update(u, m, t->p, t->f0, 60.f / (bpm * 4.f) * CDIV[efs_cdiv_index(t->p[EFS_CDIV])] * sr, sr); for (int q = 0; q < 4; q++) ftz(&u->z[q]); ftz(&u->y4); }
    if (t->engine == NOISE_ENGINE) { Noise *u = &nzs[ti]; noise_update(u, t->p, t->f0, sr); ftz(&u->mm.ic1); ftz(&u->mm.ic2); for (int q = 0; q < 4; q++) { ftz(&u->q[q].ic1); ftz(&u->q[q].ic2); } ftz(&u->tlp); ftz(&u->br); ftz(&u->br2); ftz(&u->velv); }
    if (t->engine == THUMP_ENGINE) thump_update(ti, t, m, sr);
    if (t->engine == SOPHIE_ENGINE) sophie_update(ti, t, m, sr);
    if (t->engine == SNARE_ENGINE) snare_update(ti, t, m, sr);
    if (t->engine == WAVE_ENGINE || t->engine == WDRUM_ENGINE) wt_update(ti, t, sr);
    if (t->engine == TANK_ENGINE) { const float *q = t->p;   /* DRIVE (page 1) is the input stage before the filters */
        tk_set(&tankst[ti], q[EFS_GDRIVE], q[EFS_TK_RES1], q[EFS_TK_RES2], q[EFS_TK_HARM], q[EFS_TK_PAR], q[EFS_TK_MODE], q[EFS_TK_CORR],
                 q[EFS_TK_GRIT], playing ? q[EFS_TK_FB] : 0.f, q[EFS_TK_FBHZ], q[EFS_TK_FM], q[EFS_TK_AM], q[EFS_TK_VOICES], q[EFS_TK_DET], q[EFS_TK_EXC]); }
    sample_update(ti, t, m);
    if (t->engine == GRAIN_ENGINE) gb_update(ti, t, sr);
    { Snare *u = &snare[ti]; for (int k = 0; k < 5; k++) { ftz(&u->mode[k].s1); ftz(&u->mode[k].s2); } SnSvf *f[3] = { &u->sublp, &u->nbp, &u->nlp };
      for (int k = 0; k < 3; k++) { ftz(&f[k]->s1); ftz(&f[k]->s2); } ftz(&u->nhp.s); ftz(&u->drum_lp.s); ftz(&u->pk0); ftz(&u->pk1); ftz(&u->pk2); ftz(&u->nenv); ftz(&u->famp); ftz(&u->pulse); ftz(&u->pulse_lp); ftz(&u->dcy); ftz(&u->fm); }
    { Hive *u = &hive[ti]; ftz(&u->f1.ic1); ftz(&u->f1.ic2); ftz(&u->f2.ic1); ftz(&u->f2.ic2); }
    { Chord *c = &chord[ti]; ftz(&c->y1); ftz(&c->y2); ftz(&c->y3); ftz(&c->y4); ftz(&c->hpz); ftz(&c->wl); ftz(&c->wr); }
    { Dust *u = &dust[ti]; for (int k = 0; k < DUST_RES; k++) { ftz(&u->r[k].ic1); ftz(&u->r[k].ic2); } ftz(&u->fbz); ftz(&u->crk); }
    {   Track *u = &tr[ti];                /* FX level match: aim at the same loudness as without the slots, -9..+6 dB */
        int frozen = 0;                    /* a frozen GRAIN plays without input: keep the gain it had */
        for (int q = 0; q < 2; q++) if ((fx[ti][q].type == FX_GRAIN || fx[ti][q].type == FX_NEBULA) && fx[ti][q].frz > GR_FREEZE) frozen = 1;
        if (!frozen && u->lpi > 1e-7f && u->lpo > 1e-12f) u->lgt = efs_clamp(efs_sqrt(u->lpi / u->lpo), 0.35f, 2.f);
        ftz(&u->lpi); ftz(&u->lpo); }
    ftz(&tflp[ti].ic1); ftz(&tflp[ti].ic2); ftz(&tfhp[ti].ic1); ftz(&tfhp[ti].ic2);
    for (int s = 0; s < 2; s++) { ftz(&fx[ti][s].f.ic1); ftz(&fx[ti][s].f.ic2); ftz(&fx[ti][s].z1); ftz(&fx[ti][s].z2); }
    { Acid *a = &acid[ti]; float *st[] = { &a->y1, &a->y2, &a->y3, &a->y4, &a->fbx, &a->fby, &a->h1x, &a->h1y, &a->h2x, &a->h2y,
        &a->env, &a->rc2, &a->amp, &a->dc1, &a->dc2, &a->rx, &a->rh, &a->rl, &a->rt, &a->d1[0], &a->d1[1], &a->d2[0], &a->d2[1] };
      for (unsigned q = 0; q < sizeof st / sizeof st[0]; q++) ftz(st[q]); }
    for (int s = 0; s < 2; s++) {
        Fx *x = &fx[ti][s];
        const float *q = &t->p[s ? EFS_FX2_TYPE : EFS_FX1_TYPE];
        int type = (int)(q[0] * (float)FX_TYPES); if (type >= FX_TYPES) type = FX_TYPES - 1;
        int base = type;
        {   /* TYPE.1 / TYPE.2 (Lef 15 nov): modulation steps the slot through FILTER DRIVE CRUSH RING RESO DELAY SPRING
               (never GRAIN or OFF); the new type takes over on the next hit of the track, so the change hides in the attack */
            static const int CYC[7] = { FX_FILTER, FX_DRIVE, FX_CRUSH, FX_RING, FX_RESO, FX_DELAY, FX_SPRING };
            int bi = -1; for (int j = 0; j < 7; j++) if (CYC[j] == type) bi = j;
            float tm = t->tymod[s];
            if (bi < 0 || (tm > -0.036f && tm < 0.036f)) { t->fxw[s] = t->fxl[s] = type; }
            else {
                int o = (int)(tm * 14.f + (tm < 0.f ? -0.5f : 0.5f));
                t->fxw[s] = CYC[((bi + o) % 7 + 7) % 7];
                if (t->fxl[s] < 0) t->fxl[s] = type;
                type = t->fxl[s];
            }
        }
        if (x->tail && type == FX_OFF) continue;   /* the old effect rings out with the values it had */
        if (x->tail) { x->tail = 0; x->type = -1; }  /* another effect while a tail rings: the new one starts clean */
        if (type != x->type) {
            if (type == FX_OFF && (x->type == FX_DELAY || x->type == FX_ECHO || x->type == FX_BBD || x->type == FX_FREAK || x->type == FX_RESO || x->type == FX_GRAIN || x->type == FX_NEBULA || x->type == FX_SPRING)) {
                x->tail = 1; x->tq = 0;    /* slot OFF: the input stops, the tail rings out, never forever */
                if ((x->type == FX_DELAY || x->type == FX_ECHO || x->type == FX_BBD || x->type == FX_FREAK) && x->fbk > 0.85f) x->fbk = 0.85f;
                if (x->type == FX_SPRING) x->sp->fbk = 0.f;
                if (x->type == FX_GRAIN || x->type == FX_NEBULA) { if (x->frz > GR_FREEZE) x->frz = 0.9f; if (x->frz > 0.9f) x->frz = 0.9f; fx_update(x, sr, step_s); }
                continue;
            }
            x->type = type; x->z1 = x->z2 = x->hold = x->cnt = x->ph = 0.f;   /* new effect: start from silence */
            x->f.ic1 = x->f.ic2 = x->f2.ic1 = x->f2.ic2 = 0.f; x->wph2 = 0.f; x->cl_ok = 0; x->sp_ok = 0; x->side = 0.f;
            for (int i = 0; i < FX_BUF; i++) x->buf[i] = 0.f;
            fx_aw_reset(x);
        }
        x->a = q[1]; x->b = q[2]; x->c = q[3]; x->d = q[4];
        if (type == FX_CRUSH && base != FX_CRUSH) x->d = 1.f;   /* TYPE turned it into CRUSH: its hidden MIX is full, not the other effect's MIX */
        x->tex = t->p[s ? EFS_G2TEX : EFS_G1TEX]; x->frz = t->p[s ? EFS_G2FRZ : EFS_G1FRZ];
        x->pos = t->p[s ? EFS_G2POS : EFS_G1POS]; x->rev = t->p[s ? EFS_G2REV : EFS_G1REV]; x->eqg = t->p[s ? EFS_EQ2_G : EFS_EQ1_G];
        if (x->vt) {   /* VOCODER OSC: the note of the pitch lane on every step, also without hits (FOLLOW respected); the scale */
            float f = t->f0;
            if (t->plen > 0) { int fs = follow_src(t), q = fs >= 0 && &tr[fs] != t ? tr[fs].ppos : t->ppos; if (q < 0) q = 0;
                f *= efs_exp2((t->notes[q % t->plen] - t->pt) / 12.f); }
            x->vt->keym = (int)(t->p[EFS_KEYM] * 4096.f + 0.5f); x->vt->f0 = f; }
        fx_update(x, sr, step_s);
        if (x->type == FX_SPRING && (t->mute || !playing)) x->sp->fbk = 0.f;   /* MUTE and STOP let a runaway spring die */
    }
}

/* ---------- voice ---------- */
static float hit_cp = 1.f;                 /* the CHAOS pitch of the hit being triggered, for THUMP */
/* PLAY pad on ENGINE (Lef 22 nov): one hit of the track on its ROOT note (lane note 0, no slide); the next step sets its own note again */
static void lanes_base(Lanes *l, float *p) {   /* every recorded param back to its normal value */
    for (int k = 0; k < LK_LANES; k++) { int q = l->par[k]; if (q >= 0) p[q] = l->base[k]; }
}
void efs_preview(int track, float vel) {
    if (track < 0 || track >= EFS_TRACKS) return;
    if (!playing) lanes_base(&lk[track], tr[track].p);   /* after a step preview: the normal values again */
    tr[track].pt = 0.f; hits |= 1u << track;
    efs_trigger(track, vel);
}

/* a held step + PLAY (Lef 22 nov): one hit as that step plays it: its P-locks, its note, its velocity (VAR.2 = ghost);
   the locks stay until the next step or the next PLAY */
void efs_preview_step(int track, int step) {
    if (track < 0 || track >= EFS_TRACKS || step < 0 || step >= EFS_MAX_STEPS) return;
    Track *t = &tr[track];
    track_lanes_step(&lk[track], t->p, step, t->len, t);
    t->pt = t->plen > 0 ? t->notes[step % t->plen] : 0.f; hits |= 1u << track;
    float vel = BIT4(t->gs, step) ? 0.5f : 1.f;
    efs_trigger(track, vel);
}

void efs_trigger(int track, float vel) {
    if (track < 0 || track >= EFS_TRACKS) return;
    Track *t = &tr[track];
    Voice *v = &t->v;
    /* THUMP takes its pitch once per hit: this hit's lane note and, with RANGE on, its CHAOS; with RANGE 0 CHAOS leaves it alone */
    omega_pdec = efs_exp2((t->p[EFS_DECP] - 0.5f) * 4.f);   /* DEC.P: THUMP's pitch sweep times */
    if (t->engine == THUMP_ENGINE) thump_trigger(track, t->f0n * efs_exp2((t->pt - t->ps) / 12.f) * (t->nscl > 0 ? hit_cp : 1.f), vel);
    if (t->engine == WAVE_ENGINE || t->engine == WDRUM_ENGINE) wt_trigger(track, t);
    if (t->engine == TANK_ENGINE) { tk_hit(&tankst[track]); tkping[track] = 1.f; }
    if (v->amp < 0.01f) { v->pc = 0.f; v->pm = 0.f; v->mprev = 0.f; v->mfb = 0.f; }
    v->vel = vel;
    v->cp = 1.f; v->cd = 0.f;
    t->fxl[0] = t->fxw[0]; t->fxl[1] = t->fxw[1];   /* TYPE.1 / TYPE.2: a modulated slot type changes on the hit */
    v->peak = vel;
    {   float h = t->p[EFS_HOLD]; v->hold = h > 0.996f ? -1.f : 8.f * h * h * h * sr; }   /* HOLD (Lef 4 dec) */
    v->a0 = v->amp; v->aph = 0.f; v->ainc = inv_sr / (v->atk > 0.001f ? v->atk : 0.001f);
    if (v->amp >= v->peak) { v->amp = v->ex = v->peak; v->ph = 1.f; v->attacking = 0; } else v->attacking = 1;
    v->fy0 = v->fy; v->faph = 0.f; v->fst = 1;
    {   float ta = 4.f * t->p[EFS_UF_ATK] * t->p[EFS_UF_ATK], td = 4.f * t->p[EFS_UF_DEC] * t->p[EFS_UF_DEC], hs = v->hold < 0.f ? 1e9f : v->hold * inv_sr;
        t->ufr0 = t->ufv; t->uft = 0.f; t->ufst = 1; t->ufg = hs > ta + td ? hs : ta + td; }   /* the filter envelope starts on every hit; its gate lasts the HOLD time, at least attack + decay */
    v->penv = 1.f;
    v->ienv = 1.f;
    v->taph = 0.f;
    if (t->engine == DUST_ENGINE) dust_trigger(&dust[track], vel);
    if (t->engine == SOPHIE_ENGINE) sophie_trigger(track);
    if (t->engine == SNARE_ENGINE) snare_trigger(track, vel);
    if (t->engine == SAMPLE_ENGINE) { sample_trigger(track, t); smp[track].env_new = 1; }
    if (t->engine == MATTER_ENGINE) matter_trigger(&matter[track], vel);
    if (t->engine == HANDS_ENGINE) hands_trigger(&hands[track], vel, sr);
    if (t->engine == NEBULA_ENGINE) nebula_trigger(track, vel);
    if (t->engine == GRAIN_ENGINE) gb_trigger(track);
    if (t->engine == NOISE_ENGINE) noise_trigger(&nzs[track], vel);
    if (t->engine == MS20_ENGINE) ms20_trigger(&ms20[track], t->p[EFS_GLIDE] <= 0.f ? t->f0 * efs_exp2((t->pt - t->ps) / 12.f) : t->f0, chord[track].iv1, chord[track].iv2, t->ppos, 60.f / (bpm * 4.f) * CDIV[efs_cdiv_index(t->p[EFS_CDIV])] * sr, sr);
    if (t->engine == KP6_ENGINE) kp6_trigger(&kp6[track], t->p[EFS_GLIDE] <= 0.f ? t->f0 * efs_exp2((t->pt - t->ps) / 12.f) : t->f0, chord[track].iv1, chord[track].iv2, t->ppos, 60.f / (bpm * 4.f) * CDIV[efs_cdiv_index(t->p[EFS_CDIV])] * sr);
    if (t->engine == S101_ENGINE) s101_trigger(&s101[track], t->p[EFS_GLIDE] <= 0.f ? t->f0 * efs_exp2((t->pt - t->ps) / 12.f) : t->f0, chord[track].iv1, chord[track].iv2, t->ppos, 60.f / (bpm * 4.f) * CDIV[efs_cdiv_index(t->p[EFS_CDIV])] * sr);
    if (t->engine == HIVE_ENGINE) hive_trigger(&hive[track], t->p[EFS_GLIDE] <= 0.f ? t->f0 * efs_exp2((t->pt - t->ps) / 12.f) : t->f0);
    if (t->engine == SID_ENGINE) sid_trigger(&sidv[track], t->p[EFS_GLIDE] <= 0.f ? t->f0 * efs_exp2((t->pt - t->ps) / 12.f) : t->f0, chord[track].iv1, chord[track].iv2, t->ppos, 60.f / (bpm * 4.f) * CDIV[efs_cdiv_index(t->p[EFS_CDIV])] * sr);
    if (t->engine == SHARK_ENGINE) shark_trigger(&shark[track], t->p[EFS_GLIDE] <= 0.f ? t->f0 * efs_exp2((t->pt - t->ps) / 12.f) : t->f0);
    if (t->engine == CHORD_ENGINE) chord_trigger(&chord[track], t->p[EFS_GLIDE] <= 0.f ? t->f0 * efs_exp2((t->pt - t->ps) / 12.f) : t->f0, t->ppos);
    if (t->engine == ACID_ENGINE) {
        int s = t->ppos < 0 ? 0 : t->ppos;      /* slide and accent belong to the note: the pitch-lane step */
        int acc = BIT4(t->ac, s), sl = BIT4(t->sl, s);
        float f = t->p[EFS_GLIDE] <= 0.f ? t->f0 * efs_exp2((t->pt - t->ps) / 12.f) : t->f0;
        float step = 60.f / (bpm * 4.f) * CDIV[efs_cdiv_index(t->p[EFS_CDIV])] * sr;
        float g = t->p[EFS_AGATE], gate = g < 0.5f ? 0.1f + 0.8f * g : g;    /* 10 % .. 50 % .. 100 % */
        acid_note(&acid[track], !v->active, f, acc, sl, step, gate, sr);
    }
    v->active = 1; v->drop = 0;
    t->menv_stage = 1; t->menv2_stage = 1;
}

static inline float noise_tick(Track *t) {
    Voice *v = &t->v;
    float w = rndpm(&t->rng);
    switch (t->ncolor) {
    case 0: return w * 0.9f;
    case 1:
        v->pk0 = 0.99765f * v->pk0 + w * 0.0990460f;
        v->pk1 = 0.96300f * v->pk1 + w * 0.2965164f;
        v->pk2 = 0.57000f * v->pk2 + w * 1.0526913f;
        return (v->pk0 + v->pk1 + v->pk2 + w * 0.1848f) * 0.3f;
    case 2:
        v->brown = (v->brown + 0.02f * w) * (1.f / 1.02f);
        return v->brown * 4.f;
    default:                                 /* BLACK: the CRACK layer of MATTER on its own */
        return black_tick(v, &t->rng, t->p[EFS_BFMOD], t->p[EFS_BRESO], t->p[EFS_BSIZE]);
    }
}

/* Textuur voice: oscillator A (three detuned copies), oscillator B, cross-modulation by algorithm */
static inline float tex_tick(Track *t, Voice *v) {
    float f = t->f0 * (t->penv > 0.f ? efs_exp2(t->penv * 2.f * v->ienv) : 1.f); if (f > sr * 0.4f) f = sr * 0.4f;
    float inc = f * inv_sr, xm = t->xmod, out = 0.f;
    float det[3] = { 1.f, 1.f + t->spread, 1.f - t->spread };
    int alg = t->engine;
    float bratio = alg == 3 ? 1.f : (alg == 2 ? 1.5f + xm * 2.f : 1.f + xm * 1.01f);
    v->tb = wrap1(v->tb + inc * (alg == 3 ? 1.f : bratio * 0.5f));
    float b = wt_read(warp(v->tb, t->warp), 1.f - t->morph);
    for (int k = 0; k < 3; k++) {
        float pa = v->ta[k];
        float rate = alg == 3 ? inc * det[k] * (1.f + xm * 7.f) : inc * det[k];
        pa += rate;
        if (alg == 3 && v->tb < inc * det[k]) pa = v->tb;                 /* SYNC: A restarts with B */
        pa = wrap1(pa); v->ta[k] = pa;
        float ph = pa;
        if (alg == 1) ph = wrap1(pa + xm * 1.5f * b);                       /* FM: B moves A's phase */
        if (alg == 4) ph = wrap1(pa + xm * 2.f * v->tprev * (k + 1) * 0.5f); /* SWARM: fed by its own last output */
        float a = wt_read(warp(ph, t->warp), t->morph);
        if (alg == 2) a = a * (1.f - xm) + a * b * xm * 1.5f;                /* RING */
        out += a;
    }
    out *= 0.4f;
    v->tprev = out;
    return out;
}

/* CURVE bends the attack: left a slow start, middle a straight line, right snappy (fast up, then easing in) */
static inline float env_shape(float x, float c) {
    float u = (c - 0.5f) * 2.f;
    if (u < 0.f) { float x2 = x * x; return x + (x2 * x2 - x) * -u; }
    float y = 1.f - x, y2 = y * y; return x + (1.f - y2 * y2 - x) * u;
}
/* the filter envelope: the same CURVE as the amp, attack from where it was, then the decay */
static inline void fenv_tick(Voice *v, float c) {
    if (v->fst == 1) {
        v->faph += v->fainc;
        if (v->faph >= 1.f) { v->fst = 2; v->fy = v->fex = v->fph = 1.f; }
        else v->fy = v->fy0 + (1.f - v->fy0) * env_shape(v->faph, c);
    } else if (v->fst == 2) {
        v->fex *= v->fdcoef; v->fph -= v->fdph; if (v->fph < 0.f) v->fph = 0.f;
        float lin = v->fph, q = efs_sqrt(efs_sqrt(v->fph));
        v->fy = c <= 0.f ? v->fex : c < 0.5f ? v->fex + (lin - v->fex) * c * 2.f : lin + (q - lin) * (c - 0.5f) * 2.f;
        if (v->fy < 1e-5f) { v->fy = 0.f; v->fst = 0; }
    }
}

static inline float voice_tick(Track *t, float level) {
    Voice *v = &t->v;
    if (t->engine == THUMP_ENGINE) {          /* the kick has its own envelopes */
        int alive = 1;
        float x = thump_tick((int)(t - tr), &alive);
        if (!alive) v->active = 0;
        if (v->taph < 1.f) {               /* ATTACK: the kick fades in */
            if (t->tatk > 0.0005f) { v->taph += inv_sr / t->tatk; x *= v->taph < 1.f ? v->taph * v->taph : 1.f; } else v->taph = 1.f; }
        return x * level;
    }
    if (t->engine == ACID_ENGINE) {
        Acid *a = &acid[t - tr];
        int alive = 1;
        float x = acid_tick(a, sr, &alive) * 1.6f;
        x = x * (1.f - t->nmix) + noise_tick(t) * t->nmix * a->dc2 * 0.5f;
        if (!alive) v->active = 0;
        return efs_tanh(x * v->vel * level);
    }
    if (t->engine == SID_ENGINE) {           /* the SID has its own ADSR; the filter envelope comes from the track */
        int alive = 1;
        fenv_tick(v, t->curve);
        float x = sid_tick(&sidv[t - tr], v->fy, sr, &alive);
        if (!alive) v->active = 0;
        return efs_tanh(x * v->vel * level * 1.6f);
    }
    if (t->engine == MS20_ENGINE) {          /* EG1 / EG2 inside */
        int alive = 1;
        if (v->drop) ms20_drop(&ms20[t - tr]);
        float x = ms20_tick(&ms20[t - tr], sr, &alive);
        if (!alive) v->active = 0;
        return efs_tanh(x * v->vel * level);
    }
    if (t->engine == KP6_ENGINE) {
        int alive = 1;
        if (v->drop) kp6_drop(&kp6[t - tr]);
        float x = kp6_tick(&kp6[t - tr], sr, &alive, t->f0);
        if (!alive) v->active = 0;
        return efs_tanh(x * v->vel * level);
    }
    if (t->engine == S101_ENGINE) {          /* own ADSR for filter and amplifier */
        int alive = 1;
        if (v->drop) s101_drop(&s101[t - tr]);
        float x = s101_tick(&s101[t - tr], sr, &alive);
        if (!alive) v->active = 0;
        return efs_tanh(x * v->vel * level);
    }
    if (t->engine == HANDS_ENGINE) {
        int alive = 1;
        float x = hands_tick(&hands[t - tr], sr, &alive);
        if (!alive) v->active = 0;
        return efs_tanh(x * level);
    }
    if (v->attacking) {
        v->aph += v->ainc;
        if (v->aph >= 1.f) { v->amp = v->ex = v->peak; v->ph = 1.f; v->attacking = 0; }
        else v->amp = v->a0 + (v->peak - v->a0) * env_shape(v->aph, t->curve);
    } else if (v->hold != 0.f && !v->drop) {   /* HOLD: full level, then the decay */
        v->amp = v->ex = v->peak; v->ph = 1.f;
        if (v->hold > 0.f) { v->hold -= 1.f; if (v->hold < 0.f) v->hold = 0.f; }
    } else {
        v->ex *= v->dcoef;
        float c = t->curve;
        if (c <= 0.f) v->amp = v->ex;          /* CURVE 0: the classic exponential fall */
        else {
            v->ph -= v->dph; if (v->ph < 0.f) v->ph = 0.f;
            float lin = v->peak * v->ph, q = efs_sqrt(efs_sqrt(v->ph));
            v->amp = c < 0.5f ? v->ex + (lin - v->ex) * c * 2.f : lin + (v->peak * q - lin) * (c - 0.5f) * 2.f;
            if (v->ph <= 0.f) v->amp = 0.f;
        }
        if (v->amp < 1e-4f && (c <= 0.f || v->ph <= 0.f || v->ex < 1e-4f)) { v->amp = 0.f; v->active = 0; return 0.f; }
    }
    v->penv *= v->pcoef;
    v->ienv *= v->icoef;
    if (t->engine == NEBULA_ENGINE) return efs_tanh(cey[t - tr] * v->amp * level * 0.7f);
    if (t->engine == GRAIN_ENGINE) return efs_tanh(gbo[t - tr] * v->amp * level * 0.8f);
    if (t->engine == NOISE_ENGINE) return efs_tanh(nzn_tick(&nzs[t - tr], v->amp) * v->amp * level * 0.8f);
    if (t->engine == SAMPLE_ENGINE) { int ti = (int)(t - tr); float x = sample_tick(ti); if (!smp[ti].play) v->active = 0; if (sm_srcm && smp[ti].rec == 2) return 0.f; return x * v->amp * level; }
    if (t->engine == SNARE_ENGINE) { float vl = v->vel > 0.001f ? v->vel : 0.001f; return efs_tanh(snare_tick((int)(t - tr), v->amp / vl) * level * SN_GAIN); }
    if (t->engine == SOPHIE_ENGINE) { float vl = v->vel > 0.001f ? v->vel : 0.001f; return efs_tanh(sophie_tick((int)(t - tr), t->f0, v->amp / vl, vl) * level * SO_GAIN); }
    if (t->engine == HIVE_ENGINE) {
        v->fy = t->ufv;
        return efs_tanh(hive_tick(&hive[t - tr], v->fy, sr) * v->amp * level * 1.3f);
    }
    if (t->engine == SHARK_ENGINE) {
        v->fy = t->ufv;
        return chord_chorus(&chord[t - tr], efs_tanh(shark_tick(&shark[t - tr], v->fy, sr) * v->amp * level * 1.4f));
    }
    if (t->engine == CHORD_ENGINE) {
        Chord *c = &chord[t - tr];
        v->fy = t->ufv;
        float x = chord_tick(c, v->fy, sr);
        x = x * (1.f - t->nmix) + noise_tick(t) * t->nmix;
        return chord_chorus(c, efs_tanh(x * v->amp * level * 1.3f));
    }
    if (t->engine == MATTER_ENGINE) {
        float x = matter_tick(&matter[t - tr], sr);
        x = x * (1.f - t->nmix) + noise_tick(t) * t->nmix;
        return efs_tanh(x * v->amp * level * 2.f);
    }
    if (t->engine == DUST_ENGINE) {
        float x = dust_tick(&dust[t - tr]);
        x = x * (1.f - t->nmix) + noise_tick(t) * t->nmix;
        return efs_tanh(x * v->amp * level * 1.4f);
    }
    if (t->engine == TANK_ENGINE) {   /* PITCH = filter 1; each hit pings the filters or bursts clock noise into them */
        int ti = (int)(t - tr); float f = t->f0, ev = (t->p[EFS_TK_ENV] - 0.5f) * 2.f;
        if (ev > 0.02f || ev < -0.02f) f *= efs_exp2(4.f * ev * (v->peak > 0.f ? v->amp / v->peak : 0.f));   /* ENV.F: the hit sweeps both filters with the amp envelope */
        if (f > sr * 0.45f) f = sr * 0.45f; if (f < 8.f) f = 8.f;
        float y = tk_tick(&tankst[ti], 0.f, f, tkping[ti], inv_sr); tkping[ti] = 0.f;
        return efs_tanh(y * v->amp * level * 2.4f);
    }
    if (t->engine == WAVE_ENGINE || t->engine == WDRUM_ENGINE) {
        float f = t->engine == WDRUM_ENGINE ? t->f0 * efs_exp2(t->oct * v->penv) : t->f0;   /* DRUM: ENV.P, the pitch falls */
        if (f > sr * 0.45f) f = sr * 0.45f;
        return efs_tanh(wt_tick((int)(t - tr), t, f) * v->amp * level * 1.2f);
    }
    if (t->engine) {
        float x = tex_tick(t, v);
        if (t->fold > 0.f) x += (efs_sin2pi(x * 0.25f * (1.f + t->fold * 7.f)) - x) * t->fold;
        x = x * (1.f - t->nmix) + noise_tick(t) * t->nmix;
        return efs_tanh(x * v->amp * level * 1.2f);
    }

    float f = t->f0 * efs_exp2(t->oct * v->penv);
    if (f > sr * 0.45f) f = sr * 0.45f;
    v->pc += f * inv_sr;          v->pc -= (float)(int)v->pc;
    v->pm += f * t->ratio * inv_sr; v->pm -= (float)(int)v->pm;

    float m = efs_sin2pi(v->pm + t->fb * v->mfb);
    v->mfb = 0.5f * (m + v->mprev);
    v->mprev = m;
    float c = efs_sin2pi(v->pc + t->idx * v->ienv * m);
    if (t->fold > 0.f) c += (efs_sin2pi(c * 0.25f * (1.f + t->fold * 7.f)) - c) * t->fold;

    float x = c * (1.f - t->nmix) + noise_tick(t) * t->nmix;
    x *= v->amp * level;
    return efs_tanh(x * t->drive) / efs_sqrt(t->drive);
}

/* ---------- CAP: a record of every hit, and a loop over the last bars of it ---------- */
#define CAP_N 16384                         /* hits kept: 16 bars of 8 tracks at x4 clock fit */
typedef struct { double t; float vel, pt; short track, ppos; } CapEv;
static CapEv cap_ev[CAP_N];
static int   cap_head, cap_count;           /* ring: next write, filled */
static int   cap_want = -1, cap_bars;       /* request for the next bar; bars looping now */
static double cap_end, cap_start, cap_last; /* end of the recorded part, loop start (bar), last loop position */
static int   cap_k;                      /* next hit of the loop to play */
static double cap_step = 6000.0;            /* samples per 16th, set each block */
static inline double cap_now(void) { return (double)gpos + (double)gsince / cap_step; }
static void cap_record(int track, float vel, float pt, int ppos) {
    if (cap_bars) return;                   /* frozen while looping */
    CapEv *e = &cap_ev[cap_head]; e->t = cap_now(); e->track = (short)track; e->vel = vel; e->pt = pt; e->ppos = (short)ppos;
    cap_head = (cap_head + 1) % CAP_N; if (cap_count < CAP_N) cap_count++;
}
/* at once: loop the last bars up to now (1, 2, 4 or 8), another length, or off. The loop length is whole bars, so it stays on
   the bar grid without waiting; a new length keeps the same end. Less recorded than asked: the loop takes the whole bars there are */
static double cap_rec0 = 0.0;               /* where the record started (PLAY) */
/* The loop plays from its own buffer (1.0.48): hits with a position p inside the loop. A longer loop keeps what is there and the new bars stay silent, a shorter one
   keeps the last part; EVOLVE (EVO.AM / EVO.IN above 0) slowly adds, moves and removes hits in the loop itself. */
#define CAP_LN 4096
typedef struct { double p; float vel, pt; short track, ppos; } CapLp;
static CapLp cap_lp[CAP_LN];
static int   cap_ln;                        /* hits in the loop buffer, sorted by p */
static int   cap_eon, cap_ein, cap_eam;     /* EVOLVE on, EVO.IN, EVO.AM (0..127) */
static uint32_t cap_rng = 0xC4B1u;
static int cap_cmp_ins(CapLp *e) {          /* insert keeping the order by p */
    if (cap_ln >= CAP_LN) return 0;
    int i = cap_ln; while (i > 0 && cap_lp[i - 1].p > e->p) { cap_lp[i] = cap_lp[i - 1]; i--; }
    cap_lp[i] = *e; cap_ln++; return 1;
}
static void cap_apply(void) {
    int b = cap_want; cap_want = -1;
    if (b <= 0) { cap_bars = 0; return; }
    if (cap_bars && b == cap_bars) return;
    double L = 16.0 * b;
    if (!cap_bars) {
        cap_end = cap_now();                 /* the record stops here */
        int have = (int)((cap_end - cap_rec0) / 16.0);
        while (b > 1 && b > have) b >>= 1;   /* no empty bars in the loop */
        L = 16.0 * b;
        double from = cap_end - L; cap_ln = 0;
        for (int n = cap_count - 1; n >= 0; n--) {   /* oldest first */
            int i = (cap_head - 1 - n + CAP_N) % CAP_N;
            if (cap_ev[i].t < from || cap_ev[i].t >= cap_end) continue;
            if (cap_ln >= CAP_LN) break;
            CapLp *e = &cap_lp[cap_ln++]; e->p = cap_ev[i].t - from; e->vel = cap_ev[i].vel; e->pt = cap_ev[i].pt; e->track = cap_ev[i].track; e->ppos = cap_ev[i].ppos;
        }
        cap_start = cap_end;
    } else {
        double Lo = 16.0 * cap_bars;
        if (L > Lo) {                        /* longer: what is there stays, the new bars are silent; EVOLVE fills them in */
        } else {                             /* shorter: the last part stays */
            int w = 0; double sh = Lo - L;
            for (int j = 0; j < cap_ln; j++) if (cap_lp[j].p >= sh) { cap_lp[w] = cap_lp[j]; cap_lp[w].p -= sh; w++; }
            cap_ln = w;
        }
    }
    cap_bars = b;
    double x = cap_now() - cap_start, pos = x - L * (double)(long long)(x / L);
    cap_last = pos; cap_k = 0;               /* go on from where we are in the loop, no burst of old hits */
    while (cap_k < cap_ln && cap_lp[cap_k].p <= pos) cap_k++;
}
void efs_cap_evo(int on, int in, int am) { cap_eon = on != 0; cap_ein = in < 0 ? 0 : in > 127 ? 127 : in; cap_eam = am < 0 ? 0 : am > 127 ? 127 : am; }
static void cap_evolve(double L) {          /* once per round of the loop */
    if (!cap_eon || cap_ln <= 0) return;
    float q = 0.6f * (float)(cap_eam + cap_ein) / 254.f;   /* a little EVO.AM or EVO.IN already adds a few hits; at 0 / 0 the loop stays exact */
    if (q <= 0.f) return;
    for (int n = 0; n < 2; n++) if (rnd01(&cap_rng) < q) {      /* a new hit, on the 16th grid, like a hit that is already there */
        CapLp e = cap_lp[(int)(rnd01(&cap_rng) * (float)cap_ln) % cap_ln];
        e.p = (double)(int)(rnd01(&cap_rng) * (float)(L - 0.001)); e.vel *= 0.6f + 0.4f * rnd01(&cap_rng);
        cap_cmp_ins(&e);
    }
    if (rnd01(&cap_rng) < q * 0.5f && cap_ln > 4) { int i = (int)(rnd01(&cap_rng) * (float)cap_ln) % cap_ln; for (int j = i; j < cap_ln - 1; j++) cap_lp[j] = cap_lp[j + 1]; cap_ln--; }
}
static void cap_tick(void) {
    double L = 16.0 * cap_bars, x = cap_now() - cap_start;
    double pos = x - L * (double)(long long)(x / L);
    if (pos < cap_last) { cap_k = 0; cap_evolve(L); }   /* round again */
    cap_last = pos;
    while (cap_k < cap_ln) {
        CapLp *e = &cap_lp[cap_k];
        if (e->p > pos) break;
        cap_k++;
        Track *t = &tr[e->track];
        if (t->mute) continue;
        int keep = t->ppos; t->ppos = e->ppos; t->pt = e->pt;
        hits |= 1u << e->track;
        efs_trigger(e->track, e->vel);
        t->ppos = keep;
    }
}

/* ---------- RPT: per track, a loop of the last steps it played, as heard (stutters and glitches included) ---------- */
#define RPT_BUF (1 << 20)                   /* about 21 s at 48 kHz: 64 steps down to about 45 BPM */
#define RPT_MASK (RPT_BUF - 1)
static float rpt_buf[EFS_TRACKS][RPT_BUF];
static int   rpt_w[EFS_TRACKS], rpt_end[EFS_TRACKS], rpt_len[EFS_TRACKS], rpt_pos[EFS_TRACKS], rpt_want[EFS_TRACKS];
static float rpt_act[EFS_TRACKS];
#define RPT_XF 128                          /* samples blended over the loop seam */
static inline float rpt_tick(int i, float o, int mute) {
    float tgt = rpt_want[i] && !mute ? 1.f : 0.f;   /* MUTE silences the loop too */
    if (rpt_act[i] < tgt) { rpt_act[i] += 1.f / 256.f; if (rpt_act[i] > 1.f) rpt_act[i] = 1.f; }
    else if (rpt_act[i] > tgt) { rpt_act[i] -= 1.f / 256.f; if (rpt_act[i] < 0.f) rpt_act[i] = 0.f; }
    if (!rpt_want[i] && rpt_act[i] <= 0.f) { rpt_buf[i][rpt_w[i]] = o; rpt_w[i] = (rpt_w[i] + 1) & RPT_MASK; return o; }   /* records while off */
    int L = rpt_len[i], k = rpt_pos[i], st = (rpt_end[i] - L) & RPT_MASK;
    float y = rpt_buf[i][(st + k) & RPT_MASK];
    if (k >= L - RPT_XF) { float f = (float)(k - (L - RPT_XF)) / (float)RPT_XF; y += (rpt_buf[i][(st - RPT_XF + (k - (L - RPT_XF))) & RPT_MASK] - y) * f; }
    if (++rpt_pos[i] >= L) rpt_pos[i] = 0;
    if (!rpt_want[i] && rpt_act[i] <= 0.f) return o;
    return o + (y - o) * rpt_act[i];
}

/* ---------- sequencer ---------- */
/* how firmly a step belongs to the groove: lower = kept longer when DENS thins everything */
static float step_weight(int pos) {
    if (pos % 16 == 0) return 0.f;
    if (pos % 8 == 0) return 0.2f;
    if (pos % 4 == 0) return 0.4f;
    if (pos % 2 == 0) return 0.65f;
    return 0.85f;
}


/* one hit of track t: on = its own pattern step (else only a fill can sound), heard = a hit taken over from the track it listens to */
/* a pattern hit through DENS (break) and PROB (CHANCE, or LIST PROB for a listened hit) */
static int hit_gate(Track *t, int heard, int skip_prob) {
    float dens = g[EFS_G_DENS];
    if (dens < 0.45f && step_weight(t->pos) >= dens / 0.45f) return 0;   /* break: thin out below the neutral zone */
    if (skip_prob) return 1;   /* a step with a % condition has its own chance: the track PROB does not apply, DENS does (Lef 17 dec) */
    float c = t->p[heard ? EFS_LCHANCE : EFS_CHANCE];
    return !(c < 1.f && rnd01(&t->hrng) >= c);
}


/* ---------- ARP on PITCH 3 (Lef 10 dec): the notes of the chord / scale around the hit's pitch (SRC a) or of the pitch lane (SRC b), played at RATE ---------- */
static int arp_own(const Track *t) { return t->engine == S101_ENGINE || t->engine == MS20_ENGINE || t->engine == KP6_ENGINE || t->engine == SID_ENGINE; }   /* these have an ARP of their own */
static float ARP_BEATS[8] = { 1.f, 0.5f, 0.25f, 0.125f, 0.0625f, 1.f / 3.f, 1.f / 6.f, 1.f / 12.f };   /* 1/4 1/8 1/16 1/32 1/64 1/8T 1/16T 1/32T */
/* called with t->pt = the lane note of this hit: builds the notes and puts the first one in t->pt; 1 = the arp is on */
static int arp_prep(Track *t, int index, int q) {
    t->arp_on = 0;
    int mode = (int)(t->p[EFS_ARP] * 6.f); if (mode <= 0 || arp_own(t) || t->plen < 1) return 0;
    int oct = 1 + (int)(t->p[EFS_ARP_OCT] * 4.f); if (oct < 1) oct = 1; if (oct > 4) oct = 4;
    float b[16]; int nb = 0;
    if (t->p[EFS_ARP_SRC] > 0.5f) { int m = t->plen < 8 ? t->plen : 8; for (int j = 0; j < m; j++) b[nb++] = t->notes[(q + j) % t->plen]; }
    else {
        float root = t->pt;
        if (t->nscl > 0) {
            int ix = 0; float bd = 1e9f; for (int i = 0; i < t->nscl; i++) { float d = t->scl[i] - root; if (d < 0.f) d = -d; if (d < bd) { bd = d; ix = i; } }
            for (int k = 0; k < 6; k += 2) { int j = ix + k; float add = 0.f; while (j >= t->nscl) { j -= t->nscl; add += 12.f; } b[nb++] = t->scl[j] + add; }
        } else {
            float a = chord[index].iv1[q & 63], c = chord[index].iv2[q & 63]; if (a == 0.f && c == 0.f) { a = 4.f; c = 7.f; }
            b[nb++] = root; b[nb++] = root + a; b[nb++] = root + c;
        }
    }
    int n = 0;
    for (int o = 0; o < oct && n < 32; o++) for (int i = 0; i < nb && n < 32; i++) t->arp_l[n++] = b[i] + 12.f * (float)o;
    if (t->p[EFS_ARP_SRC] > 0.5f && mode >= 1 && mode <= 4)   /* the lane in order is ORDER; UP / DOWN / UP/DN / RND sort it */
        for (int i = 1; i < n; i++) { float x = t->arp_l[i]; int j = i - 1; while (j >= 0 && t->arp_l[j] > x) { t->arp_l[j + 1] = t->arp_l[j]; j--; } t->arp_l[j + 1] = x; }
    t->arp_n = n; t->arp_mode = mode; t->arp_dir = 1; t->arp_par = 0;
    int first = mode == 2 ? n - 1 : mode == 4 ? (int)(rnd01(&t->hrng) * (float)n) : 0;
    if (first >= n) first = n - 1;
    t->arp_k = first; t->pt = t->arp_l[first];
    return 1;
}
static void arp_next(Track *t) {   /* moves arp_k to the note after the one just played */
    int n = t->arp_n, k = t->arp_k;
    if (n < 2) return;
    switch (t->arp_mode) {
        case 2: k = (k + n - 1) % n; break;
        case 3: if (t->arp_dir > 0) { if (k + 1 >= n) { t->arp_dir = -1; k--; } else k++; } else { if (k - 1 < 0) { t->arp_dir = 1; k++; } else k--; } break;
        case 4: k = (int)(rnd01(&t->hrng) * (float)n); if (k >= n) k = n - 1; break;
        default: k = (k + 1) % n; break;
    }
    t->arp_k = k;
}
static void arp_arm(Track *t, float vel) {
    t->arp_on = 1; t->arp_vel = vel * 0.85f;
    int ri = (int)(t->p[EFS_ARP_RATE] * 8.f); if (ri < 0) ri = 0; if (ri > 7) ri = 7;
    t->arp_gap = (float)sr * 60.f / bpm * ARP_BEATS[ri];
    t->arp_cnt = t->arp_gap;
    t->arp_sw = t->p[EFS_ARP_SWING] * 0.5f;
    t->arp_left = t->p[EFS_ARP_HOLD] > 0.5f ? 1e18 : (double)sr * 60.0 / ((double)bpm * 4.0) * (double)CDIV[efs_cdiv_index(t->p[EFS_CDIV])];   /* without HOLD: the arp lasts one step */
    float g = t->p[EFS_ARP_GATE]; t->arp_gcnt = g > 0.98f ? 0.f : t->arp_gap * (0.1f + 0.9f * g);
    arp_next(t);
}
/* gate: for an own hit, -1 = decide here, 0 / 1 = already decided by seq_step (so LIST.M POST follows the same choice) */
static double g_step_s = 6000.0;            /* samples per 16th, set each block */
static int lv_n, lv_t, lv_s, lv_o, lv_v;   /* the last live hit, for the app: counter, track, step, delay, velocity */
static void seq_hit(Track *t, int index, int on, int heard, int gate) {
    int lane_b = t->p[EFS_PMODE] >= 0.5f;
    if (t->mute || cap_bars) return;         /* CAP plays its loop instead */
    if (stu[index].nr && stu[index].want) return;   /* a held NOTE REPEAT plays this track instead of its pattern */
    float vel = 1.f, dens = g[EFS_G_DENS];
    if (g[EFS_G_MCHANCE] < 1.f && rnd01(&t->hrng) >= g[EFS_G_MCHANCE]) return;   /* master CHANCE */
    if (on && BIT4(t->gs, t->rd)) vel = 0.5f;   /* VAR.2 ghost note (Lef 15 nov) */
    if (on && t->sv[t->rd]) vel *= (float)t->sv[t->rd] / 127.f;   /* a live hit keeps the pressure it was played with */
    if (on) {
        if (!(gate < 0 ? hit_gate(t, heard, 0) : gate)) return;
    } else {
        if (dens <= 0.55f || rnd01(&t->hrng) >= (dens - 0.55f) * 0.9f) return;  /* fill: ghost notes above the neutral zone */
        vel = 0.55f;
    }
    if (t->trig_clk == fclk) return;
    t->trig_clk = fclk;
    float ch = t->p[EFS_CHAOS];
    if (ch > 0.f) vel *= 1.f - ch * 0.5f * rnd01(&t->hrng);
    float rv = t->p[EFS_RVOL];                            /* RND VOL */
    if (rv > 0.f) {
        float depth = rv < 0.5f ? rv * 2.f : 1.f, loose = rv > 0.5f ? (rv - 0.5f) * 2.f : 0.f;
        if (loose > 0.f && rnd01(&t->hrng) < loose) t->acc[t->rd] = rnd01(&t->hrng);
        vel *= 1.f - depth * 0.8f * t->acc[t->rd];
    }
    if (lane_b && (heard || !on)) t->ppos = (t->ppos + 1) % t->plen;   /* B: a listened hit or a fill moves the lane when it sounds (own pattern steps: seq_step) */
    int arp = 0;
    {   int f = follow_src(t), q = f >= 0 && f != index ? tr[f].ppos : t->ppos;
        if (q < 0) q = 0;
        t->pt = t->notes[q % t->plen];
        arp = arp_prep(t, index, q); }   /* ARP (PITCH 3): the first note of the arp is this hit's note */
    hits |= 1u << index;
    cap_record(index, vel, t->pt, t->ppos);
    float pc = t->p[EFS_VPRND], cp = 1.f;
    if (ch > 0.f || pc > 0.f)              /* CHAOS: a vintage drift of a few cents; VAR.P: real random pitch */
        cp = t->nscl > 0 && pc > 0.f
            ? efs_exp2((scl_snap(t, t->pt + rndpm(&t->hrng) * pc * 4.2f) - t->pt) / 12.f + rndpm(&t->hrng) * ch * 0.0025f)   /* RANGE on: a random note of its range */
            : efs_exp2(rndpm(&t->hrng) * (ch * 0.0025f + pc * 0.35f));
    hit_cp = cp;
    efs_trigger(index, vel);
    hit_cp = 1.f;
    t->v.cp = cp;
    if (arp) arp_arm(t, vel);
    {   float d = t->p[EFS_VDEC] - 0.5f;   /* VAR.D: middle = off; left = up to 64 DECAY steps shorter, right = up to 64 longer, at random per hit */
        static const float VD_PER16[6] = { 4.f, 2.f, 1.f, 0.5f, 0.25f, 0.0625f };   /* CLK.D cells per 16th: 1/64 1/32 1/16 1/8 1/4 1 bar */
        int ci = (int)(t->p[EFS_VDCLK] * 6.f); if (ci < 0) ci = 0; if (ci > 5) ci = 5;
        double q = steppos * VD_PER16[ci] + 0.02; long idx = (long)q; if (q < 0.0 && (double)idx != q) idx--;   /* a hit a hair before the grid counts as on it */
        if (idx != t->vd_idx) { t->vd_idx = idx; t->vd_r = rnd01(&t->hrng); }   /* hits in the same cell share one decay */
        t->v.cd = d < -0.004f || d > 0.004f ? t->vd_r * t->vd_r * d * (128.f / 127.f) : 0.f; }   /* up to 64 DECAY knob steps, skewed: mostly near DECAY, now and then far off (Lef 20 nov) */
    {   /* PROB: with this chance a hit starts a stutter of 2, 4 or 8 16ths that repeats exactly this hit (Lef 14 nov) */
        Stut *s = &stu[index]; float a = t->p[EFS_STAUTO];
        if (a > 0.f && !t->mute && !s->held && s->auto16 <= 0 && s->left <= 0 && s->state == ST_OFF && (a >= 0.995f || rnd01(&auto_rng) < a)) {
            s->auto16 = 2 << (int)(rnd01(&auto_rng) * 2.999f); stut_set(s, 1); stut_start(s, &stp[index]);
        }
    }
    if (ch > 0.f) {                        /* CHAOS leaves ATTACK and DECAY alone (VAR.D varies the decay) */
        if (rnd01(&t->hrng) < ch * 0.25f) {    /* roll on the grid (Lef 22 nov): 2 hits = 32nds or 4 hits = 64ths in this step, from the hit itself */
            int n = rnd01(&t->hrng) < 0.5f ? 1 : 3;
            float len = (float)sr * 60.f / (bpm * 4.f) * CDIV[efs_cdiv_index(t->p[EFS_CDIV])];
            t->rat_n = n; t->rat_gap = t->rat_cnt = len / (float)(n + 1); t->rat_vel = vel * 0.8f;
        }
        Stut *su = &stu[index];               /* glitch: a short stutter on this track */
        if (rnd01(&t->hrng) < ch * 0.1f) {
            float sw = g[EFS_G_SWING] * 0.5f, d = (float)sr * 60.f / (bpm * 4.f) * CDIV[efs_cdiv_index(t->p[EFS_CDIV])];
            stut_hit(su, &stp[index], d * ((t->pos & 1) ? 1.f - sw : 1.f + sw));
        }
    }
}

static inline int listen_src(const Track *t) {            /* -1 off, else the track listened to */
    int l = (int)(t->p[EFS_LISTEN] * 9.f); if (l > 8) l = 8;
    return l - 1;
}

/* TRIG CONDITIONS (Lef 25 nov), as on Elektron boxes. Codes:
   1..21 = % (COND_PCT), 22..56 = A:B (B = 2..8, A = 1..B), 57 FILL, 58 NOT FILL, 59 PRE, 60 NOT PRE,
   61 NEI, 62 NOT NEI, 63 1ST, 64 NOT 1ST, 65 LAST, 66 NOT LAST, 67..166 = 1..100 %.
   PRE: the result of the last other condition on this track; NEI: the same of the track before (T1 has none: false).
   A:B counts the passes of the track since PLAY; 1ST = the first pass; LAST = the bar before a preset change. */
static const unsigned char COND_PCT[21] = { 1, 2, 4, 6, 9, 13, 19, 25, 33, 41, 50, 59, 67, 75, 81, 87, 91, 94, 96, 98, 99 };
static int last_bar;
static int cond_pass(Track *t, int index, int c) {
    int r;
    if (c >= 67 && c <= 166) r = rnd01(&t->hrng) * 100.f < (float)(c - 66);   /* 1 .. 100 %, set on the PROB knob (Lef 29 nov) */
    else if (c >= 1 && c <= 21) r = rnd01(&t->hrng) * 100.f < COND_PCT[c - 1];
    else if (c <= 56) { int k = c - 22, b = 2; while (k >= b) { k -= b; b++; } r = t->loops % b == k; }
    else if (c <= 58) r = t->fill;
    else if (c <= 60) return (c == 59) == (t->cpre != 0);
    else if (c <= 62) return (c == 61) == (index > 0 && tr[index - 1].cpre != 0);
    else if (c <= 64) r = t->loops == 0;
    else if (c <= 66) r = last_bar;
    else return 1;
    if (c >= 57 && c <= 66 && (c & 1) == 0) r = !r;   /* the NOT forms are the even codes from 58 */
    t->cpre = r;
    return r;
}

/* OTOMAT (Lef 26 nov): a cellular-automaton sequencer after Otomata by Batuhan Bozkurt (2011), built from its rules.
   An 8 x 8 field of cells, each moving up, right, down or left one square per 16th. A cell that would leave the field
   turns back and fires: moving up or down it fires the track of its column, left or right the track of its row.
   Cells that land on the same square all turn a quarter clockwise. Tracks with ALGO = OTOMAT play on these hits. */
#define OTO_MAX 64
static struct { int n; signed char x[OTO_MAX], y[OTO_MAX], d[OTO_MAX]; } oto, oto0;   /* d: 0 up, 1 right, 2 down, 3 left */
static unsigned oto_mask, oto_pend;
static void oto_step(void) {
    static const int DX[4] = { 0, 1, 0, -1 }, DY[4] = { -1, 0, 1, 0 };
    unsigned e = 0;
    for (int i = 0; i < oto.n; i++) {
        int nx = oto.x[i] + DX[oto.d[i]], ny = oto.y[i] + DY[oto.d[i]];
        if (nx < 0 || nx > 7 || ny < 0 || ny > 7) { e |= 1u << ((oto.d[i] & 1) ? oto.y[i] : oto.x[i]); oto.d[i] = (signed char)((oto.d[i] + 2) & 3); }
        else { oto.x[i] = (signed char)nx; oto.y[i] = (signed char)ny; }
    }
    unsigned char cnt[64] = { 0 };
    for (int i = 0; i < oto.n; i++) cnt[oto.y[i] * 8 + oto.x[i]]++;
    for (int i = 0; i < oto.n; i++) if (cnt[oto.y[i] * 8 + oto.x[i]] > 1) oto.d[i] = (signed char)((oto.d[i] + 1) & 3);
    oto_pend |= e;
}
void efs_set_oto(int mask, int n, const int *cells) {   /* cells: x * 32 + y * 4 + d each; a new field starts from here */
    oto_mask = (unsigned)mask & 0xFFu; if (n < 0) n = 0; if (n > OTO_MAX) n = OTO_MAX; oto0.n = n;
    for (int i = 0; i < n; i++) { int c = cells[i]; oto0.x[i] = (signed char)((c >> 5) & 7); oto0.y[i] = (signed char)((c >> 2) & 7); oto0.d[i] = (signed char)(c & 3); }
    oto = oto0; oto_pend = 0;
}
int efs_oto_cell(int i) { return i < 0 || i >= oto.n ? -1 : oto.x[i] * 32 + oto.y[i] * 4 + oto.d[i]; }   /* the field as it moves now, for the screen */

/* TRIG.R and TRIG.D (mod destinations): read once per loop, at its first step */
static void seq_latch(Track *t) {
    if (t->lloop) t->hrng = t->hrng_loop; else t->hrng_loop = t->hrng;   /* LOOP LOCK (Lef 17 dec): same draws again = same variations */
    int len = t->len < 1 ? 1 : t->len;
    float x = (t->p[EFS_ROTM] - 0.5f) * 2.f * (float)len;
    int r = (int)(x + (x < 0.f ? -0.5f : 0.5f)) % len; if (r < 0) r += len;
    t->rot_e = r;
    float d = t->p[EFS_DENM];
    if (d >= 0.999f) t->keep_e = -1;
    else {
        int n = 0; for (int s = 0; s < len; s++) n += step_on(t, s);
        t->keep_e = d <= 0.f ? 0 : (int)(d * (float)n + 0.999f);
    }
}

static void seq_step(Track *t, int index) {
    t->pos++;
    if (t->pos >= t->len) { t->pos = 0; t->loops++; }
    if (t->pos == 0) seq_latch(t);
    track_lanes_step(&lk[index], t->p, t->pos, t->len, t);
    if (t->p[EFS_PMODE] < 0.5f) t->ppos = (t->ppos + 1) % t->plen;      /* A: the pitch lane runs on, heard or not */
    int rd = t->pos - t->rot_e; if (rd < 0) rd += t->len; if (rd < 0 || rd >= t->len) rd = t->pos;   /* where this step is read from (TRIG.R) */
    t->rd = rd;
    int own = (oto_mask >> index) & 1 ? (int)((oto_pend >> index) & 1) : step_on(t, rd);
    if (own && !((oto_mask >> index) & 1) && t->keep_e >= 0 && (int)t->prio[rd] >= t->keep_e) own = 0;   /* TRIG.D: a step of lower priority drops out */
    oto_pend &= ~(1u << index);
    if (own && t->cond[rd] && !cond_pass(t, index, t->cond[rd])) own = 0;   /* a step whose condition is not met counts as empty */
    if (own && t->p[EFS_PMODE] >= 0.5f) t->ppos = (t->ppos + 1) % t->plen;   /* B: the lane moves on every pattern hit, also one DENS, PROB or MUTE takes away */
    int cnd = t->cond[rd], pct = (cnd >= 1 && cnd <= 21) || (cnd >= 67 && cnd <= 166);
    int pass = own ? hit_gate(t, 0, pct) : 0;   /* decided once, also for a muted track */
    if (own && t->mo[rd] > 0) { double dd = g_step_s * CDIV[efs_cdiv_index(t->p[EFS_CDIV])] * (double)t->mo[rd] * 0.01; t->pend = dd < 1.0 ? 1.0 : dd; t->pend_rd = rd; t->pend_pass = pass; }   /* a live hit plays late by its delay */
    else seq_hit(t, index, own, 0, pass);
    /* LISTEN: tracks that listen to this one also play on its own pattern steps (heard or muted alike).
       LIST.M POST (default): only the steps that passed the source's DENS and PROB; PRE: every pattern step.
       Only the own pattern is passed on, never hits a track got by listening (nor stutters or repeats), so no loop can form */
    if (own) for (int j = 0; j < EFS_TRACKS; j++)
        if (j != index && listen_src(&tr[j]) == index && (pass || tr[j].p[EFS_LMODE] >= 0.5f)) seq_hit(&tr[j], j, 1, 1, -1);
}

/* ---------- master ---------- */
static void master_update(void) {
    Master *m = &mst;
    float f = g[EFS_G_FILTER];
    if (f < 0.47f) { m->fmode = 1; svf_set(&m->f, 20000.f * efs_exp2(-(0.47f - f) / 0.47f * 7.6f), 0.35f, sr); }
    else if (f > 0.53f) { m->fmode = 2; svf_set(&m->f, 20.f * efs_exp2((f - 0.53f) / 0.47f * 8.6f), 0.35f, sr); }
    else m->fmode = 0;
    m->f2.a1 = m->f.a1; m->f2.a2 = m->f.a2; m->f2.a3 = m->f.a3; m->f2.k = m->f.k;   /* same filter for the right side */
    m->dsend = g[EFS_G_DELAY];
    m->dlen = efs_clamp(3.f * 60.f / (bpm * 4.f) * sr, 1.f, (float)(DL_BUF - 2));   /* dotted eighth */
}

static inline void master_tick(float xl, float xr, float *L, float *R) {
    Master *m = &mst;
    if (m->fmode) {
        float hl, hr, ll = svf_tick(&m->f, xl, 0, &hl), lr = svf_tick(&m->f2, xr, 0, &hr);
        xl = m->fmode == 1 ? ll : hl; xr = m->fmode == 1 ? lr : hr;
    }
    float x = 0.5f * (xl + xr);
    float dl = buf_read(m->dl, m->dw, m->dlen, DL_BUF - 1), dr = buf_read(m->dr, m->dw, m->dlen, DL_BUF - 1);
    dl = onepole(&m->dz1, dl, 0.25f); dr = onepole(&m->dz2, dr, 0.25f);
    m->dw++;
    m->dl[m->dw & (DL_BUF - 1)] = x * m->dsend + dr * 0.55f;                 /* ping-pong */
    m->dr[m->dw & (DL_BUF - 1)] = dl * 0.55f;
    *L = xl + dl; *R = xr + dr;
}

/* ---------- live safety: never fall silent ----------
   A track or bus that runs away (NaN, inf or a huge value) is reset on the spot instead of muting the whole output */
static void *zero(void *d, unsigned long n) { unsigned char *c = d; while (n--) *c++ = 0; return d; }
static void heal_track(int i) {
    Track *t = &tr[i]; Voice *v = &t->v;
    strip_reset(&strip[i]);
    zero(&tankst[i], sizeof tankst[i]);
    zero(v, sizeof *v); v->lf = v->lc = 12.55f; v->cp = 1.f; v->cd = 0.f;
    t->ps = t->pt = 0.f; t->menv = t->menv2 = 0.f; t->menv_stage = t->menv2_stage = 0;
    for (int q = 0; q < 2; q++) { Fx *x = &fx[i][q]; float *b = x->buf; uint32_t rg = x->rng;
        zero(x, sizeof *x); x->buf = b; x->rng = rg; x->type = -1; x->cl = &clouds[i][q]; x->mx = &fxmx[i][q]; x->sp = &springs[i][q]; x->aw = &fxaw[i][q]; x->vt = &fxvt[i][q]; }
    tflp[i].ic1 = tflp[i].ic2 = tfhp[i].ic1 = tfhp[i].ic2 = 0.f; fbz[i] = fblp[i] = 0.f;
    t->lpi = t->lpo = 0.f; t->lg = t->lgt = 1.f;
    acid_reset(&acid[i]); acid[i].gate = -1; acid[i].slide_next = 0;
    dust_reset(&dust[i]);
    matter_reset(&matter[i]);
    hands_reset(&hands[i]);
    noise_reset(&nzs[i]);
    s101_reset(&s101[i]); ms20_reset(&ms20[i]); kp6_reset(&kp6[i]);
    chord_reset(&chord[i]);
    shark_reset(&shark[i]);
    hive_reset(&hive[i]);
    sid_reset(&sidv[i]);
    nebula_reset(i); thump_reset(i); gb_reset(i);
}
static void heal_bus(void) {
    for (int k = 0; k < 2; k++) { snd[k].type = -1; snd[k].idle = 0; }   /* the next block clears the slots */
    zero(&mst, sizeof mst); { Comp c = { 0 }; comp = c; }
    sumx[0] = sumx[1] = sumy[0] = sumy[1] = 0.f;
}
static inline int bad(float x) { return !(x == x) || x > 1e4f || x < -1e4f; }
/* INIT: empty every tail at once (effect slots, stutters, sends, master delay, CAP), so nothing rings on */
void efs_clear(void) {
    for (int i = 0; i < EFS_TRACKS; i++) heal_track(i);
    for (int i = 0; i <= EFS_TRACKS; i++) stut_clear(&stu[i]);
    heal_bus();
    cap_bars = 0; cap_want = -1;
    for (int i = 0; i < EFS_TRACKS; i++) { rpt_want[i] = 0; rpt_act[i] = 0.f; }
    if (playing) {                              /* INIT: every track starts again from step 1 on the next 16th */
        gcount = 1.0; gpos = -1;
        for (int i = 0; i < EFS_TRACKS; i++) { tr[i].count = 1.0; tr[i].pos = -1; tr[i].ppos = -1; tr[i].loops = 0; tr[i].cpre = 0; }
    }
}
float efs_track_peak(int i) { if (i < 0 || i >= EFS_TRACKS) return 0.f; float v = tpk[i]; tpk[i] = 0.f; return v; }   /* per-track clip warning on LEVEL (Lef 6 dec) */
float efs_out_peak(void) { float v = opk; opk = 0.f; return v; }   /* the OUT meter on PERFORM (Lef 4 dec) */
float efs_comp_gr(void) { float v = comp.gr_min; comp.gr_min = 0.f; return v; }

/* ---------- public ---------- */
void efs_init(float rate) {
    for (int q = 0; q < EFS_TRACKS; q++) { scenv[q] = 0.f; scg[q] = 1.f; }
    wt_build(); wt_builtin();
    sr = rate; inv_sr = 1.f / rate; screl = efs_exp(-1.f / (0.15f * rate));
    acid_init(rate);
    lm_c = 1.f - efs_exp(-1.f / (0.8f * rate));
    for (int i = 0; i < EFS_TRACKS; i++) { zero(&acid[i], sizeof acid[i]); acid[i].gate = -1; zero(&dust[i], sizeof dust[i]); dust_reset(&dust[i]); dust[i].rng = 0x9E3779B9u ^ (uint32_t)(i * 7919 + 1); zero(&chord[i], sizeof chord[i]); chord_reset(&chord[i]); chord[i].rng = 0x51ED27u ^ (uint32_t)(i * 104729 + 3);
        zero(&shark[i], sizeof shark[i]); shark_reset(&shark[i]); shark[i].rng = 0x5A4C7u ^ (uint32_t)(i * 7368787 + 9);
        zero(&sidv[i], sizeof sidv[i]); sidv[i].rng = 0x51D0u ^ (uint32_t)(i * 2654435761u + 3); sid_reset(&sidv[i]);
        zero(&hive[i], sizeof hive[i]); hive[i].rng = 0x417E5u ^ (uint32_t)(i * 9737333 + 11); hive_reset(&hive[i]);
        zero(&matter[i], sizeof matter[i]); matter_reset(&matter[i]); matter[i].rng = 0xB1ACC0DEu ^ (uint32_t)(i * 15485863 + 5);
        zero(&hands[i], sizeof hands[i]); hands_reset(&hands[i]); hands[i].rng = 0xC1A55u ^ (uint32_t)(i * 2654435761u + 7);
        zero(&s101[i], sizeof s101[i]); s101[i].rng = 0x101A7u ^ (uint32_t)(i * 2654435761u + 17); s101_reset(&s101[i]);
        zero(&ms20[i], sizeof ms20[i]); ms20[i].rng = 0x20A5u ^ (uint32_t)(i * 2654435761u + 23); ms20_reset(&ms20[i]);
        zero(&kp6[i], sizeof kp6[i]); kp6[i].rng = 0x66A7u ^ (uint32_t)(i * 2654435761u + 29); kp6_reset(&kp6[i]);
        zero(&nzs[i], sizeof nzs[i]); nzs[i].rng = 0x20153Du ^ (uint32_t)(i * 2654435761u + 13); noise_reset(&nzs[i]);
        for (int k = 0; k < LK_LANES; k++) lk[i].par[k] = -1; }
    for (int k = 0; k < LK_LANES; k++) lk[EFS_TRACKS].par[k] = -1;
    gl_len = 64;
    for (int i = 0; i < EFS_TRACKS; i++) {
        Track *t = &tr[i];
        Track zero = { 0 };
        *t = zero; t->lg = t->lgt = 1.f;
        for (int k = 0; k < 8; k++) t->mdst[k] = -1;
        for (int p = 0; p < EFS_PARAM_COUNT; p++) t->p[p] = 0.5f;
        t->p[EFS_CHANCE] = 1.f; t->p[EFS_CDIV] = 0.5f; t->p[EFS_DENM] = 1.f; t->p[EFS_ROTM] = 0.5f; t->keep_e = -1;
        t->p[EFS_ARP] = 0.f; t->p[EFS_ARP_RATE] = 0.3125f; t->p[EFS_ARP_OCT] = 0.f; t->p[EFS_ARP_GATE] = 1.f; t->p[EFS_ARP_VAR] = t->p[EFS_ARP_SWING] = t->p[EFS_ARP_HOLD] = t->p[EFS_ARP_SRC] = 0.f;
        t->p[EFS_GB_POS] = 0.f; t->p[EFS_GB_SIZE] = 0.4f; t->p[EFS_GB_DENS] = 0.45f; t->p[EFS_GB_HEADS] = 0.f; t->p[EFS_GB_SPREAD] = 0.5f; t->p[EFS_GB_TEXT] = 0.3f; t->p[EFS_GB_REV] = 0.2f; t->p[EFS_GB_PSPR] = 0.f; t->p[EFS_GB_JIT] = 0.1f; t->p[EFS_GB_FRZ] = 0.f;
        t->p[EFS_VRHY] = t->p[EFS_VPIT] = t->p[EFS_VSND] = 0.f;
        t->p[EFS_L1DP] = t->p[EFS_L2DP] = t->p[EFS_L3DP] = 0.f; t->p[EFS_L3WV] = t->p[EFS_L3HZ] = t->p[EFS_L3PH] = 0.f;
        t->p[EFS_L4DP] = t->p[EFS_L4WV] = t->p[EFS_L4HZ] = t->p[EFS_L4PH] = 0.f;
        t->p[EFS_EATK] = t->p[EFS_EDCY] = t->p[EFS_E2ATK] = t->p[EFS_E2DCY] = 0.f;
        t->p[EFS_HN_MIX] = t->p[EFS_HN_TYPE] = t->p[EFS_HN_ATK] = 0.f; t->p[EFS_HN_DEC] = 0.4f; t->p[EFS_HN_FLT] = 0.5f;
        t->p[EFS_NZ_TYPE] = t->p[EFS_NZ_VAR] = t->p[EFS_NZ_DENS] = t->p[EFS_NZ_RATE] = t->p[EFS_NZ_FTYP] = t->p[EFS_NZ_FDRV] = t->p[EFS_NZ_QMIX] = t->p[EFS_NZ_QIN] = 0.f;
        t->p[EFS_NZ_SIZE] = 0.4f; t->p[EFS_NZ_COL] = 0.5f; t->p[EFS_NZ_TUNE] = 0.5f; t->p[EFS_NZ_CUT] = 1.f; t->p[EFS_NZ_RES] = 0.2f; t->p[EFS_NZ_MORPH] = 0.f;
        t->p[EFS_S1_SAW] = 0.8f; t->p[EFS_S1_PUL] = 0.f; t->p[EFS_S1_SUB] = 0.6f; t->p[EFS_S1_NOI] = 0.f; t->p[EFS_S1_PW] = 0.5f; t->p[EFS_S1_PWM] = 0.f; t->p[EFS_S1_PWS] = t->p[EFS_S1_SUBM] = 0.f;
        t->p[EFS_S1_SUS] = 0.6f; t->p[EFS_S1_REL] = 0.25f; t->p[EFS_S1_FENV] = 0.75f; t->p[EFS_S1_KEYF] = 0.5f; t->p[EFS_S1_LRT] = 0.4f; t->p[EFS_S1_LWV] = 0.f; t->p[EFS_S1_LPIT] = t->p[EFS_S1_LFLT] = 0.f;
        t->p[EFS_S1_ARP] = t->p[EFS_S1_RATE] = t->p[EFS_S1_HOLD] = 0.f; t->p[EFS_S1_OCT] = 0.5f;
        for (int k = 0; k <= EFS_M2_LAST - EFS_M2_BASE; k++) t->p[EFS_M2_BASE + k] = 0.f;
        t->p[EFS_M2_BASE + M2_V1W] = 0.125f; t->p[EFS_M2_BASE + M2_V1O] = 0.625f; t->p[EFS_M2_BASE + M2_V2W] = 0.125f; t->p[EFS_M2_BASE + M2_V2O] = 0.625f; t->p[EFS_M2_BASE + M2_V2T] = 0.5f;
        t->p[EFS_M2_BASE + M2_M1] = 0.85f; t->p[EFS_M2_BASE + M2_M2] = 0.7f; t->p[EFS_M2_BASE + M2_PW] = 0.5f; t->p[EFS_M2_BASE + M2_FEG] = 0.7f; t->p[EFS_M2_BASE + M2_KEYF] = 0.5f; t->p[EFS_M2_BASE + M2_PEG] = 0.5f;
        t->p[EFS_M2_BASE + M2_E1A] = 0.15f; t->p[EFS_M2_BASE + M2_E1S] = 1.f; t->p[EFS_M2_BASE + M2_E1R] = 0.3f; t->p[EFS_M2_BASE + M2_SUS] = 0.6f; t->p[EFS_M2_BASE + M2_REL] = 0.3f; t->p[EFS_M2_BASE + M2_MGR] = 0.4f; t->p[EFS_M2_BASE + M2_OCT] = 0.5f;
        for (int k = 0; k <= EFS_K6_LAST - EFS_K6_BASE; k++) t->p[EFS_K6_BASE + k] = 0.f;
        t->p[EFS_K6_BASE + K6_OCT] = 0.5f; t->p[EFS_K6_BASE + K6_PW] = 0.5f; t->p[EFS_K6_BASE + K6_VOICE] = 0.55f; t->p[EFS_K6_BASE + K6_FENV] = 0.7f; t->p[EFS_K6_BASE + K6_KEYF] = 0.5f; t->p[EFS_K6_BASE + K6_SUS] = 0.6f; t->p[EFS_K6_BASE + K6_REL] = 0.3f;
        t->p[EFS_K6_BASE + K6_LRT] = 0.4f; t->p[EFS_K6_BASE + K6_ENS] = 0.9f; t->p[EFS_K6_BASE + K6_ENSM] = 0.6f; t->p[EFS_K6_BASE + K6_AOCT] = 0.5f;
        t->p[EFS_NZ_FENV] = t->p[EFS_NZ_QENV] = 0.5f; t->p[EFS_NZ_FMIX] = 1.f; t->p[EFS_NZ_QFRQ] = 0.7f; t->p[EFS_NZ_QQ] = 0.3f; t->p[EFS_NZ_QRAD] = 0.3f; t->p[EFS_NZ_QSHP] = 0.f;
        t->p[EFS_NCOLOR] = 0.f; t->p[EFS_BSIZE] = 0.3f;
        t->p[EFS_CVOICE] = t->p[EFS_CCHOR] = t->p[EFS_CHPF] = 0.375f;   /* CHORD: close triad, chorus I, flat */
        t->p[EFS_FATK] = t->p[EFS_PWM] = 0.f;
        t->len = 16; t->pos = -1;
        t->plen = 16; t->ppos = -1;
        t->p[EFS_GLIDE] = 0.f; t->p[EFS_PMODE] = 0.f; t->p[EFS_RVOL] = 0.f; t->p[EFS_ENGINE] = 0.f; t->p[EFS_ATTACK] = 0.f; t->p[EFS_LISTEN] = 0.f; t->p[EFS_LCHANCE] = 1.f; t->p[EFS_STDIV] = 0.f; t->p[EFS_STAUTO] = 0.f;
        t->p[EFS_ST_RAMP] = 0.f; t->p[EFS_ST_EDEST] = 0.5f / ST_DESTS; t->p[EFS_ST_EDEPTH] = 0.5f; t->p[EFS_ST_GLITCH] = 0.f; t->p[EFS_ST_LDEPTH] = t->p[EFS_ST_LSPEED] = 0.f; t->p[EFS_ST_LDEST] = 0.5f / ST_DESTS; t->p[EFS_ST_SNAP] = 0.7f; t->p[EFS_ST_MIX] = 1.f; t->p[EFS_COLOR] = 0.5f; t->p[EFS_EDEPTH] = 0.5f; t->p[EFS_L1HZ] = t->p[EFS_L2HZ] = 0.f; t->p[EFS_G1TEX] = t->p[EFS_G1FRZ] = t->p[EFS_G2TEX] = t->p[EFS_G2FRZ] = 0.f; t->p[EFS_G1POS] = t->p[EFS_G1REV] = t->p[EFS_G2POS] = t->p[EFS_G2REV] = 0.f; t->p[EFS_AGATE] = 0.5f; t->p[EFS_CURVE] = t->p[EFS_PENV] = t->p[EFS_FOLD] = t->p[EFS_STIME] = 0.f; t->p[EFS_VPRND] = t->p[EFS_TUNE] = 0.f; t->p[EFS_VDEC] = 0.5f; t->p[EFS_TATK] = t->p[EFS_GDRIVE] = 0.f; t->p[EFS_NFILT] = 0.5f; t->p[EFS_CHAMT] = 1.f; t->p[EFS_CHAOS] = 0.f; t->p[EFS_SC_SRC] = t->p[EFS_SC_AMT] = 0.f; t->p[EFS_EQ1_G] = t->p[EFS_EQ2_G] = 0.5f; t->p[EFS_SCHOR] = 0.f; t->p[EFS_SEQ_L] = t->p[EFS_SEQ_M] = t->p[EFS_SEQ_F] = t->p[EFS_SEQ_H] = 0.5f; t->p[EFS_SCOMP] = t->p[EFS_BMONO] = 0.f; t->p[EFS_BMONO_F] = 0.25f; t->p[EFS_SSAT] = 0.f; t->p[EFS_SCON] = 0.1f; for (int k = EFS_SM_ALGO; k <= EFS_SM_ING; k++) t->p[k] = 0.f; t->p[EFS_SM_END] = 1.f; t->p[EFS_SM_PITCH] = t->p[EFS_SM_TUNE] = t->p[EFS_SM_ING] = t->p[EFS_SM_RGN] = 64.f / 127.f; t->p[EFS_SM_TIME] = 56.f / 127.f; t->p[EFS_ACID_SLT] = 0.458f; t->p[EFS_ACID_ACC] = 0.5f; t->p[EFS_VDCLK] = 2.5f / 6.f; t->vd_idx = -1000000; t->p[EFS_SC_TIME] = 0.5f; t->p[EFS_SC_FILT] = 0.5f; t->p[EFS_L1OF] = t->p[EFS_L2OF] = t->p[EFS_L3OF] = 0.5f; t->p[EFS_LK_GLIDE] = t->p[EFS_LK_HOLD] = 0.f; t->p[EFS_LMODE] = 0.f; t->p[EFS_SID_SUS] = 0.6f; t->p[EFS_SID_PWM] = t->p[EFS_SID_SUB] = t->p[EFS_SID_FMODE] = t->p[EFS_SID_CHIP] = t->p[EFS_SID_HOLD] = t->p[EFS_SID_ARP] = t->p[EFS_SID_RATE] = 0.f; t->p[EFS_SID_OCT] = 3.5f / 7.f; t->p[EFS_J6_WAVE] = 2.5f / 3.f;   /* J60: SAW + PULSE, the rest of the DCO page 0 */ t->p[EFS_DECP] = 0.5f; t->p[EFS_TK_ENV] = 0.5f; for (int k = EFS_WT_SYNA; k <= EFS_WT_UNID; k++) t->p[k] = 0.f; t->p[EFS_WT_BNDA] = t->p[EFS_WT_BNDB] = 0.5f; t->p[EFS_WT_UNIV] = 0.125f; t->p[EFS_WT_UNID] = 0.3f; t->p[EFS_WT_OTUNE] = 0.6f; t->p[EFS_WT_OFINE] = 0.5f; sclast[i] = -1; scte[i] = 9.f; t->tw = t->twt = t->twc = 0.f; t->fcur = 0.5f; t->ufst = 0; t->ufv = 0.f; t->p[EFS_UF_ATK] = 0.f; t->p[EFS_UF_DEC] = 0.5f; t->p[EFS_UF_SUS] = 0.f; t->p[EFS_UF_REL] = 0.3f; t->p[EFS_UF_CRV] = 0.f; t->p[EFS_UF_AMT] = 0.5f; t->trig_clk = -1;
        for (int q = 0; q < EFS_MAX_STEPS; q++) t->acc[q] = rnd01(&t->rng);
        t->rng = 0x9E3779B9u * (uint32_t)(i + 1);
        t->hrng = t->hrng_loop = 0x7F4A7C15u * (uint32_t)(i + 1); t->lloop = 0;
        t->v.lf = t->v.lc = 12.55f;
        t->v.cp = 1.f; t->v.cd = 0.f;
        for (int k = 0; k < 2; k++) for (int q = 0; q < 16; q++) t->rnd[k].ring[q] = rndpm(&t->rng);
        t->p[EFS_FB_SEND] = 0.f; t->p[EFS_RV_SEND] = 0.f;
        for (int q = 0; q < 2; q++) { fx[i][q].buf = fxbuf[i][q]; fx[i][q].cl = &clouds[i][q]; fx[i][q].mx = &fxmx[i][q]; fx[i][q].sp = &springs[i][q]; fx[i][q].aw = &fxaw[i][q]; fx[i][q].vt = &fxvt[i][q]; fx[i][q].type = -1; fx[i][q].rng = 0x51ED27u + (uint32_t)(i * 2 + q); }
        t->p[EFS_FX1_TYPE] = t->p[EFS_FX2_TYPE] = 0.f; t->p[EFS_FX1_D] = t->p[EFS_FX2_D] = 0.f;
        t->level_cur = 0.f;
        update_track(t, EFS_MAX_BLOCK);
        black_coefs(&t->v, 0.5f);
    }
    for (int i = 0; i < EFS_G_COUNT; i++) g[i] = 0.f;
    g[EFS_G_DENS] = 0.5f; g[EFS_G_FILTER] = 0.5f; g[EFS_G_MCHANCE] = 1.f; g[EFS_G_SA_FILT] = g[EFS_G_SB_FILT] = 0.5f;
    /* A = REVERB, B = DELAY 1/8D; compressor GLUE, audible glue */
    g[EFS_G_SA_TYPE] = 2.5f / SD_TYPES; g[EFS_G_SA_P1] = 0.55f; g[EFS_G_SA_P2] = 0.55f; g[EFS_G_SA_P3] = 0.5f; g[EFS_G_SA_P4] = 0.25f; g[EFS_G_SA_RET] = 0.6f;
    g[EFS_G_SB_TYPE] = 6.5f / SD_TYPES; g[EFS_G_SB_P1] = 0.68f; g[EFS_G_SB_P2] = 0.4f; g[EFS_G_SB_P3] = 0.6f; g[EFS_G_SB_P4] = 0.8f; g[EFS_G_SB_RET] = 0.6f;
    g[EFS_G_C_TYPE] = 0.1f; g[EFS_G_C_THR] = 0.5f; g[EFS_G_C_RATIO] = 0.324f; g[EFS_G_C_ATK] = 0.2f; g[EFS_G_C_REL] = 0.3f; g[EFS_G_C_SAT] = 0.15f; g[EFS_G_C_MIX] = 1.f;   /* -20 dB, 3:1, 0.4 ms, 45 ms */
    for (int k = 0; k < 2; k++) {
        Send *sd = &snd[k]; Send z = { 0 }; *sd = z;
        sd->pl = &plates[k]; sd->cs = &csrev[k]; sd->lp = &loops[k]; sd->bl = sdbuf[k][0]; sd->br = sdbuf[k][1];
        loops[k].rng = 0xC0FFEEu + (uint32_t)k; sd->type = -1;
        sd->gx.rng = 0x6A41A5u + (uint32_t)k; sd->gx.cl = &clsend[k]; sd->gx.sp = spsend[k]; sd->gx.buf = sd->bl; sd->gx.blen = SD_BUF;
    }
    { Comp c = { 0 }; comp = c; }
    g[EFS_G_ST_LEN] = 3.5f / ST_LENS; g[EFS_G_ST_RAMP] = 0.f; g[EFS_G_ST_EDEST] = 0.5f / ST_DESTS; g[EFS_G_ST_LDEST] = 0.5f / ST_DESTS;
    g[EFS_G_ST_EDEPTH] = 0.5f; g[EFS_G_ST_SNAP] = 0.7f; g[EFS_G_ST_MIX] = 1.f;
    for (int i = 0; i <= EFS_TRACKS; i++) {
        Stut z = { 0 }; stu[i] = z;
        stu[i].bl = stbuf[i]; stu[i].br = i == EFS_TRACKS ? stbuf[EFS_TRACKS + 1] : 0;
        stu[i].rng = 0x5EED00u + (uint32_t)i; stu[i].len16 = 1.f;
    }
    playing = 0; gpos = -1;
}

static void clk_block(void);
/* MONITOR (1.0.19): where the time goes. aarch64 counter, read only while switched on; slots 0..23 = per track (voice, FX chain, rest), 24 master, 25 sends, 26 comp, 27 whole block */
static int prof_on; static unsigned long long prof_acc[28], prof_pt, prof_blk, prof_t0;
#if defined(__aarch64__)
static inline unsigned long long prof_rd(void) { unsigned long long v; __asm__ volatile("mrs %0, cntvct_el0" : "=r"(v)); return v; }
unsigned long long efs_prof_freq(void) { unsigned long long v; __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(v)); return v; }
#else
static inline unsigned long long prof_rd(void) { return 0; }
unsigned long long efs_prof_freq(void) { return 1; }
#endif
#define PROF_LAP(slot) do { if (prof_on) { unsigned long long q_ = prof_rd(); prof_acc[slot] += q_ - prof_pt; prof_pt = q_; } } while (0)
void efs_prof_set(int on) { if (on && !prof_on) { for (int i = 0; i < 28; i++) prof_acc[i] = 0; prof_blk = 0; } prof_on = on; }
unsigned long long efs_prof_get(int i) { return i >= 0 && i < 28 ? prof_acc[i] : 0; }
unsigned long long efs_prof_blocks(void) { return prof_blk; }
void efs_render(int frames) {
    if (prof_on) prof_t0 = prof_rd();
    if (frames > EFS_MAX_BLOCK) frames = EFS_MAX_BLOCK;
    clk_block();                                   /* an external MIDI clock leads tempo and transport */
    wt_buffer_step();                              /* a new Sample-button take becomes the BUFFER table */
    double step = (double)sr * 60.0 / ((double)bpm * 4.0); g_step_s = step;
    cap_step = step;
    float swing = g[EFS_G_SWING] * 0.5f;                                   /* up to 75 % */
    if (playing) steppos = (double)gpos + 1.0 - gcount / step; else steppos += (double)frames / step;
    float lstep[EFS_TRACKS], lv[EFS_TRACKS], sa[EFS_TRACKS], sb[EFS_TRACKS];
    int pa[EFS_TRACKS], pb[EFS_TRACKS];
    float gl[EFS_TRACKS], gr[EFS_TRACKS];
    for (int i = 0; i < EFS_TRACKS; i++) {
        update_track(&tr[i], frames);
        lstep[i] = (tr[i].level - tr[i].level_cur) / (float)frames;
        lv[i] = tr[i].level_cur;
        tr[i].level_cur = tr[i].level;
        /* PERF WASH (EFS_G_FDBK) opens send A a little on every track and pushes its tail; send B is left alone (Lef 24 nov) */
        sa[i] = efs_clamp(tr[i].p[EFS_FB_SEND] + g[EFS_G_FDBK] * 0.4f, 0.f, 1.f);
        sb[i] = tr[i].p[EFS_RV_SEND];
        pa[i] = tr[i].p[EFS_PRE_A] > 0.5f; pb[i] = tr[i].p[EFS_PRE_B] > 0.5f;
        float pn = tr[i].p[EFS_PAN] * 0.25f;                                  /* constant power, centre = 1 / 1 */
        gl[i] = 1.4142f * efs_sin2pi(pn + 0.25f); gr[i] = 1.4142f * efs_sin2pi(pn);
    }
    /* after update_track, so a CLOCK moved by MOD counts too (Lef 22 nov): a new clock divider keeps the track locked to the master clock: its next step is the one it would
       have reached had it always run at this rate, so going back to 1 lines up with the other tracks again */
    for (int i = 0; i < EFS_TRACKS && playing; i++) {
        Track *t = &tr[i];
        int ci = efs_cdiv_index(t->p[EFS_CDIV]);
        if (ci == t->cdi) continue;
        t->cdi = ci;
        if (t->pos < 0) continue;
        double c = CDIV[ci], T = steppos < 0.0 ? 0.0 : steppos;
        long long k = (long long)(T / c);
        if ((double)k * c < T - 1e-9) k++;
        t->pos = (int)((k - 1) % t->len); if (t->pos < 0) t->pos += t->len;
        if (t->p[EFS_PMODE] < 0.5f) { t->ppos = (int)((k - 1) % t->plen); if (t->ppos < 0) t->ppos += t->plen; }
        t->count = ((double)k * c - T) * step;
        if (t->count < 1.0) t->count = 1.0;
    }
    master_update();
    for (int k = 0; k < 2; k++) {
        const float *q = &g[k ? EFS_G_SB_TYPE : EFS_G_SA_TYPE];
        int ty = (int)(q[0] * (float)SD_TYPES); if (ty >= SD_TYPES) ty = SD_TYPES - 1; ty = SD_ORDER[ty];
        for (int j = 0; j < 4; j++) snd[k].p[j] = q[1 + j];
        snd[k].ret = q[5]; snd[k].filt = g[k ? EFS_G_SB_FILT : EFS_G_SA_FILT];
        send_update(&snd[k], ty, sr, bpm, k ? 0.f : g[EFS_G_FDBK]);
    }
    comp_update(&comp, &g[EFS_G_C_TYPE], sr, g[EFS_G_COMP]);
    comp.man = g[EFS_G_C_MKUP] > 0.004f ? efs_exp2((g[EFS_G_C_MKUP] - 0.004f) / 0.996f * 12.f * 0.1661f) : 0.f;   /* MAKE-UP by hand, dB -> gain */
    stut_update(&stp[EFS_TRACKS], &g[EFS_G_ST_RAMP], &g[EFS_G_ST_LDEPTH], sr, bpm);
    for (int i = 0; i < EFS_TRACKS; i++) stut_update(&stp[i], &tr[i].p[EFS_ST_RAMP], &tr[i].p[EFS_ST_LDEPTH], sr, bpm);
    {   int k = (int)(g[EFS_G_ST_SWEEP] * 4.f + 0.5f), q = (int)(g[EFS_G_ST_RISE] * 4.f + 0.5f);
        float sw = k > 0 ? (float)((4 << k) * cap_step) : 0.f, ri = q > 0 ? (float)(((const int[]){ 0, 2, 4, 16, 32 })[q] * cap_step) : 0.f;   /* SWEEP DOWN 1/2 .. 4 bars, SWEEP UP (was RISE) 1/8, 1/4, 1 bar, 2 bars */
        for (int i = 0; i <= EFS_TRACKS; i++) { stp[i].sweep = sw; stp[i].rise = ri; stp[i].rq = q; stp[i].sq = k; } }
    for (int i = 0; i < EFS_TRACKS; i++) {
        float dv = tr[i].p[EFS_STDIV];             /* 0 = follow the shared LENGTH */
        int k = (int)(dv * (ST_LENS + 1)) - 1;
        if (k < 0) k = st_len_index(g[EFS_G_ST_LEN]); if (k >= ST_LENS) k = ST_LENS - 1;
        stu[i].len16 = tr[i].rep ? REP16[tr[i].rep - 1] : ST_LEN16[k];
        if (!playing) stut_start(&stu[i], &stp[i]);
    }
    if (!playing) stut_start(&stu[EFS_TRACKS], &stp[EFS_TRACKS]);
    else if ((float)gsince < stp[EFS_TRACKS].step * 0.4f)
        for (int i = 0; i <= EFS_TRACKS; i++) stut_start_back(&stu[i], &stp[i], gsince);
    const float gtarget = volume * volume, gk = 1.f - efs_exp(-1.f / (0.01f * sr));   /* VOLUME glides (10 ms) per sample: no steps, no clicks */
    for (int n = 0; n < frames; n++) {
        fclk++;
        if (playing) {
            gsince++;
            if ((gcount -= 1.0) <= 0.0) { gcount += step; gpos++; gsince = 0; if (oto.n) oto_step(); lanes_step(&lk[EFS_TRACKS], g, gpos % gl_len); stut_auto(); for (int i = 0; i <= EFS_TRACKS; i++) stut_start(&stu[i], &stp[i]);
                if (mlen > 0 && gpos > 0 && gpos % mlen == 0)   /* MASTER LENGTH: all tracks from step 1 again, on this 16th */
                    for (int i = 0; i < EFS_TRACKS; i++) { tr[i].pos = tr[i].len - 1; tr[i].ppos = tr[i].plen - 1; tr[i].count = 1.0; }
                }
            if (cap_bars) cap_tick();
            for (int k = 0; k < 2 * EFS_TRACKS; k++) {   /* tracks that FOLLOW step after the others, so they hear this step's note */
                int i = k % EFS_TRACKS;
                if ((follow_src(&tr[i]) >= 0) != (k >= EFS_TRACKS)) continue;
                if ((tr[i].count -= 1.0) <= 0.0) {
                    seq_step(&tr[i], i);
                    double d = step * CDIV[efs_cdiv_index(tr[i].p[EFS_CDIV])];
                    tr[i].sdur = (tr[i].pos & 1) ? d * (1.0 - swing) : d * (1.0 + swing); tr[i].count += tr[i].sdur;
                } }
            for (int i = 0; i < EFS_TRACKS; i++)
                if (tr[i].pend > 0.0 && (tr[i].pend -= 1.0) <= 0.0) {   /* a live hit whose delay has run out */
                    int keep = tr[i].rd; tr[i].pend = 0.0; tr[i].rd = tr[i].pend_rd;
                    seq_hit(&tr[i], i, 1, 0, tr[i].pend_pass); tr[i].rd = keep;
                }
            for (int i = 0; i < EFS_TRACKS; i++)
                if (tr[i].rat_n > 0 && (tr[i].rat_cnt -= 1.f) <= 0.f) {
                    tr[i].rat_n--; tr[i].rat_cnt += tr[i].rat_gap;
                    if (!tr[i].mute && !cap_bars) { hits |= 1u << i; efs_trigger(i, tr[i].rat_vel); }
                }
            for (int i = 0; i < EFS_TRACKS; i++) {   /* ARP notes */
                Track *a = &tr[i];
                if (!a->arp_on) continue;
                if (a->arp_gcnt > 0.f && (a->arp_gcnt -= 1.f) <= 0.f) a->v.drop = 1;   /* GATE: the note is cut */
                if ((a->arp_left -= 1.0) <= 0.0 || a->mute) { a->arp_on = 0; continue; }
                if ((a->arp_cnt -= 1.f) > 0.f) continue;
                a->arp_par ^= 1; a->arp_cnt += a->arp_gap * (a->arp_par ? 1.f - a->arp_sw : 1.f + a->arp_sw);
                float vr = a->p[EFS_ARP_VAR], r = rnd01(&a->rng);
                if (r < vr * 0.5f) { arp_next(a); continue; }                    /* VAR.A: a rest ... */
                if (r < vr) a->arp_k = (int)(rnd01(&a->rng) * (float)a->arp_n) % a->arp_n;   /* ... or another note of the list */
                a->pt = a->arp_l[a->arp_k]; arp_next(a);
                float g = a->p[EFS_ARP_GATE]; a->arp_gcnt = g > 0.98f ? 0.f : a->arp_gap * (0.1f + 0.9f * g);
                if (!cap_bars) { hits |= 1u << i; efs_trigger(i, a->arp_vel); }
            }
        }
        sm_play = playing; sm_bpm = bpm; sample_gen_io(n, playing && gsince == 0 && (gpos & 15) == 0);   /* the Sample button: GENERAL buffer, on the bar */
        float sl = 0.f, sr2 = 0.f, ina = 0.f, inb = 0.f;
        dn = -dn;                                  /* +-1e-15 (-300 dB): far below hearing, keeps decaying tails out of the slow denormal range */
        for (int i = 0; i < EFS_TRACKS; i++) {
            lv[i] += lstep[i];
            if (prof_on) prof_pt = prof_rd();
            /* voice and effect slots at full level, then the track LEVEL like a mixer fader;
               a PRE send is taken before that fader, so LEVEL 0 leaves only the wet signal */
            if (tr[i].engine == GRAIN_ENGINE) gbo[i] = gb_tick(i, tr[i].v.active);
            if (tr[i].engine == NEBULA_ENGINE) cey[i] = nebula_tick(i, tr[i].v.active);   /* the nebula runs on between the hits */
            float o = (tr[i].v.active ? voice_tick(&tr[i], 1.f) : 0.f), gside = 0.f;
            if (SM_ENG(tr[i].engine)) o += sample_io(i, n, playing && gsince == 0 && (gpos & 15) == 0);   /* SAMPLE: recording and MON.L */
            {   int e = tr[i].engine;           /* DRIVE of the engines that have no drive of their own */
                if (tr[i].gdrive > 1.0001f && (e == DUST_ENGINE || e == CHORD_ENGINE || e == MATTER_ENGINE || e == HIVE_ENGINE || e == NEBULA_ENGINE || e == WAVE_ENGINE || e == NOISE_ENGINE || e == GRAIN_ENGINE))
                    o = efs_tanh(o * tr[i].gdrive) / efs_sqrt(tr[i].gdrive); }
            PROF_LAP(i * 3);
            o += dn;
            {   /* FB.AUX (drum engines, Lef 15 dec): the finished track goes back in before the filter, through a soft clip and a tilt tone (FB.TON: left dark, right bright); only while the voice sounds, STOP and a silent voice empty the loop */
                float fa = tr[i].p[EFS_FB_AMT];
                if (fa > 0.001f && playing && tr[i].v.active) {
                    float tn = tr[i].p[EFS_FB_TON], x = fbz[i], y;
                    float fc = tn < 0.47f ? 300.f * efs_exp2(tn / 0.47f * 4.9f) : tn > 0.53f ? 150.f * efs_exp2((tn - 0.53f) / 0.47f * 5.f) : 1000.f;
                    float ca = 1.f - efs_exp(-6.2832f * fc * inv_sr);
                    fblp[i] += ca * (x - fblp[i]);
                    y = tn < 0.47f ? fblp[i] : tn > 0.53f ? x - fblp[i] : x;
                    o += efs_tanh(y * (1.f + 3.f * fa)) * (fa * fa * 1.1f);
                } else { fbz[i] = 0.f; fblp[i] = 0.f; }
            }
            { float hp; o = svf_tick(&tflp[i], o, 0, 0); svf_tick(&tfhp[i], o, 0, &hp); o = hp; }   /* FILTER */
            {   Track *t = &tr[i]; float pre = o;
                Fx *f0 = &fx[i][0], *f1 = &fx[i][1];   /* a FILTER slot always comes after DRIVE or CRUSH, whatever slot it is in */
                if (f0->type == FX_FILTER && (f1->type == FX_DRIVE || f1->type == FX_CRUSH)) { Fx *q = f0; f0 = f1; f1 = q; }
                for (int q = 0; q < 2; q++) { Fx *z = &fx[i][q]; if (z->type == FX_VOCODER) { int c = z->vt->src; z->vt->ext = c >= 0 && c < EFS_TRACKS && c != i ? scraw[c] : 0.f; } }   /* VOCODER T1 .. T8 */
                o = fx_tick(f0, o);
                int wide = FX_STEREO(f0->type) && (f1->type == FX_FILTER || f1->type == FX_DRIVE || f1->type == FX_CRUSH || f1->type == FX_RING);
                if (wide) {   /* slots in series for the width too (Lef 19 nov): slot 2 runs on left and right, the right on a twin with its own filter state */
                    Fx s = *f1; float *z = fxsh[i]; s.f.ic1 = z[0]; s.f.ic2 = z[1]; s.hold = z[2];
                    float l = fx_tick(f1, o + f0->side), r = fx_tick(&s, o - f0->side);
                    z[0] = s.f.ic1; z[1] = s.f.ic2; z[2] = s.hold;
                    o = (l + r) * 0.5f; gside = (l - r) * 0.5f;
                } else { o = fx_tick(f1, o); fxsh[i][0] = fxsh[i][1] = fxsh[i][2] = 0.f; }
                t->lpi += lm_c * (pre * pre - t->lpi); t->lpo += lm_c * (o * o - t->lpo);
                t->lg += 0.0005f * (t->lgt - t->lg); o *= t->lg;
                ctap[i] = bad(o) ? 0.f : o;
                fbz[i] = bad(o) ? 0.f : (o > 4.f ? 4.f : o < -4.f ? -4.f : o);
                gside = ((wide ? gside : FX_STEREO(f0->type) ? f0->side : 0.f) + (FX_STEREO(f1->type) ? f1->side : 0.f)) * t->lg; }
            PROF_LAP(i * 3 + 1);
            o = strip_tick(&strip[i], o);                        /* CHANNEL STRIP: EQ, then COMP (the SIDECHAIN ducks after it) */
            Stut *su = &stu[i];
            stut_tick(su, &stp[i], &o, 1, sr);                   /* always: it also records */
            if (su->fire) {                                       /* NOTE REPEAT: strike the engine again (sounds from the next sample) */
                int f = su->fire; su->fire = 0;
                if (!tr[i].mute && !cap_bars && !(f == 2 && tr[i].trig_clk >= fclk - (long)gsince - 1)) { hits |= 1u << i; efs_trigger(i, st_nr_vel(su, &stp[i])); }
            }
            if (bad(o) || o > 64.f || o < -64.f) { heal_track(i); stut_clear(su); o = 0.f; }
            o = rpt_tick(i, o, tr[i].mute);
            {   /* SIDECHAIN: another track's level ducks this one (instant attack, 150 ms release, ~5 ms smoothing);
                   TIME: shorter or longer than the source (Lef 22 nov); FILT.S: a LP / HP on what the detector hears (Lef 19 nov) */
                int sc = (int)(tr[i].p[EFS_SC_SRC] * 9.f); float amt = tr[i].p[EFS_SC_AMT], want = 1.f, tm = tr[i].p[EFS_SC_TIME], fl = tr[i].p[EFS_SC_FILT] - 0.5f;
                if (sc >= 1 && sc <= EFS_TRACKS && sc - 1 != i && amt > 0.f) { Track *q = &tr[sc - 1];
                    /* TIME (Lef 22 nov): middle = FOLLOW; left = after each hit of the source the duck dies away in 1 s .. 1/64 s, shorter than
                       a long source; right = it lets go slower, a release of 150 ms .. 1.5 s */
                    float d = tm * 2.f - 1.f, a;
                    if (d > -0.02f && d < 0.02f) d = 0.f;
                    if (fl > 0.03f || fl < -0.03f) {   /* the detector through its own filter: LP to the left, HP to the right */
                        float x = scraw[sc - 1], f = fl < 0.f ? 100.f * efs_exp2((1.f + fl * 2.f) * 7.6f) : 20.f * efs_exp2(fl * 2.f * 8.f);
                        float c = 1.f - efs_exp(-6.2832f * f * inv_sr); scfz[i] += c * (x - scfz[i]);
                        float y = fl < 0.f ? scfz[i] : x - scfz[i]; a = (y < 0.f ? -y : y) * (fl > 0.f ? 2.f + fl * 12.f : 2.f);   /* HP hears less of a kick: made up, so AMT.S keeps its depth */
                    } else { float x = scraw[sc - 1]; a = (x < 0.f ? -x : x) * 2.f; }
                    float rel = d > 0.f ? efs_exp(-inv_sr / (0.15f * efs_exp2(d * 3.3219f))) : screl;
                    scfe[i] = a > scfe[i] ? a : scfe[i] * rel;
                    float e = scfe[i];
                    if (d < 0.f) {
                        if (q->trig_clk != sclast[i]) { sclast[i] = q->trig_clk; if (!q->mute) scte[i] = 0.f; }
                        e *= efs_exp(-scte[i] / efs_exp2(6.f * d)); if (scte[i] < 9.f) scte[i] += inv_sr;
                    }
                    want = 1.f - amt * (e > 1.f ? 1.f : e);
                }
                scg[i] += 0.005f * (want - scg[i]); }
            float dk = scg[i], post0 = o * lv[i], post = post0 * dk;
            { float a = post < 0.f ? -post : post; if (a > tpk[i]) tpk[i] = a; }
            { float a = post0 < 0.f ? -post0 : post0; scenv[i] = a > scenv[i] ? a : scenv[i] * screl; scraw[i] = post0; }
            float pL = gl[i], pR = gr[i], side = 0.f;
            if (su->act > 0.f && stp[i].pans) {
                float pn = efs_clamp(tr[i].p[EFS_PAN] + su->pan * su->act, 0.f, 1.f) * 0.25f;
                pL = 1.4142f * efs_sin2pi(pn + 0.25f); pR = 1.4142f * efs_sin2pi(pn);
            }
            if (gside != 0.f) { float sd = gside * lv[i] * dk * (1.f - su->act); if (!bad(sd)) side += sd; }   /* GRAIN and SPRING width */
            if (tr[i].engine == NEBULA_ENGINE && tr[i].v.active) {   /* the nebula is stereo too */
                float sd = cet[i].side * tr[i].v.amp * 0.7f * lv[i] * dk * tr[i].lg * (1.f - su->act);
                if (!bad(sd)) side += sd; }
            if (tr[i].engine == GRAIN_ENGINE && tr[i].v.active) {   /* the grains are stereo (SPREAD) */
                float sd = gb[i].side * tr[i].v.amp * 0.8f * lv[i] * dk * tr[i].lg * (1.f - su->act);
                if (!bad(sd)) side += sd; }
            if ((tr[i].engine == CHORD_ENGINE || tr[i].engine == SHARK_ENGINE) && tr[i].v.active) {   /* the chorus is stereo: its side signal joins after the pan */
                float sd = chord[i].side * lv[i] * dk * tr[i].lg * (1.f - su->act);
                if (!bad(sd)) side += sd; }
            {   Strip *s = &strip[i];
                if (s->bm > 0.f) {   /* BASS MONO: below its frequency the pan goes to the middle (gain 1 each side) and the side goes away */
                    float lo = strip_lo(s, post), hi = post - lo;
                    sl += hi * pL + lo * (pL + (1.f - pL) * s->bm); sr2 += hi * pR + lo * (pR + (1.f - pR) * s->bm);
                    side -= s->bm * strip_slo(s, side);
                } else { sl += post * pL; sr2 += post * pR; }
                sl += side; sr2 -= side; }
            ina += (pa[i] ? o : post) * sa[i];
            inb += (pb[i] ? o : post) * sb[i];
            PROF_LAP(i * 3 + 2);
        }
        if (prof_on) prof_pt = prof_rd();
        float l, r, al, ar, bl, br;
        /* HEADROOM (Lef 14 nov): the sum of the tracks and the sends 6 dB down before the master FX and the compressor,
           won back at the very end, so COMP and SAT do not saturate at once */
        master_tick(sum_amp(HR * sl, 0) + dn, sum_amp(HR * sr2, 1) + dn, &l, &r);
        PROF_LAP(24);
        send_tick(&snd[0], HR * ina, sr, &al, &ar);
        send_tick(&snd[1], HR * inb, sr, &bl, &br);
        PROF_LAP(25);
        l += al + bl; r += ar + br;
        {   float x2[2] = { l, r }; Stut *sm = &stu[EFS_TRACKS];
            stut_tick(sm, &stp[EFS_TRACKS], x2, 2, sr);
            if (sm->act > 0.f && stp[EFS_TRACKS].pans) { float b = sm->pan * sm->act; x2[0] *= 1.f - (b > 0.f ? b : 0.f); x2[1] *= 1.f + (b < 0.f ? b : 0.f); }
            if (bad(x2[0]) || bad(x2[1])) { stut_clear(sm); } else { l = x2[0]; r = x2[1]; } }
        comp_tick(&comp, &l, &r);
        PROF_LAP(26);
        if (bad(l) || bad(r)) { heal_bus(); l = r = 0.f; }
        vgain += gk * (gtarget - vgain);
        { float a = l * vgain * (1.f / HR), b = r * vgain * (1.f / HR); a = a < 0.f ? -a : a; b = b < 0.f ? -b : b; if (a > opk) opk = a; if (b > opk) opk = b; }
        out_l[n] = out_ceil(l * vgain * (1.f / HR));
        sm_mtap[n] = 0.5f * (out_l[n] + out_ceil(r * vgain * (1.f / HR)));
        out_r[n] = out_ceil(r * vgain * (1.f / HR));
    }
    if (prof_on) { prof_acc[27] += prof_rd() - prof_t0; prof_blk++; }
    for (int i = 0; i < EFS_TRACKS; i++)                                     /* modulated params back to their own value (unless a lane set a new one) */
        for (int k = 0; k < 8; k++) if (tr[i].mon[k]) { int d = tr[i].mdst[k]; if (tr[i].p[d] == tr[i].mmod[k]) tr[i].p[d] = tr[i].msv[k]; tr[i].mon[k] = 0; }
}

void efs_set_chord(int t, int i, float a, float b) {
    if (t >= 0 && t < EFS_TRACKS && i >= 0 && i < 64) { chord[t].iv1[i] = a == a ? efs_clamp(a, -24.f, 24.f) : 4.f; chord[t].iv2[i] = b == b ? efs_clamp(b, -24.f, 24.f) : 7.f; }
}
void efs_master_len(int steps) { mlen = steps < 0 ? 0 : (steps > 1024 ? 1024 : steps); }
void efs_cap(int bars) {
    if (bars != 0 && bars != 1 && bars != 2 && bars != 4 && bars != 8) return;
    if (!playing) { cap_bars = 0; cap_want = -1; return; }
    cap_want = bars; cap_apply();
}
int efs_fx_now(int t) { if (t < 0 || t >= EFS_TRACKS) return 0; return fx[t][0].type * 64 + fx[t][1].type; }   /* the slot types sounding now (TYPE.1 / TYPE.2 can differ from the knobs) */
int efs_hits(void) { int h = (int)hits; hits = 0; return h; }
void efs_stutter(int t, int on) { if (t >= 0 && t < EFS_TRACKS) { if (stu[t].state == ST_OFF) stu[t].nr = 0; stu[t].held = on != 0; if (on) { stu[t].left = 0; stu[t].tail = 0.f; } stut_set(&stu[t], on || stu[t].auto16 > 0); } }
void efs_repeat(int pad) {
    Stut *s = &stu[EFS_TRACKS];
    if (pad < 0 || pad > 7) { s->rp = 0; stut_set(s, 0); return; }
    if (s->state == ST_ON && s->rev_pad != (pad == 7)) { s->state = ST_OFF; s->act = 0.f; }   /* switch between forward and reverse */
    s->len16 = REP16[pad]; s->rev_pad = pad == 7; s->rp = 1;
    stut_set(s, 1);
}

/* RPT: loop the last `steps` 16ths of track t at once (0 = off); a new length keeps the same end */
void efs_rpt(int t, int steps) {
    if (t < 0 || t >= EFS_TRACKS) return;
    if (steps <= 0) { rpt_want[t] = 0; return; }
    int n = (int)(cap_step * (double)steps);
    if (n > RPT_BUF - 2 * RPT_XF) n = RPT_BUF - 2 * RPT_XF;
    if (n < 2 * RPT_XF) n = 2 * RPT_XF;
    if (!rpt_want[t] && rpt_act[t] <= 0.f) rpt_end[t] = rpt_w[t];
    rpt_len[t] = n; rpt_pos[t] = 0; rpt_want[t] = 1;
}

void efs_sweep_restart(void) { for (int i = 0; i <= EFS_TRACKS; i++) if (stu[i].rp) stu[i].swel = 0; }

void efs_repeat_track(int t, int pad) {
    if (t < 0 || t >= EFS_TRACKS) return;
    Stut *s = &stu[t];
    if (pad < 0 || pad > 7) { tr[t].rep = 0; s->held = 0; s->rev_pad = 0; s->rp = 0; stut_set(s, s->auto16 > 0); return; }
    if (s->state == ST_ON && s->rev_pad != (pad == 7)) { s->state = ST_OFF; s->act = 0.f; }
    if (s->state != ST_OFF && s->nr != (pad != 7)) { s->state = ST_OFF; s->act = 0.f; }   /* switch between NOTE REPEAT and the audio REV */
    tr[t].rep = pad + 1; s->len16 = REP16[pad]; s->rev_pad = pad == 7; s->held = 1; s->rp = 1;
    s->nr = pad != 7;                        /* pads 1-7: NOTE REPEAT; pad 8 REV stays the audio played backwards (Lef 15 nov) */
    stut_set(s, 1);
}

float *efs_out_l(void) { return out_l; }
float *efs_out_r(void) { return out_r; }

void efs_set_param(int t, int p, float v) {
    if (t < 0 || t >= EFS_TRACKS || p < 0 || p >= EFS_PARAM_COUNT) return;
    v = v == v ? efs_clamp(v, 0.f, 1.f) : 0.f;
    int pos = tr[t].pos;
    lanes_set(&lk[t], tr[t].p, p, v, pos >= 0 && pos < EFS_MAX_STEPS ? pos : -1);
}
void efs_lock_lane(int t, int k, int p) {
    if (t >= 0 && t < EFS_TRACKS) lanes_lane(&lk[t], tr[t].p, EFS_PARAM_COUNT, k, p);
}
void efs_lock_step(int t, int k, int s, float v) {
    if (t < 0 || t >= EFS_TRACKS || k < 0 || k >= LK_LANES || s < 0 || s >= EFS_MAX_STEPS) return;
    lk[t].v[k][s] = v == v && v >= 0.f ? efs_clamp(v, 0.f, 1.f) : -1.f;
}
void efs_glock_len(int steps) { gl_len = steps < 1 ? 1 : (steps > GL_STEPS ? GL_STEPS : steps); }
void efs_glock_lane(int k, int p) { lanes_lane(&lk[EFS_TRACKS], g, EFS_G_COUNT, k, p); }
void efs_glock_step(int k, int s, float v) {
    if (k < 0 || k >= LK_LANES || s < 0 || s >= GL_STEPS) return;
    lk[EFS_TRACKS].v[k][s] = v == v && v >= 0.f ? efs_clamp(v, 0.f, 1.f) : -1.f;
}
void efs_set_global(int p, float v) {
    if (p < 0 || p >= EFS_G_COUNT) return;
    v = v == v ? efs_clamp(v, 0.f, 1.f) : 0.f;
    lanes_set(&lk[EFS_TRACKS], g, p, v, playing && gpos >= 0 ? gpos % gl_len : -1);
}
void efs_set_mdest(int t, int src, int param) {
    if (t < 0 || t >= EFS_TRACKS || src < 0 || src >= 8) return;
    Track *x = &tr[t];
    if (x->mon[src]) { int d = x->mdst[src]; if (x->p[d] == x->mmod[src]) x->p[d] = x->msv[src]; x->mon[src] = 0; }
    x->mdst[src] = param == EFS_MD_TUNE || param == EFS_MD_REC || (param >= 8 && param < EFS_PARAM_COUNT) ? param : -1;
}
void efs_set_route(int t, int macro, int mask) {
    if (t >= 0 && t < EFS_TRACKS && macro >= 0 && macro < 8) tr[t].route[macro] = (uint8_t)(mask & 0x3f);
}
void efs_reseed(int t, int w) {
    if (t < 0 || t >= EFS_TRACKS || w < 0 || w > 1) return;
    for (int i = 0; i < 16; i++) tr[t].rnd[w].ring[i] = rndpm(&tr[t].rng);
}
void efs_set_acid(int t, uint32_t s0, uint32_t s1, uint32_t s2, uint32_t s3, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) {
    if (t < 0 || t >= EFS_TRACKS) return; Track *u = &tr[t]; u->sl[0] = s0; u->sl[1] = s1; u->sl[2] = s2; u->sl[3] = s3; u->ac[0] = a0; u->ac[1] = a1; u->ac[2] = a2; u->ac[3] = a3;
}
void efs_set_mute(int t, int mute) {
    if (t < 0 || t >= EFS_TRACKS) return;
    if (mute && !tr[t].mute) tr[t].v.drop = 1;
    tr[t].mute = mute != 0;
}

static float ui_bpm = 120.f;                 /* the tempo set from the UI, used when no MIDI clock runs */
static int clk_active(void);
void efs_set_bpm(float b)    { ui_bpm = b == b ? efs_clamp(b, 20.f, 300.f) : 120.f; if (!clk_active()) bpm = ui_bpm; }
void efs_set_volume(float v) { volume = v == v ? efs_clamp(v, 0.f, 1.f) : 0.8f; }
static void play_set(int on);
static void clk_play(int on);
void efs_play(int on) { if (clk_active()) clk_play(on); else play_set(on); }   /* with a MIDI clock: PLAY locks to its ticks */
static void play_set(int on) {
    if (on && !playing) {
        oto = oto0; oto_pend = 0;   /* OTOMAT: every start from the field as it was set */
        gcount = 1.0; gpos = -1; cap_head = cap_count = 0; cap_bars = 0; cap_want = -1; cap_rec0 = 0.0;   /* a new start, a new record */
        for (int i = 0; i < EFS_TRACKS; i++) { tr[i].count = 1.0; tr[i].pos = -1; tr[i].ppos = -1; tr[i].loops = 0; tr[i].cpre = 0; tr[i].cdi = efs_cdiv_index(tr[i].p[EFS_CDIV]); }
    }
    if (!on) { gpos = -1; for (int i = 0; i < EFS_TRACKS; i++) { tr[i].pos = -1; rpt_want[i] = 0;
        if (stu[i].auto16 > 0) { stu[i].auto16 = 0; if (!stu[i].held) stut_set(&stu[i], 0); } } }
    if (!on) for (int i = 0; i < EFS_TRACKS; i++) { tr[i].v.drop = 1; tr[i].rat_n = 0; tr[i].arp_on = 0; }
    playing = on != 0; st_playing = playing;
    if (!playing) for (int i = 0; i <= EFS_TRACKS; i++) if (stu[i].relq) { stu[i].relq = 0; if (!stu[i].want && stu[i].state == ST_ON) stu[i].state = ST_RELEASE; }
}
void efs_set_steps(int t, uint32_t w0, uint32_t w1, uint32_t w2, uint32_t w3) { if (t >= 0 && t < EFS_TRACKS) { tr[t].st[0] = w0; tr[t].st[1] = w1; tr[t].st[2] = w2; tr[t].st[3] = w3; } }
void efs_micro_clear(int t) { if (t >= 0 && t < EFS_TRACKS) { for (int i = 0; i < EFS_MAX_STEPS; i++) { tr[t].mo[i] = 0; tr[t].sv[i] = 0; } } }
void efs_micro_set(int t, int s, int off, int vel) { if (t >= 0 && t < EFS_TRACKS && s >= 0 && s < EFS_MAX_STEPS) { tr[t].mo[s] = (signed char)(off < 0 ? 0 : off > 99 ? 99 : off); tr[t].sv[s] = (unsigned char)(vel < 0 ? 0 : vel > 127 ? 127 : vel); } }
/* TURING+ (Lef 17 dec): a pad press plays the track now, with the pressure of the pad, and writes the hit into the loop where it was played:
   the step that just began plus how far into it (hundredths of a step); q 0..1 pulls it toward the nearest step (0 = as played, 1 = on the grid).
   The app reads what was written with efs_live_get and puts it into its own pattern. */
void efs_live_hit(int t, float vel, float q) {
    if (t < 0 || t >= EFS_TRACKS) return;
    Track *x = &tr[t];
    int v = (int)(vel * 127.f + 0.5f); if (v < 1) v = 1; if (v > 127) v = 127;
    if (!playing) { int keep = x->rd; x->rd = 0; unsigned char sk = x->sv[0]; x->sv[0] = (unsigned char)v; seq_hit(x, t, 1, 0, 1); x->sv[0] = sk; x->rd = keep; return; }   /* stopped: it only sounds */
    double dur = x->sdur > 1.0 ? x->sdur : g_step_s, f = 1.0 - x->count / dur;
    if (f < 0.0) f = 0.0; if (f > 0.999) f = 0.999;
    if (q < 0.f) q = 0.f; if (q > 1.f) q = 1.f;
    double fq = f < 0.5 ? f * (1.0 - q) : 1.0 - (1.0 - f) * (1.0 - q);
    int s = x->pos, o = (int)(fq * 100.0 + 0.5);
    if (o >= 100) { o = 0; s = (s + 1) % x->len; }
    if (s < 0 || s >= x->len) s = 0;
    x->st[s >> 5] |= 1u << (s & 31); x->gs[s >> 5] &= ~(1u << (s & 31));
    x->mo[s] = (signed char)o; x->sv[s] = (unsigned char)v;
    { int keep = x->rd; x->rd = s; seq_hit(x, t, 1, 0, 1); x->rd = keep; }
    lv_n++; lv_t = t; lv_s = s; lv_o = o; lv_v = v;
}
int efs_live_get(int i) { return i == 0 ? lv_n : i == 1 ? lv_t : i == 2 ? lv_s : i == 3 ? lv_o : lv_v; }
void efs_set_loop_lock(int t, int on) { if (t >= 0 && t < EFS_TRACKS) tr[t].lloop = on ? 1 : 0; }
void efs_set_prio(int t, int s, int r) { if (t >= 0 && t < EFS_TRACKS && s >= 0 && s < EFS_MAX_STEPS) tr[t].prio[s] = (unsigned char)(r < 0 ? 0 : r > 255 ? 255 : r); }
void efs_set_cond(int t, int s, int c) { if (t >= 0 && t < EFS_TRACKS && s >= 0 && s < EFS_MAX_STEPS) tr[t].cond[s] = (unsigned char)(c < 0 || c > 166 ? 0 : c); }
void efs_set_fill(int mask) { for (int i = 0; i < EFS_TRACKS; i++) tr[i].fill = (mask >> i) & 1; }
void efs_set_last(int on) { last_bar = on != 0; }
void efs_set_ghost(int t, uint32_t w0, uint32_t w1, uint32_t w2, uint32_t w3) { if (t >= 0 && t < EFS_TRACKS) { tr[t].gs[0] = w0; tr[t].gs[1] = w1; tr[t].gs[2] = w2; tr[t].gs[3] = w3; } }
void efs_set_length(int t, int len) {
    if (t < 0 || t >= EFS_TRACKS) return;
    Track *x = &tr[t];
    x->len = len < 1 ? 1 : (len > EFS_MAX_STEPS ? EFS_MAX_STEPS : len);
    if (playing && x->pos >= 0) {          /* a new length keeps the track on the shared count: as if every track had started on 1 together */
        double c = CDIV[efs_cdiv_index(x->p[EFS_CDIV])], T = steppos < 0.0 ? 0.0 : steppos;
        if (mlen > 0) T -= (double)((long long)(T / mlen) * mlen);   /* MASTER LENGTH restarts the count */
        double step = (double)sr * 60.0 / ((double)bpm * 4.0);
        long long k = (long long)((T + x->count / step) / c + 0.5);  /* the track step that plays next */
        x->pos = (int)((k - 1) % x->len); if (x->pos < 0) x->pos += x->len;
    } else if (x->pos >= x->len) x->pos = x->len - 1;
}
void efs_set_note(int t, int i, float st) {
    if (t >= 0 && t < EFS_TRACKS && i >= 0 && i < EFS_MAX_STEPS) tr[t].notes[i] = st == st ? efs_clamp(st, -48.f, 48.f) : 0.f;
}
void efs_set_scale_notes(int t, int n) {
    if (t >= 0 && t < EFS_TRACKS) tr[t].nscl = n < 0 ? 0 : (n > EFS_MAX_STEPS ? EFS_MAX_STEPS : n);
}
void efs_scale_note(int t, int i, float st) {
    if (t >= 0 && t < EFS_TRACKS && i >= 0 && i < EFS_MAX_STEPS) tr[t].scl[i] = st == st ? efs_clamp(st, -48.f, 48.f) : 0.f;
}
void efs_set_pitch_length(int t, int len) {
    if (t < 0 || t >= EFS_TRACKS) return;
    tr[t].plen = len < 1 ? 1 : (len > EFS_MAX_STEPS ? EFS_MAX_STEPS : len);
    if (tr[t].ppos >= tr[t].plen) tr[t].ppos %= tr[t].plen;
}
int efs_pitch_pos(int t) { return (t >= 0 && t < EFS_TRACKS) ? tr[t].ppos : -1; }
int efs_track_pos(int t)   { return (t >= 0 && t < EFS_TRACKS) ? tr[t].pos : -1; }
int efs_track_loops(int t) { return (t >= 0 && t < EFS_TRACKS) ? tr[t].loops : 0; }
int efs_global_pos(void)   { return gpos; }
/* samples until the next bar line (the global step 16, 32, ..), -1 when stopped: the module applies a preset it was handed early exactly there (PRESET SWITCH, 1.0.8) */
double efs_bar_eta(void) { if (!playing || gpos < 0) return -1.0; return gcount + (double)(((gpos >> 4) + 1) * 16 - gpos - 1) * ((double)sr * 60.0 / ((double)bpm * 4.0)); }

void efs_euclid(int k, int n, int rot) {
    if (n < 1) n = 1; if (n > 64) n = 64;
    if (k < 0) k = 0; if (k > n) k = n;
    if (rot < 0) rot = 0;
    gen_lo = gen_hi = 0;
    for (int i = 0; i < n; i++)
        if (((i + rot) * k) % n < k) {
            if (i < 32) gen_lo |= 1u << i; else gen_hi |= 1u << (i - 32);
        }
}
uint32_t efs_gen_lo(void) { return gen_lo; }
uint32_t efs_gen_hi(void) { return gen_hi; }

/* ---------- external MIDI clock (24 per beat): the same for the web app (Web MIDI) and the Move ----------
 * START = play from step 1, STOP = stop and back to step 1, CONTINUE = play (STOP already went back to 1).
 * Tempo: the time over the last up to 96 clocks (4 beats), held until the clock really moves (0.15 %),
 * so synced delays and LFOs do not warble. Phase: each clock n (from 0 after START) is 16th n / 6; the
 * sequencer clock (not the tempo) is pulled onto it, a big gap (over half a 16th) jumps at once.
 * Times are in frames of this core (fclk): a message counts at the start of the block after it arrived. */
#define CLK_Q 97
static int    clk_run, clk_start, clk_stop, clk_ticks, clk_qn, clk_qw;
static double clk_last = -1.0, clk_seen = -1e12, clk_period, clk_q[CLK_Q], clk_err;
static float  clk_bpm;
static int clk_active(void) { return (double)fclk - clk_seen < (double)sr * 0.5; }   /* a clock in the last half second */
static int clk_on = 1;
/* follow an incoming MIDI clock or not (off: realtime bytes are ignored, the tempo knob leads) */
void efs_clock_follow(int on) { clk_on = on ? 1 : 0; if (!clk_on) { clk_seen = -1e12; clk_last = -1.0; clk_qn = 0; clk_run = 0; } }
void efs_midi_rt(int status) {
    double now = (double)fclk;
    if (!clk_on) return;
    switch (status & 0xff) {
    case 0xF8:
        if (clk_last >= 0.0 && now - clk_last > (double)sr) clk_qn = 0;             /* a pause: count again */
        clk_q[clk_qw] = now; clk_qw = (clk_qw + 1) % CLK_Q; if (clk_qn < CLK_Q) clk_qn++;
        if (clk_qn >= 7) { int k = clk_qn - 1; double a = clk_q[(clk_qw - 1 + CLK_Q) % CLK_Q], b = clk_q[(clk_qw - 1 - k + 2 * CLK_Q) % CLK_Q];
            if (a > b) clk_period = (a - b) / k; }
        clk_last = now; clk_seen = now;
        if (clk_run) {
            clk_ticks++;
            if (playing && clk_period > 0.0) {
                double step = (double)sr * 60.0 / ((double)bpm * 4.0);
                double err = (clk_ticks - 1) / 6.0 - ((double)gpos + 1.0 - gcount / step);
                if (err > 0.5 || err < -0.5) clk_err = err; else clk_err += 0.15 * (err - clk_err);
            }
        }
        break;
    case 0xFA: case 0xFB: clk_run = 1; clk_ticks = 0; clk_start = 1; clk_seen = now; clk_err = 0.0; break;
    case 0xFC: clk_run = 0; clk_stop = 1; break;
    default: break;
    }
}
static void clk_block(void) {
    if (clk_stop) { clk_stop = 0; play_set(0); }
    if (clk_start) { clk_start = 0; play_set(0); play_set(1); }
    if (!clk_active() || clk_period <= 0.0) { if (bpm != ui_bpm) bpm = ui_bpm; return; }
    float want = (float)(60.0 * (double)sr / (clk_period * 24.0));
    if (clk_bpm <= 0.f || want > clk_bpm * 1.0015f || want < clk_bpm * 0.9985f) clk_bpm = (float)((int)(want * 100.f + 0.5f) / 100.0);
    bpm = efs_clamp(clk_bpm, 20.f, 300.f);
    if (clk_run && playing && clk_err != 0.0) {
        double step = (double)sr * 60.0 / ((double)bpm * 4.0);
        double c = (clk_err > 0.5 || clk_err < -0.5) ? clk_err : clk_err * 0.05, d = c * step;
        gcount -= d; if (gcount < 1.0) gcount = 1.0;
        for (int i = 0; i < EFS_TRACKS; i++) if (tr[i].pos >= 0) { tr[i].count -= d; if (tr[i].count < 1.0) tr[i].count = 1.0; }
        clk_err -= c;
    }
}
/* PLAY / STOP from the UI while a clock ticks (e.g. Move's own set is playing, or the sequencer sent no START):
   EFOS starts at once and stays on the clock's ticks and tempo from there */
static void clk_play(int on) { if (on) { clk_run = 1; clk_ticks = 0; clk_start = 1; clk_err = 0.0; } else { clk_run = 0; clk_stop = 1; } }
int   efs_clock_state(void) { return (clk_active() ? 1 : 0) | (playing ? 2 : 0); }   /* bit 0: a MIDI clock leads, bit 1: playing */
float efs_bpm_now(void) { return bpm; }

/* MENU > VERSION (Lef 20 nov): the cost of one effect in one slot. Runs n samples of noise through a private slot (never the
   playing ones), so the UI process can time it; returns a sum so nothing is optimised away. */
static Fx fxb; static float fxbbuf[FX_BUF]; static Clouds fxbcl; static ClModes fxbmx; static Spring fxbsp; static AwState fxbaw; static Vt fxbvt;
float efs_fx_bench(int type, int n) {
    if (type < 0 || type >= FX_TYPES) return 0.f;
    zero(&fxb, sizeof fxb); zero(fxbbuf, sizeof fxbbuf);
    fxb.buf = fxbbuf; fxb.cl = &fxbcl; fxb.mx = &fxbmx; fxb.sp = &fxbsp; fxb.aw = &fxbaw; fxb.vt = &fxbvt;   /* every pointer a slot has (NEBULA's modes were missing: MENU > VERSION crashed) */ fxb.rng = 0xBE7C4u; fxb.type = type;
    fx_aw_reset(&fxb);
    fxb.a = 0.6f; fxb.b = 0.5f; fxb.c = 0.5f; fxb.d = 1.f; fxb.tex = fxb.pos = fxb.rev = 0.5f; fxb.eqg = 0.5f;
    fx_update(&fxb, sr, 0.125f);
    uint32_t r = 1u; float s = 0.f;
    for (int i = 0; i < n; i++) { r = r * 1664525u + 1013904223u; s += fx_tick(&fxb, ((float)(r >> 9) * (1.f / 4194304.f) - 1.f) * 0.5f); }
    return s;
}

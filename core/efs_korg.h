/* EFOS KORG engines (Lef 9 dec): engine 23 = MS-20 (mono), engine 24 = POLYSIX (poly, 1-6 voices). Own MIT-clean code written from the
 * published structure of the two instruments; no code of any other project is used.
 *
 * MS-20: two VCOs (VCO1 saw / triangle / pulse / noise, VCO2 saw / square / pulse / ring modulation with VCO1), a white noise source,
 * a mixer, then the two Korg-35 filters in the MS-20's order: HPF then LPF. Each is the two-pole Sallen-Key response
 * H(s) = 1 / (s^2 + (2 - K) s + 1) (HP: s^2 / ...), K = 0 .. 2 the peak, self-oscillating at K = 2. It runs as a trapezoidal (TPT)
 * integrator pair; the K term sits in the feedback path through a soft clipper (the diodes of the real circuit), so a high peak limits and
 * screams instead of growing. Two envelopes: EG1 = DELAY ATTACK (SUSTAIN on / off) RELEASE for the filters and the pitch, EG2 = HOLD ATTACK
 * DECAY SUSTAIN RELEASE for the VCA, and the MG (triangle, saw, square, random) on pitch, filter and pulse width.
 *
 * POLYSIX: per voice a DCO (saw, pulse or PWM) with a sub oscillator, a 4-position high-pass, a 4-pole CEM3320-style OTA low-pass (tanh
 * between the stages, self-oscillating), one ADSR for the filter and the VCA (or a plain gate), one LFO with delay (DCO, VCF, PWM), and
 * the ensemble: a BBD chorus with the three taps 120 degrees apart (ENSEMBLE) or two taps (CHORUS 1 / 2). 1 to 6 voices; with the ARP the
 * voices are the pool the arp notes rotate through. Included once by efs_core.c after efs_s101.h (sh_blep, sh_pulse, s1_coef). */
#ifndef EFS_KORG_H
#define EFS_KORG_H

#define MS20_ENGINE 23
#define KP6_ENGINE 24

/* ---- the arpeggiator shared by both (as the SID / 101): a note list over the chord for VOICE and OCT ---- */
typedef struct { int arp, arate, aoct, voicing, apos, adir, an, an_n, hold; float acnt, alen, aiv[2], arpst[24]; uint32_t rng; } KArp;

static inline float ka_rnd(uint32_t *s) { uint32_t x = *s ? *s : 0x4B52u; x ^= x << 13; x ^= x >> 17; x ^= x << 5; *s = x; return (float)(x >> 8) * (1.f / 16777216.f); }

static void ka_notes(KArp *s) {
    float b0[3]; int n = 0; float a = s->aiv[0], b = s->aiv[1];
    switch (s->voicing) {
    case 0:  b0[n++] = 0.f; break;
    case 2:  b0[n++] = 0.f; b0[n++] = b; b0[n++] = a + 12.f; break;
    case 3:  b0[n++] = -12.f; b0[n++] = b; b0[n++] = a + 12.f; break;
    default: b0[n++] = 0.f; b0[n++] = a; b0[n++] = b; break;
    }
    int o = s->aoct, no = (o < 0 ? -o : o) + 1, k = 0;
    for (int j = 0; j < no && k < 24; j++) for (int i = 0; i < n && k < 24; i++) s->arpst[k++] = b0[i] + 12.f * (float)(o < 0 ? -j : j);
    if (o < 0) for (int i = 0; i < k / 2; i++) { float x = s->arpst[i]; s->arpst[i] = s->arpst[k - 1 - i]; s->arpst[k - 1 - i] = x; }
    s->an_n = k;
}

static void ka_set(KArp *s, const float *p, int iARP, int iRATE, int iOCT, int iHOLD, const float *cv, float step, float rate) {
    int ar = (int)(p[iARP] * 5.f); s->arp = ar < 0 ? 0 : ar > 4 ? 4 : ar;
    int rt = (int)(p[iRATE] * 4.f); s->arate = rt < 0 ? 0 : rt > 3 ? 3 : rt;
    int o = (int)(p[iOCT] * 7.f) - 3; o = o < -3 ? -3 : o > 3 ? 3 : o;
    int vc = (int)(cv[0] * 4.f); vc = vc < 0 ? 0 : vc > 3 ? 3 : vc;
    if (o != s->aoct || vc != s->voicing) { s->aoct = o; s->voicing = vc; ka_notes(s); }
    s->hold = p[iHOLD] >= 0.5f;
    s->alen = s->arate == 3 ? rate / 50.f : step * (s->arate == 0 ? 1.f : s->arate == 1 ? 0.5f : 0.25f);
}

static void ka_start(KArp *s, const float *iv1, const float *iv2, int ps) {
    if (ps < 0) ps = 0; if (ps > 63) ps = 63;
    s->aiv[0] = iv1[ps]; s->aiv[1] = iv2[ps];
    if (s->aiv[0] == 0.f && s->aiv[1] == 0.f) { s->aiv[0] = 4.f; s->aiv[1] = 7.f; }
    ka_notes(s);
    s->apos = 0; s->adir = 1; s->acnt = 0.f;
    if (s->arp == 2 && s->an_n > 0) s->apos = s->an_n - 1;
}

/* one sample: returns 1 when a new arp step begins, with the note's offset in semitones in *semi */
static inline int ka_tick(KArp *s, float *semi) {
    if (!s->arp || s->an_n <= 0) { *semi = 0.f; return 0; }
    int fire = 0;
    s->acnt -= 1.f;
    if (s->acnt <= 0.f) {
        s->acnt += s->alen > 1.f ? s->alen : 1.f; fire = 1;
        int n = s->an_n;
        if (s->arp == 1) s->an = s->apos++ % n;
        else if (s->arp == 2) { s->an = s->apos; s->apos = s->apos > 0 ? s->apos - 1 : n - 1; }
        else if (s->arp == 3) { s->an = s->apos; if (n > 1) { if (s->apos + s->adir >= n || s->apos + s->adir < 0) s->adir = -s->adir; s->apos += s->adir; } }
        else s->an = (int)(ka_rnd(&s->rng) * (float)n) % n;
        if (s->apos >= n) s->apos %= n;
    }
    *semi = s->arpst[s->an < s->an_n ? s->an : 0];
    return fire;
}

/* ---- the Korg-35 two-pole (Sallen-Key) filter: TPT, K = 0 .. 2, the resonance feedback through a soft clipper ---- */
typedef struct { float s1, s2; } K35;
static inline float k35_tick(K35 *f, float x, float g, float K, int hp) {
    float damp = 2.f * f->s1 - K * 2.f * efs_tanh(f->s1 * 0.5f);              /* = (2 - K) s1 while small; the diodes limit the peak */
    float h = (x - damp - g * f->s1 - f->s2) / (1.f + (2.f - K) * g + g * g);
    float b = g * h + f->s1; f->s1 = g * h + b;
    float l = g * b + f->s2; f->s2 = g * b + l;
    float y = hp ? h : l;
    if (!(y == y) || y > 50.f || y < -50.f) { f->s1 = f->s2 = 0.f; y = 0.f; }   /* live-safe */
    return y;
}

/* ================= MS-20 ================= */
enum { M2_V1W, M2_V1O, M2_V2W, M2_V2O, M2_V2T, M2_M1, M2_M2, M2_MN, M2_PW, M2_PWM, M2_HPC, M2_HPK, M2_FEG, M2_KEYF, M2_PEG,
       M2_E1D, M2_E1A, M2_E1S, M2_E1R, M2_HLD, M2_SUS, M2_REL, M2_MGW, M2_MGR, M2_MGP, M2_MGF, M2_ARP, M2_RATE, M2_OCT, M2_AHLD, M2_N };

typedef struct {
    KArp a;
    float ph1, ph2, fhz;
    float q[M2_N]; float cut, res, atk, dec;
    int st1, st2; float e1, e2, dly_n, gate1, gate2;
    float c1a, c1r, c2a, c2d, c2r;
    float lph, lhold, lrate; int lwv;
    float g1, g2; int gcnt;
    K35 hp, lp;
    uint32_t rng;
} Ms20;
static Ms20 ms20[EFS_TRACKS];

/* the gate is at least as long as the DECAY (8 s x knob cubed, like the other synths); the knob fully open = a drone (gate stays open) */
static inline float kgate(float step, float dec, float rate) { if (dec > 0.996f) return -1.f; float d = (0.01f + 8.f * dec * dec * dec) * rate, g = step * 0.9f; return d > g ? d : g; }

static void ms20_drop(Ms20 *s) { s->gate1 = s->gate2 = 0.f; if (s->st1) s->st1 = 4; if (s->st2) s->st2 = 3; }   /* mute / stop: the held note lets go */

static void ms20_reset(Ms20 *s) {
    uint32_t r = s->rng; char *c = (char *)s; for (unsigned i = 0; i < sizeof(Ms20); i++) c[i] = 0;
    s->rng = r ? r : 0x20u; s->a.rng = s->rng ^ 0xA5u; s->a.adir = 1; s->fhz = 110.f; s->g1 = s->g2 = 0.1f;
}

static void ms20_update(Ms20 *s, const float *m, const float *p, float f, float step, float rate) {
    for (int i = 0; i < M2_N; i++) s->q[i] = p[EFS_M2_BASE + i];
    s->cut = m[EFS_FILT]; s->res = m[EFS_SHAPE]; s->atk = p[EFS_ATTACK]; s->dec = m[EFS_DECAY];
    s->c1a = 1.f - efs_exp(-1.609f / ((0.002f + 6.f * s->q[M2_E1A] * s->q[M2_E1A] * s->q[M2_E1A]) * rate));
    s->c1r = s1_coef(0.01f + 8.f * s->q[M2_E1R] * s->q[M2_E1R] * s->q[M2_E1R], rate);
    s->c2a = 1.f - efs_exp(-1.609f / ((0.001f + 4.f * s->atk * s->atk) * rate));
    s->c2d = s1_coef(0.01f + 8.f * s->dec * s->dec * s->dec, rate);
    s->c2r = s1_coef(0.01f + 8.f * s->q[M2_REL] * s->q[M2_REL] * s->q[M2_REL], rate);
    s->lrate = 0.15f * efs_exp2(s->q[M2_MGR] * 7.6f);
    int w = (int)(s->q[M2_MGW] * 4.f); s->lwv = w < 0 ? 0 : w > 3 ? 3 : w;
    ka_set(&s->a, p, EFS_M2_BASE + M2_ARP, EFS_M2_BASE + M2_RATE, EFS_M2_BASE + M2_OCT, EFS_M2_BASE + M2_AHLD, &p[EFS_CVOICE], step, rate);
    s->fhz = f;
}

static void ms20_trigger(Ms20 *s, float f, const float *iv1, const float *iv2, int ps, float step, float rate) {
    ka_start(&s->a, iv1, iv2, ps);
    s->fhz = f;
    float h = s->q[M2_HLD]; float hold = 12.f * h * h * h * rate;
    float kg = kgate(step, s->dec, rate);
    s->gate2 = s->a.hold || kg < 0.f ? -1.f : kg + hold;
    s->gate1 = s->gate2;
    s->st1 = 1; s->dly_n = 10.f * s->q[M2_E1D] * s->q[M2_E1D] * s->q[M2_E1D] * rate;   /* EG1: delay first */
    s->st2 = 1;
}

static inline float ms20_tick(Ms20 *s, float rate, int *alive) {
    /* EG1: DELAY ATTACK (SUSTAIN) RELEASE */
    if (s->gate1 > 0.f) { s->gate1 -= 1.f; if (s->gate1 <= 0.f && s->st1) s->st1 = 4; }
    if (s->st1 == 1) { s->dly_n -= 1.f; if (s->dly_n <= 0.f) s->st1 = 2; }
    else if (s->st1 == 2) { s->e1 += (1.25f - s->e1) * s->c1a; if (s->e1 >= 1.f) { s->e1 = 1.f; s->st1 = s->q[M2_E1S] >= 0.5f ? 3 : 4; } }
    else if (s->st1 == 4) { s->e1 -= s->e1 * s->c1r; if (s->e1 < 1e-4f) { s->e1 = 0.f; s->st1 = 0; } }
    /* EG2: HOLD ATTACK DECAY SUSTAIN RELEASE (the hold lengthens the gate) */
    if (s->gate2 > 0.f) { s->gate2 -= 1.f; if (s->gate2 <= 0.f && s->st2) s->st2 = 3; }
    if (s->st2 == 1) { s->e2 += (1.25f - s->e2) * s->c2a; if (s->e2 >= 1.f) { s->e2 = 1.f; s->st2 = 2; } }
    else if (s->st2 == 2) s->e2 += (s->q[M2_SUS] - s->e2) * s->c2d;
    else if (s->st2 == 3) { s->e2 -= s->e2 * s->c2r; if (s->e2 < 1e-4f) { s->e2 = 0.f; s->st2 = 0; } }
    /* ARP */
    float f = s->fhz, semi = 0.f;
    if (ka_tick(&s->a, &semi)) { if (s->a.hold && s->st2) { s->st2 = 1; s->st1 = 2; } }
    f *= efs_exp2(semi / 12.f);
    /* MG */
    s->lph += s->lrate / rate; float lv;
    if (s->lph >= 1.f) { s->lph -= 1.f; s->lhold = ka_rnd(&s->rng) * 2.f - 1.f; }
    lv = s->lwv == 0 ? (s->lph < 0.5f ? s->lph * 4.f - 1.f : 3.f - s->lph * 4.f) : s->lwv == 1 ? s->lph * 2.f - 1.f : s->lwv == 2 ? (s->lph < 0.5f ? 1.f : -1.f) : s->lhold;
    /* the two VCOs */
    float pe = (s->q[M2_PEG] - 0.5f) * 2.f, pm = s->q[M2_MGP];
    float mod = lv * pm * pm * 2.f + s->e1 * pe * 24.f;                                   /* semitones: MG, and EG1 up to 2 octaves */
    int o1 = (int)(s->q[M2_V1O] * 4.f), o2 = (int)(s->q[M2_V2O] * 4.f); o1 = o1 < 0 ? 0 : o1 > 3 ? 3 : o1; o2 = o2 < 0 ? 0 : o2 > 3 ? 3 : o2;
    float f1 = f * efs_exp2(((float)(o1 - 2) * 12.f + mod) / 12.f);
    float f2 = f * efs_exp2(((float)(o2 - 2) * 12.f + (s->q[M2_V2T] - 0.5f) * 24.f + mod) / 12.f);
    if (f1 > rate * 0.45f) f1 = rate * 0.45f; if (f2 > rate * 0.45f) f2 = rate * 0.45f;
    float d1 = f1 / rate, d2 = f2 / rate;
    s->ph1 += d1; if (s->ph1 >= 1.f) s->ph1 -= 1.f;
    s->ph2 += d2; if (s->ph2 >= 1.f) s->ph2 -= 1.f;
    float pw = efs_clamp(0.05f + s->q[M2_PW] * 0.9f + lv * s->q[M2_PWM] * 0.4f, 0.05f, 0.95f);
    int w1 = (int)(s->q[M2_V1W] * 4.f), w2 = (int)(s->q[M2_V2W] * 4.f); w1 = w1 < 0 ? 0 : w1 > 3 ? 3 : w1; w2 = w2 < 0 ? 0 : w2 > 3 ? 3 : w2;
    float v1 = w1 == 0 ? 2.f * s->ph1 - 1.f - sh_blep(s->ph1, d1)
             : w1 == 1 ? (s->ph1 < 0.5f ? s->ph1 * 4.f - 1.f : 3.f - s->ph1 * 4.f)
             : w1 == 2 ? sh_pulse(s->ph1, d1, pw) : (ka_rnd(&s->rng) * 2.f - 1.f);
    float sq2 = sh_pulse(s->ph2, d2, 0.5f);
    float v2 = w2 == 0 ? 2.f * s->ph2 - 1.f - sh_blep(s->ph2, d2) : w2 == 1 ? sq2 : w2 == 2 ? sh_pulse(s->ph2, d2, pw) : v1 * sq2 * 1.4f;   /* RING: VCO1 x VCO2 */
    float x = (v1 * s->q[M2_M1] + v2 * s->q[M2_M2] + (ka_rnd(&s->rng) * 2.f - 1.f) * s->q[M2_MN]) * 0.5f;
    /* HPF then LPF; the cutoffs from the knobs, EG1, the MG and the key */
    if ((s->gcnt++ & 7) == 0) {
        float fe = (s->q[M2_FEG] - 0.5f) * 2.f, kf = s->q[M2_KEYF] * efs_log2(f * (1.f / 130.81f));
        float oc = s->cut * 10.3f + fe * s->e1 * 7.f + lv * s->q[M2_MGF] * 3.f + kf;
        float hz = 20.f * efs_exp2(oc); if (hz > rate * 0.32f) hz = rate * 0.32f; if (hz < 20.f) hz = 20.f;
        s->g2 = efs_tanpi(hz / rate);
        float oh = s->q[M2_HPC] * 9.5f + kf * 0.5f;
        float hh = 20.f * efs_exp2(oh); if (hh > rate * 0.32f) hh = rate * 0.32f; if (hh < 20.f) hh = 20.f;
        s->g1 = efs_tanpi(hh / rate);
    }
    float xin = efs_tanh(x * 1.5f + (ka_rnd(&s->rng) - 0.5f) * 2e-4f);
    float yh = xin;
    if (s->q[M2_HPC] > 0.004f) yh = k35_tick(&s->hp, xin, s->g1, s->q[M2_HPK] * 1.99f, 1); else s->hp.s1 = s->hp.s2 = 0.f;
    float y = k35_tick(&s->lp, yh, s->g2, s->res * 2.05f, 0);
    *alive = s->st2 != 0 || s->e2 > 1e-4f;
    return y * s->e2 * 1.5f;
}

/* ================= POLYSIX ================= */
enum { K6_WAVE, K6_PW, K6_PWM, K6_OCT, K6_SUB, K6_DETN, K6_VOICE, K6_HPF, K6_FENV, K6_KEYF, K6_SUS, K6_REL, K6_VCA,
       K6_LRT, K6_LDLY, K6_LDCO, K6_LVCF, K6_ENS, K6_ENSM, K6_ARP, K6_RATE, K6_AOCT, K6_AHLD, K6_N };
#define K6_V 6
#define K6_BBD 1024                                         /* the BBD delay line, power of two */

typedef struct { float ph, sph, fhz, det, env, z[4], y4, hz1, G; int stage; float gate; int on; } K6Voice;
typedef struct {
    KArp a; K6Voice v[K6_V];
    float q[K6_N]; float cut, res, atk, dec; float ca, cd, cr, sus;
    int nv, nextv; float basef;
    float lph, ldel, lrate;
    int gcnt; float rt;
    float buf[K6_BBD]; int bw; float lp1, lp2, lfo1, lfo2;
    uint32_t rng;
} Kp6;
static Kp6 kp6[EFS_TRACKS];

static void kp6_reset(Kp6 *s) {
    uint32_t r = s->rng; char *c = (char *)s; for (unsigned i = 0; i < sizeof(Kp6); i++) c[i] = 0;
    s->rng = r ? r : 0x66u; s->a.rng = s->rng ^ 0x5Au; s->a.adir = 1; s->nv = 1;
    for (int i = 0; i < K6_V; i++) { s->v[i].fhz = 110.f; s->v[i].det = ka_rnd(&s->rng) * 2.f - 1.f; s->v[i].G = 0.2f; }
}

static void kp6_update(Kp6 *s, const float *m, const float *p, float f, float step, float rate) {
    for (int i = 0; i < K6_N; i++) s->q[i] = p[EFS_K6_BASE + i];
    s->cut = m[EFS_FILT]; s->res = m[EFS_SHAPE]; s->atk = p[EFS_ATTACK]; s->dec = m[EFS_DECAY]; s->sus = s->q[K6_SUS];
    s->ca = 1.f - efs_exp(-1.609f / ((0.001f + 4.f * s->atk * s->atk) * rate));
    s->cd = s1_coef(0.01f + 8.f * s->dec * s->dec * s->dec, rate);
    s->cr = s1_coef(0.01f + 8.f * s->q[K6_REL] * s->q[K6_REL] * s->q[K6_REL], rate);
    int n = (int)(s->q[K6_VOICE] * 6.f) + 1; s->nv = n < 1 ? 1 : n > K6_V ? K6_V : n;
    s->lrate = 0.1f * efs_exp2(s->q[K6_LRT] * 8.2f);
    ka_set(&s->a, p, EFS_K6_BASE + K6_ARP, EFS_K6_BASE + K6_RATE, EFS_K6_BASE + K6_AOCT, EFS_K6_BASE + K6_AHLD, &p[EFS_CVOICE], step, rate);
    s->basef = f; s->rt = rate;
}

static void kp6_drop(Kp6 *s) { for (int i = 0; i < K6_V; i++) { s->v[i].gate = 0.f; if (s->v[i].on && s->v[i].stage) s->v[i].stage = 3; } }

static void kp6_voice_on(Kp6 *s, int i, float fhz, float gate) {
    K6Voice *v = &s->v[i]; v->fhz = fhz; v->stage = 1; v->on = 1; v->gate = gate;     /* the envelope goes on from where it is: no click */
}

static void kp6_trigger(Kp6 *s, float f, const float *iv1, const float *iv2, int ps, float step) {
    ka_start(&s->a, iv1, iv2, ps);
    s->ldel = 0.f;                                          /* the LFO delay restarts with the key */
    float gate = s->a.hold ? -1.f : kgate(step, s->dec, s->rt);
    if (s->a.arp) return;                                   /* the arp starts the voices itself */
    float a = s->a.aiv[0], b = s->a.aiv[1];
    float off[6] = { 0.f, a, b, 12.f, a + 12.f, b + 12.f };
    for (int i = 0; i < K6_V; i++) { if (i < s->nv) kp6_voice_on(s, i, f * efs_exp2(off[i] / 12.f), gate); else if (s->v[i].on && s->v[i].stage != 3) s->v[i].stage = 3; }
}

static inline float kp6_tick(Kp6 *s, float rate, int *alive, float f0) {
    float semi = 0.f;
    if (ka_tick(&s->a, &semi)) {                            /* the next arp note on the next voice of the pool */
        int i = s->nextv % s->nv; s->nextv = (s->nextv + 1) % s->nv;
        kp6_voice_on(s, i, f0 * efs_exp2(semi / 12.f), s->a.hold ? -1.f : kgate(s->a.alen / 0.9f, s->dec, s->rt));
    }
    /* the LFO and its delay */
    s->lph += s->lrate / rate; if (s->lph >= 1.f) s->lph -= 1.f;
    float lv = s->lph < 0.5f ? s->lph * 4.f - 1.f : 3.f - s->lph * 4.f;
    float dl = s->q[K6_LDLY]; dl = 4.f * dl * dl * rate;
    float lfade = dl <= 1.f ? 1.f : (s->ldel < dl ? s->ldel / dl : 1.f); s->ldel += 1.f;
    float lm = lv * lfade;
    int wv = (int)(s->q[K6_WAVE] * 3.f); wv = wv < 0 ? 0 : wv > 2 ? 2 : wv;
    int oc = (int)(s->q[K6_OCT] * 3.f); oc = oc < 0 ? 0 : oc > 2 ? 2 : oc;
    float pwv = efs_clamp(0.05f + s->q[K6_PW] * 0.9f + (wv == 2 ? lm * s->q[K6_PWM] * 0.45f : 0.f), 0.05f, 0.95f);
    float ldco = s->q[K6_LDCO], lvcf = s->q[K6_LVCF], fe = (s->q[K6_FENV] - 0.5f) * 2.f;
    float hz_hp = ((int)(s->q[K6_HPF] * 4.f) == 0) ? 0.f : ((int)(s->q[K6_HPF] * 4.f) == 1 ? 70.f : ((int)(s->q[K6_HPF] * 4.f) == 2 ? 200.f : 550.f));
    float ghp = hz_hp > 0.f ? 1.f - efs_exp(-6.2832f * hz_hp / rate) : 0.f;
    int recalc = (s->gcnt++ & 7) == 0;
    float mix = 0.f; int any = 0;
    for (int i = 0; i < K6_V; i++) {
        K6Voice *v = &s->v[i];
        if (!v->on && v->env < 1e-4f) continue;
        /* ADSR (one for filter and amplifier) */
        if (v->gate > 0.f) { v->gate -= 1.f; if (v->gate <= 0.f && v->stage) v->stage = 3; }
        if (v->stage == 1) { v->env += (1.25f - v->env) * s->ca; if (v->env >= 1.f) { v->env = 1.f; v->stage = 2; } }
        else if (v->stage == 2) v->env += (s->sus - v->env) * s->cd;
        else if (v->stage == 3) { v->env -= v->env * s->cr; if (v->env < 1e-4f) { v->env = 0.f; v->stage = 0; v->on = 0; continue; } }
        any = 1;
        /* the DCO */
        float fo = v->fhz * efs_exp2(((float)(oc - 1) * 12.f + v->det * s->q[K6_DETN] * 0.35f + lm * ldco * ldco * 2.f) / 12.f);
        if (fo > rate * 0.45f) fo = rate * 0.45f;
        float dt = fo / rate;
        v->ph += dt; if (v->ph >= 1.f) v->ph -= 1.f;
        float x = wv == 0 ? 2.f * v->ph - 1.f - sh_blep(v->ph, dt) : sh_pulse(v->ph, dt, wv == 1 ? efs_clamp(0.05f + s->q[K6_PW] * 0.9f, 0.05f, 0.95f) : pwv) * 0.8f;
        if (s->q[K6_SUB] > 0.f) { v->sph += dt * 0.5f; if (v->sph >= 1.f) v->sph -= 1.f; x += (v->sph < 0.5f ? 1.f : -1.f) * s->q[K6_SUB] * 0.7f; }
        x *= 0.5f;
        if (ghp > 0.f) { v->hz1 += ghp * (x - v->hz1); x -= v->hz1; }
        /* the 4-pole CEM3320-style OTA low-pass */
        if (recalc) {
            float oct = s->cut * 10.3f + fe * v->env * 7.f + lm * lvcf * 3.f + s->q[K6_KEYF] * efs_log2(v->fhz * (1.f / 130.81f));
            float hz = 20.f * efs_exp2(oct); if (hz > rate * 0.32f) hz = rate * 0.32f; if (hz < 20.f) hz = 20.f;
            float g = efs_tanpi(hz / rate); v->G = g / (1.f + g);
        }
        float G = v->G;
        float in = efs_tanh(x * 1.4f - s->res * 3.9f * v->y4 + (ka_rnd(&s->rng) - 0.5f) * 2e-4f);
        float y1 = s1_lp(&v->z[0], in, G);
        float y2 = s1_lp(&v->z[1], efs_tanh(y1), G);
        float y3 = s1_lp(&v->z[2], y2, G);
        float y4 = s1_lp(&v->z[3], y3, G);
        if (!(y4 == y4) || y4 > 50.f || y4 < -50.f) { v->z[0] = v->z[1] = v->z[2] = v->z[3] = 0.f; y4 = 0.f; }
        v->y4 = y4;
        float amp = s->q[K6_VCA] >= 0.5f ? (v->stage == 3 || v->stage == 0 ? v->env : 1.f) : v->env;   /* GATE: full level while the key is down */
        mix += y4 * amp;
    }
    *alive = any || s->a.arp;
    float out = mix * 1.6f * (1.f / (1.f + 0.35f * (float)(s->nv - 1)));
    /* the ensemble: a BBD with three taps 120 degrees apart (ENSEMBLE) or two taps (CHORUS 1 / 2) */
    int em = (int)(s->q[K6_ENS] * 4.f); em = em < 0 ? 0 : em > 3 ? 3 : em;
    s->buf[s->bw & (K6_BBD - 1)] = out;
    float wet = 0.f;
    if (em > 0) {
        float r1 = em == 1 ? 0.5f : em == 2 ? 0.83f : 0.55f, r2 = 6.4f;
        s->lfo1 += r1 / rate; if (s->lfo1 >= 1.f) s->lfo1 -= 1.f;
        s->lfo2 += r2 / rate; if (s->lfo2 >= 1.f) s->lfo2 -= 1.f;
        int nt = em == 3 ? 3 : 2; float dsum = 0.f;
        for (int k = 0; k < nt; k++) {
            float ph = s->lfo1 + (em == 3 ? (float)k / 3.f : (float)k * 0.5f);
            float sl = efs_sin2pi(ph - (float)(int)ph);
            float fa = efs_sin2pi(s->lfo2 + (float)k / 3.f);
            float ms = em == 3 ? 6.5f + 2.6f * sl + 0.3f * fa : (em == 1 ? 3.4f : 4.2f) + (em == 1 ? 1.6f : 2.0f) * sl;
            float d = ms * 0.001f * rate; if (d > (float)(K6_BBD - 4)) d = (float)(K6_BBD - 4);
            float rp = (float)s->bw - d; int i0 = (int)rp; if ((float)i0 > rp) i0--; float fr = rp - (float)i0;
            float a = s->buf[i0 & (K6_BBD - 1)], b = s->buf[(i0 + 1) & (K6_BBD - 1)];
            dsum += a + (b - a) * fr;
        }
        wet = dsum / (float)nt;
        s->lp1 += 0.45f * (wet - s->lp1); s->lp2 += 0.45f * (s->lp1 - s->lp2); wet = s->lp2;   /* the BBD's low-pass */
    }
    s->bw++;
    float mx = s->q[K6_ENSM];
    return em > 0 ? out * (1.f - 0.5f * mx) + wet * mx * 0.9f : out;
}

#endif

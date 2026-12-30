/* EFOS 101: engine 22, a mono bass synth after the Roland SH-101 (Lef 6 dec). Own code, written from public knowledge of the
 * instrument's structure; no code of any other project is used.
 *
 * One VCO (band-limited saw and pulse, PWM from the LFO or the envelope), a sub oscillator (square one or two octaves down,
 * or a 25 % pulse two octaves down), white noise, a mixer, a four-pole resonant low-pass (an OTA ladder: tanh between the
 * stages, self-oscillating at full RESO), one ADSR for filter and amplifier, one LFO (triangle, square, random) on pitch,
 * filter and pulse width, portamento (the track's PORTA) and the SID engine's ARP over the track's chord.
 * Included once by efs_core.c after efs_sid.h; it uses sh_blep, sh_pulse, efs_tanpi from there. */
#ifndef EFS_S101_H
#define EFS_S101_H

#define S101_ENGINE 22

typedef struct {
    uint32_t rng;
    float ph, sph, f, fhz;                         /* oscillator phase, sub phase, note now, note target (Hz) */
    int   stage; float env, ca, cd, cr, sus;       /* ADSR: 0 off, 1 attack, 2 decay / sustain, 3 release */
    float gate_left, dgate;
    float lsaw, lpul, lsub, lnoi, pw, pwm; int pws, subm;
    float cut, res, fenv, keyf, lflt;
    float lph, lrate, lhold; int lwv; float lpit;
    float z[4], y4, g, G; int gcnt;
    int   hold, arp, arate, aoct, voicing, apos, adir, an, an_n;
    float acnt, alen, aiv[2], arpst[24];
} S101;

static S101 s101[EFS_TRACKS];

static void s101_reset(S101 *s) {
    uint32_t r = s->rng; char *q = (char *)s; for (unsigned i = 0; i < sizeof(S101); i++) q[i] = 0;
    s->rng = r ? r : 0x101u; s->adir = 1; s->f = s->fhz = 110.f; s->G = 0.2f;
}

static inline float s1_rnd(S101 *s) { uint32_t x = s->rng; x ^= x << 13; x ^= x >> 17; x ^= x << 5; s->rng = x; return (float)(x >> 8) * (1.f / 16777216.f); }

static void s1_arp_notes(S101 *s) {                /* as the SID: the ARP's note list in semitones for the chord, VOICE and OCT */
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

static inline float s1_coef(float t, float rate) { return 1.f - efs_exp(-4.6f / ((t > 0.001f ? t : 0.001f) * rate)); }

/* per block: m = the 8 macros (CUTOFF = FILT, RESO = SHAPE, DECAY), p = the track's params, f = the note, step = a clock step in samples */
static void s101_update(S101 *s, const float *m, const float *p, float f, float step, float rate) {
    s->lsaw = p[EFS_S1_SAW]; s->lpul = p[EFS_S1_PUL]; s->lsub = p[EFS_S1_SUB]; s->lnoi = p[EFS_S1_NOI];
    s->pw = p[EFS_S1_PW]; s->pwm = p[EFS_S1_PWM];
    int w = (int)(p[EFS_S1_PWS] * 3.f); s->pws = w < 0 ? 0 : w > 2 ? 2 : w;
    int b = (int)(p[EFS_S1_SUBM] * 3.f); s->subm = b < 0 ? 0 : b > 2 ? 2 : b;
    float a = p[EFS_ATTACK], d = m[EFS_DECAY], r = p[EFS_S1_REL];
    s->ca = 1.f - efs_exp(-1.609f / ((0.001f + 4.f * a * a) * rate));
    s->cd = s1_coef(0.01f + 8.f * d * d * d, rate);
    s->dgate = d > 0.996f ? -1.f : (0.01f + 8.f * d * d * d) * rate;   /* the gate lasts at least the DECAY; fully open = drone */
    s->cr = s1_coef(0.01f + 8.f * r * r * r, rate);
    s->sus = p[EFS_S1_SUS];
    s->cut = m[EFS_FILT]; s->res = m[EFS_SHAPE]; s->fenv = (p[EFS_S1_FENV] - 0.5f) * 2.f; s->keyf = p[EFS_S1_KEYF]; s->lflt = p[EFS_S1_LFLT];
    s->lrate = 0.15f * efs_exp2(p[EFS_S1_LRT] * 7.6f);
    int lw = (int)(p[EFS_S1_LWV] * 3.f); s->lwv = lw < 0 ? 0 : lw > 2 ? 2 : lw;
    s->lpit = p[EFS_S1_LPIT];
    s->hold = p[EFS_S1_HOLD] >= 0.5f;
    int ar = (int)(p[EFS_S1_ARP] * 5.f); s->arp = ar < 0 ? 0 : ar > 4 ? 4 : ar;
    int rt = (int)(p[EFS_S1_RATE] * 4.f); s->arate = rt < 0 ? 0 : rt > 3 ? 3 : rt;
    int o = (int)(p[EFS_S1_OCT] * 7.f) - 3; o = o < -3 ? -3 : o > 3 ? 3 : o;
    int vc = (int)(p[EFS_CVOICE] * 4.f); vc = vc < 0 ? 0 : vc > 3 ? 3 : vc;
    if (o != s->aoct || vc != s->voicing) { s->aoct = o; s->voicing = vc; s1_arp_notes(s); }
    s->alen = s->arate == 3 ? rate / 50.f : step * (s->arate == 0 ? 1.f : s->arate == 1 ? 0.5f : 0.25f);
    s->fhz = f;
}

static void s101_drop(S101 *s) { s->gate_left = 0.f; if (s->stage) s->stage = 3; }

static void s101_trigger(S101 *s, float f, const float *iv1, const float *iv2, int ps, float step) {
    if (ps < 0) ps = 0; if (ps > 63) ps = 63;
    s->aiv[0] = iv1[ps]; s->aiv[1] = iv2[ps];
    if (s->aiv[0] == 0.f && s->aiv[1] == 0.f) { s->aiv[0] = 4.f; s->aiv[1] = 7.f; }
    s1_arp_notes(s);
    s->fhz = f; s->stage = 1;
    s->gate_left = s->hold || s->dgate < 0.f ? -1.f : (s->dgate > step * 0.9f ? s->dgate : step * 0.9f);
    s->apos = 0; s->adir = 1; s->acnt = 0.f;
    if (s->arp == 2 && s->an_n > 0) s->apos = s->an_n - 1;
}

static inline float s1_lp(float *z, float x, float G) { float v = (x - *z) * G, y = v + *z; *z = y + v; return y; }

/* one sample before the track level; *alive = 0 when the sound has run out */
static inline float s101_tick(S101 *s, float rate, int *alive) {
    /* the gate and the ADSR */
    if (s->gate_left > 0.f) { s->gate_left -= 1.f; if (s->gate_left <= 0.f && s->stage) s->stage = 3; }
    if (s->stage == 1) { s->env += (1.25f - s->env) * s->ca; if (s->env >= 1.f) { s->env = 1.f; s->stage = 2; } }
    else if (s->stage == 2) s->env += (s->sus - s->env) * s->cd;
    else if (s->stage == 3) { s->env -= s->env * s->cr; if (s->env < 1e-4f) { s->env = 0.f; s->stage = 0; } }
    /* ARP */
    float f = s->fhz;
    if (s->arp && s->an_n > 0) {
        s->acnt -= 1.f;
        if (s->acnt <= 0.f) {
            s->acnt += s->alen > 1.f ? s->alen : 1.f;
            int n = s->an_n;
            if (s->arp == 1) s->an = s->apos++ % n;
            else if (s->arp == 2) { s->an = s->apos; s->apos = s->apos > 0 ? s->apos - 1 : n - 1; }
            else if (s->arp == 3) { s->an = s->apos; if (n > 1) { if (s->apos + s->adir >= n || s->apos + s->adir < 0) s->adir = -s->adir; s->apos += s->adir; } }
            else s->an = (int)(s1_rnd(s) * (float)n) % n;
            if (s->apos >= n) s->apos %= n;
            if (s->hold && s->stage) { s->stage = 1; }
        }
        f *= efs_exp2(s->arpst[s->an < s->an_n ? s->an : 0] / 12.f);
    }
    /* the LFO */
    s->lph += s->lrate / rate; float lv;
    if (s->lph >= 1.f) { s->lph -= 1.f; s->lhold = s1_rnd(s) * 2.f - 1.f; }
    lv = s->lwv == 0 ? (s->lph < 0.5f ? s->lph * 4.f - 1.f : 3.f - s->lph * 4.f) : s->lwv == 1 ? (s->lph < 0.5f ? 1.f : -1.f) : s->lhold;
    /* the oscillator */
    float fo = f * efs_exp2(lv * s->lpit * s->lpit * 2.f / 12.f);
    if (fo > rate * 0.45f) fo = rate * 0.45f;
    float dt = fo / rate;
    s->ph += dt; if (s->ph >= 1.f) s->ph -= 1.f;
    float pwv = s->pw + (s->pws == 1 ? lv : s->pws == 2 ? s->env * 2.f - 1.f : 0.f) * s->pwm * 0.45f;
    pwv = efs_clamp(pwv, 0.06f, 0.94f);
    float x = 0.f;
    if (s->lsaw > 0.f) x += (2.f * s->ph - 1.f - sh_blep(s->ph, dt)) * s->lsaw;
    if (s->lpul > 0.f) x += sh_pulse(s->ph, dt, pwv) * s->lpul * 0.8f;
    if (s->lsub > 0.f) {
        float sd = dt * (s->subm == 0 ? 0.5f : 0.25f);
        s->sph += sd; if (s->sph >= 1.f) s->sph -= 1.f;
        x += (s->sph < (s->subm == 2 ? 0.25f : 0.5f) ? 1.f : -1.f) * s->lsub * 0.7f;
    }
    if (s->lnoi > 0.f) x += (s1_rnd(s) * 2.f - 1.f) * s->lnoi * 0.8f;
    x *= 0.55f;
    /* the filter: four one-pole stages with tanh between them, the output fed back (RESO); cutoff from the knob, the envelope, the LFO and the key */
    if ((s->gcnt++ & 7) == 0) {
        float oct = s->cut * 10.3f + s->fenv * s->env * 7.f + lv * s->lflt * 3.f + s->keyf * efs_log2(f * (1.f / 130.81f));
        float hz = 20.f * efs_exp2(oct); if (hz > rate * 0.32f) hz = rate * 0.32f; if (hz < 20.f) hz = 20.f;
        s->g = efs_tanpi(hz / rate); s->G = s->g / (1.f + s->g);
    }
    float in = efs_tanh(x * 1.4f - s->res * 3.9f * s->y4 + (s1_rnd(s) - 0.5f) * 2e-4f);   /* a whisper of noise starts the self-oscillation */
    float y1 = s1_lp(&s->z[0], in, s->G);
    float y2 = s1_lp(&s->z[1], efs_tanh(y1), s->G);
    float y3 = s1_lp(&s->z[2], y2, s->G);
    float y4 = s1_lp(&s->z[3], y3, s->G);
    if (!(y4 == y4) || y4 > 50.f || y4 < -50.f) { s->z[0] = s->z[1] = s->z[2] = s->z[3] = 0.f; y4 = 0.f; }   /* live-safe */
    s->y4 = y4;
    *alive = s->stage != 0 || s->env > 1e-4f;
    return y4 * s->env * 1.6f;
}

#endif

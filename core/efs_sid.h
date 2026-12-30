/* EFOS SID: engine 20, a bass voice of the C64's SID chip (Lef 24 nov).
 * The voice is a port of Hermit's jsSID 0.9.1 (c) 2016 Mihaly Horvath "Hermit", WTF license (do what you want with it),
 * https://github.com/og2t/jsSID: the 24-bit phase accumulator, the waveforms with Hermit's pitch-dependent edge shaping
 * against aliasing (pulse, saw), the combined waveforms built the way jsSID builds them (neighbouring DAC bits pulling each
 * other past a threshold), the 23-bit noise LFSR, the ADSR with its rate counter, exponential prescaler table (without the delay bug),
 * and the two-integrator filter with the 6581 and 8580 cutoff and resonance curves. The chip runs at the PAL clock.
 *
 * EFOS around it: one voice per track, a square SUB one or two octaves down (into the filter, as a second SID voice would be),
 * the track's filter envelope on the cutoff register (F.AMT, F.ATK, F.DEC), HOLD (the gate stays open until the next note;
 * with the ARP on, every ARP note starts ATTACK, DECAY to SUSTN again)
 * and an ARP over the track's chord (the J60's HARM and VOICE): UP, DOWN, UP/DN, RND, at 1/16, 1/32, 1/64 of the track clock
 * or 50 Hz (the C64 frame), over up to 3 octaves up or down.
 * Included once by efs_core.c after efs_chord.h. */
#ifndef EFS_SID_H
#define EFS_SID_H

#define SID_ENGINE 20
#define SID_CLK 985248.f                     /* PAL C64 */

enum { SID_GATE = 0x01, SID_HOLDZERO = 0x10, SID_DECSUS = 0x40, SID_ATTACK = 0x80 };
enum { SW_TRI, SW_SAW, SW_PULSE, SW_NOISE, SW_TS, SW_PT, SW_PS, SW_PTS, SW_N };   /* WAVE knob order */

typedef struct {
    uint32_t accu, prevaccu, lfsr;          /* phase accumulator (24 bit), noise LFSR (23 bit) */
    float    fhz;                            /* the note now (Hz), before the ARP */
    int      state, envcnt, expcnt, prevsr;  /* ADSR */
    float    ratecnt;
    int      ad, sr;                         /* the AD and SR registers from the knobs */
    int      wave, chip, fmode, sub, hold;
    float    pw, pwm, pwph, subl, cut, res, famt;
    float    prevwav, lp, bp, sph;           /* combined-waveform smoothing, filter, sub phase */
    float    gate_left;                      /* samples until the gate closes (HOLD off) */
    int      arp, arate, aoct, voicing, apos, adir, an, an_n;
    float    acnt, alen, aiv[2], arpst[24];  /* ARP: samples to the next note, its length, the chord, the note list (semitones) */
    uint32_t rng;
} Sid;

static Sid sidv[EFS_TRACKS];
static unsigned short sid_ts[4096], sid_ps[4096], sid_pts[4096];   /* the combined waveforms (8580; the 6581 takes half) */
static int sid_tables;

/* Hermit: "the bits of the waveforms affect each other": each DAC bit is pulled by its neighbours, weaker with distance, then a threshold */
static void sid_make_wf(unsigned short *w, float bitmul, float bitstrength, float threshold) {
    float pw[12]; pw[0] = 1.f; for (int k = 1; k < 12; k++) pw[k] = pw[k - 1] * bitstrength;
    for (int i = 0; i < 4096; i++) {
        int out = 0;
        for (int j = 0; j < 12; j++) {
            float lvl = 0.f;
            for (int k = 0; k < 12; k++) { int d = k > j ? k - j : j - k; lvl += bitmul / pw[d] * ((float)((i >> k) & 1) - 0.5f); }
            if (lvl >= threshold) out += 1 << j;
        }
        w[i] = (unsigned short)(out * 12 > 0xFFFF ? 0xFFFF : out * 12);
    }
}
static void sid_init_tables(void) {
    if (sid_tables) return;
    sid_make_wf(sid_ts, 0.8f, 2.4f, 0.64f); sid_make_wf(sid_ps, 1.4f, 1.9f, 0.68f); sid_make_wf(sid_pts, 0.8f, 2.5f, 0.64f);
    sid_tables = 1;
}

static const float SID_ADSR_PER[16] = { 9.f, 32.f, 63.f, 95.f, 149.f, 220.f, 267.f, 313.f, 392.f, 977.f, 1954.f, 3126.f, 3907.f, 11720.f, 19532.f, 31251.f };
static const unsigned char SID_EXP[256] = {
    1,30,30,30,30,30,30,16,16,16,16,16,16,16,16,8,8,8,8,8,8,8,8,8,8,8,8,4,4,4,4,4,
    4,4,4,4,4,4,4,4,4,4,4,4,4,4,4,4,4,4,4,4,4,4,4,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,1,1,
    1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
    1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
    1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1 };

static void sid_reset(Sid *s) {
    uint32_t r = s->rng;
    char *q = (char *)s; for (unsigned i = 0; i < sizeof(Sid); i++) q[i] = 0;
    s->rng = r; s->lfsr = 0x7FFFF8u; s->state = SID_HOLDZERO; s->adir = 1;
    sid_init_tables();
}

static inline int sid_nib(float v) { int n = (int)(v * 16.f); return n < 0 ? 0 : n > 15 ? 15 : n; }

/* the ARP's note list (semitones from the root) for the chord, VOICE and OCT */
static void sid_arp_notes(Sid *s) {
    float b0[3]; int n = 0;
    float a = s->aiv[0], b = s->aiv[1];
    switch (s->voicing) {
    case 0:  b0[n++] = 0.f; break;                                                   /* SINGLE: the root, over the octaves */
    case 2:  b0[n++] = 0.f; b0[n++] = b; b0[n++] = a + 12.f; break;                  /* SPREAD */
    case 3:  b0[n++] = -12.f; b0[n++] = b; b0[n++] = a + 12.f; break;                /* DEEP */
    default: b0[n++] = 0.f; b0[n++] = a; b0[n++] = b; break;                         /* TRIAD */
    }
    int o = s->aoct, no = (o < 0 ? -o : o) + 1, k = 0;
    for (int j = 0; j < no && k < 24; j++) for (int i = 0; i < n && k < 24; i++) s->arpst[k++] = b0[i] + 12.f * (float)(o < 0 ? -j : j);
    if (o < 0) for (int i = 0; i < k / 2; i++) { float x = s->arpst[i]; s->arpst[i] = s->arpst[k - 1 - i]; s->arpst[k - 1 - i] = x; }   /* down: highest first */
    s->an_n = k;
}

/* m = the 8 macros; p = the track's parameters; f = the note (Hz); step = one step of the track clock in samples */
static void sid_update(Sid *s, const float *m, const float *p, float f, float step, float rate) {
    s->ad = sid_nib(p[EFS_ATTACK]) << 4 | sid_nib(m[EFS_DECAY]);
    s->sr = sid_nib(p[EFS_SID_SUS]) << 4 | sid_nib(p[EFS_SID_REL]);                 /* RELEASE: its own knob (Lef 25 nov) */
    int w = (int)(m[EFS_NOISE] * (float)SW_N); s->wave = w < 0 ? 0 : w >= SW_N ? SW_N - 1 : w;
    s->pw = p[EFS_PWM]; s->pwm = p[EFS_SID_PWM];
    int sb = (int)(p[EFS_SID_SUB] * 3.f); s->sub = sb < 0 ? 0 : sb > 2 ? 2 : sb;
    s->subl = m[EFS_DRIVE];
    int fm = (int)(p[EFS_SID_FMODE] * 4.f); s->fmode = fm < 0 ? 0 : fm > 3 ? 3 : fm;
    s->chip = p[EFS_SID_CHIP] >= 0.5f;
    s->hold = p[EFS_SID_HOLD] >= 0.5f;
    s->cut = m[EFS_FILT]; s->res = m[EFS_SHAPE]; s->famt = (p[EFS_COLOR] - 0.5f) * 2.f;
    int a = (int)(p[EFS_SID_ARP] * 5.f); s->arp = a < 0 ? 0 : a > 4 ? 4 : a;
    int r = (int)(p[EFS_SID_RATE] * 4.f); s->arate = r < 0 ? 0 : r > 3 ? 3 : r;
    int o = (int)(p[EFS_SID_OCT] * 7.f) - 3; o = o < -3 ? -3 : o > 3 ? 3 : o;
    int vc = (int)(p[EFS_CVOICE] * 4.f); vc = vc < 0 ? 0 : vc > 3 ? 3 : vc;
    if (o != s->aoct || vc != s->voicing) { s->aoct = o; s->voicing = vc; sid_arp_notes(s); }
    s->alen = s->arate == 3 ? rate / 50.f : step * (s->arate == 0 ? 1.f : s->arate == 1 ? 0.5f : 0.25f);
    s->fhz = f;
}

/* a new note: the gate opens again (the SID's attack starts from where the envelope is), the ARP starts over */
static void sid_trigger(Sid *s, float f, const float *iv1, const float *iv2, int ps, float step) {
    if (ps < 0) ps = 0; if (ps > 63) ps = 63;
    s->aiv[0] = iv1[ps]; s->aiv[1] = iv2[ps];
    if (s->aiv[0] == 0.f && s->aiv[1] == 0.f) { s->aiv[0] = 4.f; s->aiv[1] = 7.f; }
    sid_arp_notes(s);
    s->fhz = f;
    s->state = SID_GATE | SID_ATTACK | SID_DECSUS;
    s->gate_left = s->hold ? -1.f : step;
    s->apos = 0; s->adir = 1; s->acnt = 0.f;
    if (s->arp == 2 && s->an_n > 0) s->apos = s->an_n - 1;   /* DOWN starts on top */
}

static inline int sid_combined(Sid *s, const unsigned short *w, int idx, int differ) {
    if (differ && !s->chip) idx &= 0x7FF;                    /* 6581: most combined waves are half an 8580 wave */
    int v = w[idx & 0xFFF], o = (v + (int)s->prevwav) >> 1; s->prevwav = (float)v; return o;
}

/* one sample; fenv = the filter envelope 0..1; *alive = 0 when the envelope has run out */
static inline float sid_tick(Sid *s, float fenv, float rate, int *alive) {
    float clk = SID_CLK / rate;
    /* the gate */
    if (s->gate_left > 0.f) { s->gate_left -= 1.f; if (s->gate_left <= 0.f) s->state &= ~(SID_GATE | SID_ATTACK | SID_DECSUS); }
    /* ADSR (jsSID) */
    s->ratecnt += clk;   /* no ADSR delay bug: a counter past the period steps at once instead of wrapping round 32768 (Lef 27 nov) */
    int st; float per;
    if (s->state & SID_ATTACK) st = s->ad >> 4; else if (s->state & SID_DECSUS) st = s->ad & 0xF; else st = s->sr & 0xF;
    per = st == 0 ? (clk > 9.f ? clk : 9.f) : SID_ADSR_PER[st];
    int stp = st == 0 ? (int)(per / 9.f + 0.999f) : 1;
    if (s->ratecnt >= per) {
        s->ratecnt -= per; if (s->ratecnt >= per) s->ratecnt = 0.f;
        if ((s->state & SID_ATTACK) || ++s->expcnt == SID_EXP[s->envcnt & 0xFF]) {
            if (!(s->state & SID_HOLDZERO)) {
                if (s->state & SID_ATTACK) { s->envcnt += stp; if (s->envcnt >= 0xFF) { s->envcnt = 0xFF; s->state &= ~SID_ATTACK; } }
                else if (!(s->state & SID_DECSUS) || s->envcnt > (s->sr >> 4) + (s->sr & 0xF0)) {
                    s->envcnt -= stp; if (s->envcnt <= 0 && s->envcnt + stp != 0) { s->envcnt = 0; s->state |= SID_HOLDZERO; }
                }
            }
            s->expcnt = 0;
        }
    }
    s->envcnt &= 0xFF;
    if (s->state & SID_ATTACK) s->state &= ~SID_HOLDZERO;
    /* ARP */
    float f = s->fhz;
    if (s->arp && s->an_n > 0) {
        s->acnt -= 1.f;
        if (s->acnt <= 0.f) {
            s->acnt += s->alen > 1.f ? s->alen : 1.f;
            int n = s->an_n;
            if (s->arp == 1) s->an = s->apos++ % n;                                   /* UP */
            else if (s->arp == 2) { s->an = s->apos; s->apos = s->apos > 0 ? s->apos - 1 : n - 1; }   /* DOWN */
            else if (s->arp == 3) { s->an = s->apos; if (n > 1) { if (s->apos + s->adir >= n || s->apos + s->adir < 0) s->adir = -s->adir; s->apos += s->adir; } }   /* UP/DN */
            else { uint32_t x = s->rng; x ^= x << 13; x ^= x >> 17; x ^= x << 5; s->rng = x; s->an = (int)(x % (uint32_t)n); }   /* RND */
            if (s->apos >= n) s->apos %= n;
            if (s->hold && (s->state & SID_GATE)) s->state = SID_GATE | SID_ATTACK | SID_DECSUS;   /* HOLD + ARP: every ARP note opens the envelope again, from where it is, as the chip does (Lef 25 nov) */
        }
        f *= efs_exp2(s->arpst[s->an < s->an_n ? s->an : 0] / 12.f);
    }
    if (f > rate * 0.45f) f = rate * 0.45f;
    uint32_t add = (uint32_t)(f * 16777216.f / rate);
    s->accu = (s->accu + add) & 0xFFFFFFu;
    /* the waveform (jsSID) */
    int wf = s->wave, out;
    uint32_t acc = s->accu;
    float pwv = efs_clamp(s->pw + s->pwm * 0.45f * efs_sin2pi(s->pwph), 0.f, 1.f);
    if (s->pwm > 0.f) { s->pwph += 0.7f / rate; if (s->pwph >= 1.f) s->pwph -= 1.f; }   /* PWM: a slow sweep, as a player does it */
    int pw = (int)(pwv * 4095.f) * 16;
    if (wf == SW_NOISE) {
        uint32_t t = s->lfsr;
        if (((acc & 0x100000u) != (s->prevaccu & 0x100000u)) || add >= 0x100000u) {
            uint32_t b = ((t & 0x400000u) ^ ((t & 0x20000u) << 5)) ? 1u : 0u;
            t = ((t << 1) + b) & 0x7FFFFFu; s->lfsr = t;
        }
        out = (int)(((t & 0x100000u) >> 5) + ((t & 0x40000u) >> 4) + ((t & 0x4000u) >> 1) + ((t & 0x800u) << 1) + ((t & 0x200u) << 2) + ((t & 0x20u) << 5) + ((t & 0x04u) << 7) + ((t & 0x01u) << 8));
    } else if (wf == SW_PULSE || wf == SW_PT || wf == SW_PS || wf == SW_PTS) {
        int tm = (int)(add >> 9); if (0 < pw && pw < tm) pw = tm; tm ^= 0xFFFF; if (pw > tm) pw = tm;
        int ph = (int)(acc >> 8);
        if (wf == SW_PULSE) {
            int hi = (int)(add >> 16);
            if (hi <= 0) out = ph >= pw ? 0xFFFF : 0;
            else {
                float step = 256.f / (float)hi, lim, o;
                if (ph < pw) { lim = (float)(0xFFFF - pw) * step; if (lim > 65535.f) lim = 65535.f; o = lim - (float)(pw - ph) * step; if (o < 0.f) o = 0.f; }
                else { lim = (float)pw * step; if (lim > 65535.f) lim = 65535.f; o = (float)(0xFFFF - ph) * step - lim; if (o >= 0.f) o = 65535.f; o = o < 0.f ? 0.f : o; }
                out = (int)o;
            }
        } else {
            int on = ph >= pw;
            if (wf == SW_PTS) out = on ? sid_combined(s, sid_pts, ph >> 4, 1) : 0;
            else if (wf == SW_PT) { uint32_t tt = acc; out = on ? sid_combined(s, sid_ps, (int)((tt ^ (tt & 0x800000u ? 0xFFFFFFu : 0u)) >> 11), 0) : 0; }
            else out = on ? sid_combined(s, sid_ps, ph >> 4, 1) : 0;
        }
    } else if (wf == SW_SAW || wf == SW_TS) {
        int sw = (int)(acc >> 8);
        if (wf == SW_TS) out = sid_combined(s, sid_ts, sw >> 4, 1);
        else {
            float stp2 = (float)add / (float)0x1200000, o = (float)sw; o += o * stp2;
            if (o > 65535.f && stp2 > 0.f) o = 65535.f - (o - 65536.f) / stp2;
            out = (int)efs_clamp(o, 0.f, 65535.f);
        }
    } else {
        uint32_t tt = acc; out = (int)((tt ^ (tt & 0x800000u ? 0xFFFFFFu : 0u)) >> 7);
    }
    s->prevaccu = acc;
    float x = ((float)out - 32768.f) * (1.f / 32768.f) * ((float)s->envcnt * (1.f / 256.f));
    /* SUB: a square 1 or 2 octaves down, through the same envelope and filter */
    if (s->sub && s->subl > 0.f) {
        s->sph += f / rate * (s->sub == 1 ? 0.5f : 0.25f); if (s->sph >= 1.f) s->sph -= 1.f;
        x += (s->sph < 0.5f ? 0.7f : -0.7f) * s->subl * ((float)s->envcnt * (1.f / 256.f));
    }
    /* the filter (jsSID): the cutoff register from CUTOFF and the filter envelope, the 6581 or 8580 curve */
    float reg = efs_clamp(s->cut + s->famt * fenv, 0.f, 1.f) * 2047.f;
    float cv = reg / 8.f + 0.2f, co, rs;
    int rn = (int)(s->res * 15.99f);
    if (s->chip) { co = 1.f - efs_exp(cv * (-2.f * 3.14f * (12500.f / 256.f) / rate)); rs = efs_exp2((4.f - (float)rn) / 8.f); }
    else { co = cv < 24.f ? 0.035f : 1.f - 1.263f * efs_exp(cv * (-2.f * 3.14f * (20000.f / 256.f) / rate)); rs = rn >= 6 ? 8.f / (float)rn : 1.41f; }
    float o = 0.f, tp;
    tp = x + s->bp * rs + s->lp; if (s->fmode == 2 || s->fmode == 3) o -= tp;
    tp = s->bp - tp * co; s->bp = tp; if (s->fmode == 1) o -= tp;
    tp = s->lp + tp * co; s->lp = tp; if (s->fmode == 0 || s->fmode == 3) o += tp;
    if (!(s->bp == s->bp) || s->bp > 1e4f || s->bp < -1e4f) { s->bp = s->lp = 0.f; o = 0.f; }   /* live-safe */
    *alive = !((s->state & SID_HOLDZERO) && !(s->state & SID_GATE) && s->envcnt == 0 && o < 1e-4f && o > -1e-4f);
    return o;
}

#endif

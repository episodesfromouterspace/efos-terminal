/* GRID FX VOCODER and AUTOTUNE (Lef 3 dec), category MODULATION. Own code. Included by efs_fx.h.
 *
 * Pitch: YIN (de Cheveigne & Kawahara 2002, the cumulative mean normalised difference) on the input taken down to a
 * quarter of the sample rate, a 128-sample window every 128 new samples (about 94 times a second at 48 kHz), 80 .. 1200 Hz.
 * The note found is snapped to the nearest note of the track's scale (the main scale when MAIN is on), sent as a mask
 * of the 12 pitch classes (EFS_KEYM).
 *
 * AUTOTUNE: SPEED (0 = a hard snap, right = up to 300 ms to arrive), AMOUNT (how much of the step to the scale note),
 * TRANSP (-12 .. +12 semitones), MIX. The shift is a two-tap delay-line pitch shifter with a 30 ms crossfaded window.
 *
 * VOCODER: the track's own sound is the modulator; 16 bands from 100 Hz to 8 kHz (a third of an octave wide) follow its
 * level and open the same bands of the carrier. CARR = NOISE, OSC (saw + pulse on the track's note, so its melody in the
 * scale), TUNE (the same oscillator on the modulator's own pitch snapped to the scale) or T1 .. T8 (that track's sound,
 * as the SIDECHAIN takes it). FORMNT moves the carrier's bands 0.5x .. 2x, TIME = attack and release of the band
 * followers (2 .. 300 ms), MIX. The modulator's hiss above 5 kHz goes through as it is, so S and T stay clear. */
#ifndef EFS_VT_H
#define EFS_VT_H

#define VT_BANDS 16
#define VT_RING 512                 /* decimated analysis ring, power of two */
#define VT_W 128                    /* YIN window */
#define VT_LMIN 10
#define VT_LMAX 150
#define VT_CARR 14                  /* NOISE SAW PULSE TRI SINE TUNE T1 .. T8 */

typedef struct {
    Svf m[VT_BANDS], c[VT_BANDS];
    float env[VT_BANDS], form, atk, rel;
    float cph, nz1, ext, hpe, nzh;
    int cmode, src;
    /* pitch */
    float ring[VT_RING], dz1, dz2, hz, note;
    int rw, dcnt, newc, keym;
    float dbuf[VT_LMAX + 1];
    /* autotune */
    float ratio, rtgt, rs, amount, transp, ph, win;
    float f0;                        /* the track's note, for the oscillators */
    float oct;                       /* the oscillator's octave: 2^oct */
} Vt;

static void vt_reset(Vt *v) { char *p = (char *)v; for (unsigned i = 0; i < sizeof(Vt); i++) p[i] = 0; v->ratio = v->rtgt = 1.f; v->form = -1.f; }

/* the nearest note of the scale mask (pitch classes, C = bit 0) to a MIDI note; no mask = the nearest semitone */
static float vt_snap(float n, int mask) {
    if (!(mask & 0xFFF)) mask = 0xFFF;
    int r = (int)(n + 1000.5f) - 1000; float best = (float)r, e = 1e9f;
    for (int k = -6; k <= 6; k++) { int c = r + k, pc = ((c % 12) + 12) % 12; if (!(mask >> pc & 1)) continue;
        float d = (float)c - n; if (d < 0.f) d = -d; if (d < e) { e = d; best = (float)c; } }
    return best;
}

/* the input, taken down to rate / 4; every VT_W new values the pitch is looked for again; returns 1 when it was */
static int vt_listen(Vt *v, float in, float rate) {
    float c = 0.25f;                                     /* two one-poles: a gentle low-pass before taking every 4th sample */
    v->dz1 += c * (in - v->dz1); v->dz2 += c * (v->dz1 - v->dz2);
    if (++v->dcnt < 4) return 0;
    v->dcnt = 0; v->ring[v->rw++ & (VT_RING - 1)] = v->dz2;
    if (++v->newc < VT_W) return 0;
    v->newc = 0;
    int s = v->rw - VT_W - VT_LMAX; float e = 0.f;
    for (int j = 0; j < VT_W; j++) { float x = v->ring[(s + j) & (VT_RING - 1)]; e += x * x; }
    if (e < 1e-5f * VT_W) { v->hz = 0.f; return 1; }     /* silence: no pitch */
    float run = 0.f; int best = 0;
    v->dbuf[0] = 1.f;
    for (int L = 1; L <= VT_LMAX; L++) {
        float d = 0.f;
        for (int j = 0; j < VT_W; j++) { float a = v->ring[(s + j) & (VT_RING - 1)] - v->ring[(s + j + L) & (VT_RING - 1)]; d += a * a; }
        run += d; v->dbuf[L] = run > 0.f ? d * (float)L / run : 1.f;
        if (L > VT_LMIN + 1 && !best && v->dbuf[L - 1] < 0.15f && v->dbuf[L - 1] <= v->dbuf[L] && v->dbuf[L - 1] <= v->dbuf[L - 2]) { best = L - 1; break; }
    }
    if (!best) { v->hz = 0.f; return 1; }               /* no clear period: noise or a chord, leave it as it is */
    float a = v->dbuf[best - 1], b = v->dbuf[best], cc = v->dbuf[best + 1], den = a - 2.f * b + cc;
    float t = (float)best + (den != 0.f ? 0.5f * (a - cc) / den : 0.f);
    v->hz = rate * 0.25f / t;
    v->note = 12.f * efs_log2(v->hz / 440.f) + 69.f;
    return 1;
}

/* ---------- AUTOTUNE ---------- */
static void at_update(Vt *v, float speed, float amount, float transp, float rate) {
    v->rs = speed < 0.01f ? 1.f : 1.f - efs_exp(-1.f / (rate * 0.3f * speed * speed + 1.f));
    v->amount = amount;
    v->transp = (float)((int)(transp * 24.999f) - 12);
    v->win = 0.03f * rate;
}
static inline float at_tick(Vt *v, float *buf, int *w, float in, float rate) {
    if (vt_listen(v, in, rate)) {
        if (v->hz > 0.f) { float tn = vt_snap(v->note, v->keym); v->rtgt = efs_exp2(((tn - v->note) * v->amount + v->transp) / 12.f); }
        else v->rtgt = efs_exp2(v->transp / 12.f);
    }
    v->ratio += (v->rtgt - v->ratio) * v->rs;
    buf[(*w)++ & FX_MASK] = in;
    v->ph += (1.f - v->ratio) / v->win; v->ph -= (float)(int)v->ph; if (v->ph < 0.f) v->ph += 1.f;
    float p2 = v->ph + 0.5f; if (p2 >= 1.f) p2 -= 1.f;
    float g1 = 1.f - (v->ph < 0.5f ? 1.f - 2.f * v->ph : 2.f * v->ph - 1.f);   /* triangle windows, 0 at the jump */
    return buf_read(buf, *w - 1, 2.f + v->ph * v->win, FX_MASK) * g1 + buf_read(buf, *w - 1, 2.f + p2 * v->win, FX_MASK) * (1.f - g1);
}

/* ---------- VOCODER ---------- */
static void voc_update(Vt *v, float carr, float form, float time, float oct, float rate) {
    int c = (int)(carr * (float)VT_CARR); v->cmode = c < 0 ? 0 : c >= VT_CARR ? VT_CARR - 1 : c; v->src = v->cmode - 6;
    int o = (int)(oct * 3.999f) - 2; v->oct = efs_exp2((float)(o < -2 ? -2 : o > 1 ? 1 : o));   /* OCT: -2 .. +1 (SHIFT + FORMNT) */
    float f = efs_exp2((form - 0.5f) * 2.f);
    if (f != v->form) {
        v->form = f;
        for (int k = 0; k < VT_BANDS; k++) {
            float hz = 100.f * efs_exp2((float)k / (float)(VT_BANDS - 1) * 6.3219f);   /* 100 Hz .. 8 kHz */
            svf_set(&v->m[k], hz, 0.89f, rate); svf_set(&v->c[k], hz * f, 0.89f, rate);
        }
    }
    float rt = 0.002f * efs_exp2(time * 7.23f);          /* 2 ms .. 300 ms */
    v->rel = efs_exp(-1.f / (rate * rt)); v->atk = efs_exp(-1.f / (rate * rt * 0.25f + 1.f));
}
static inline float voc_tick(Vt *v, uint32_t *rng, float in, float rate) {
    float car;
    if (v->cmode == 0) { *rng = *rng * 1664525u + 1013904223u; car = ((float)(*rng >> 9) * (1.f / 4194304.f) - 1.f) * 0.7f; }
    else if (v->cmode <= 5) {
        if (v->cmode == 5 && vt_listen(v, in, rate) && v->hz > 0.f) v->f0 = 440.f * efs_exp2((vt_snap(v->note, v->keym) - 69.f) / 12.f);
        float f = (v->f0 > 20.f ? v->f0 : 110.f) * (v->oct > 0.f ? v->oct : 1.f), dt = f / rate; if (dt > 0.45f) dt = 0.45f;
        v->cph += dt; if (v->cph >= 1.f) v->cph -= 1.f;
        float ph = v->cph;
        car = v->cmode == 2 ? (ph < 0.3f ? 0.5f : -0.5f)                                  /* PULSE (30 %) */
            : v->cmode == 3 ? (ph < 0.5f ? 4.f * ph - 1.f : 3.f - 4.f * ph) * 0.8f          /* TRI */
            : v->cmode == 4 ? efs_sin2pi(ph) * 0.8f                                           /* SINE */
            : (2.f * ph - 1.f) * 0.7f;                                                         /* SAW (and TUNE) */
    } else car = v->ext * 2.f;                          /* another track, as loud as the sidechain hears it */
    float out = 0.f, hp = in - (v->nz1 += 0.5f * (in - v->nz1));   /* the hiss above about 5 kHz */
    for (int k = 0; k < VT_BANDS; k++) {
        float bm, bc;
        svf_tick(&v->m[k], in, &bm, 0); bm *= v->m[k].k;
        float a = bm < 0.f ? -bm : bm, e = v->env[k];
        v->env[k] = a > e ? a + (e - a) * v->atk : a + (e - a) * v->rel;
        svf_tick(&v->c[k], car, &bc, 0);
        out += bc * v->c[k].k * v->env[k];
    }
    /* unvoiced S/T: noise shaped by the hiss envelope, only added */
    float ha = hp < 0.f ? -hp : hp;
    v->hpe += (ha > v->hpe ? 0.3f : 0.002f) * (ha - v->hpe);
    *rng = *rng * 1664525u + 1013904223u;
    float w = (float)(*rng >> 9) * (1.f / 4194304.f) - 1.f;
    float nh = w - (v->nzh += 0.5f * (w - v->nzh));
    return out * 15.f + hp * 0.5f + nh * v->hpe * 2.f;
}
#endif

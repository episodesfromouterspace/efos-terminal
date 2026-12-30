/* EFOS Clouds modes: the other three playback modes of Mutable Instruments Clouds, next to GRANULAR
 * (efs_clouds.h), for the NEBULA engine.
 *
 * Ported from clouds/dsp (wsola_sample_player, correlator, window, looping_sample_player, fx/pitch_shifter,
 * pvoc/stft, pvoc/frame_transformation, pvoc/phase_vocoder, the STRETCH / LOOPING DELAY filters of
 * granular_processor) and stmlib (fft/shy_fft, dsp/atan, utils/random), Copyright 2014 Emilie Gillet,
 * MIT License (the full notice is in efs_clouds.h).
 *
 *   STRETCH        WSOLA time stretching: windows aligned by a sign-bit correlation search
 *   LOOPING DELAY  a delay that the hits sync to; with FREEZE it loops, pitched, from POSITION
 *   SPECTRAL       a phase vocoder (4096-point FFT, hop 1024): magnitudes stored in 6 textures,
 *                  warped, shifted, quantised, phases randomised; the hits glitch the spectrum
 *
 * As in efs_clouds.h every length in samples is scaled from 32 kHz to the running rate, so times match the module.
 * The FFT keeps 4096 points at every rate. Window::Start clears the done flag, as in the module's firmware
 * (a later clean-up of the repository dropped that line). The module runs the correlator search and the FFT
 * frames in its main loop; here they run after each 32-sample block. */
#ifndef EFS_CLOUDS_MODES_H
#define EFS_CLOUDS_MODES_H

enum { CL_GRANULAR, CL_STRETCH, CL_LOOPING, CL_SPECTRAL, CL_MODES };

#define CL_WS_MAX 4096                   /* kMaxWSOLASize at 32 kHz */
#define CL_COR_W (CL_WS_MAX / 32 + 2)
#define CL_PS 8192                       /* pitch shifter line: 2047 samples at 32 kHz, up to 96 kHz */
#define CL_FFT 4096
#define CL_HOP (CL_FFT / 4)
#define CL_STB (CL_FFT + CL_HOP)         /* analysis / synthesis ring */
#define CL_TSIZE (CL_FFT / 2 - 16)       /* bins kept: kHighFrequencyTruncation = 16 */
#define CL_TEXN 6                        /* magnitude textures (kMaxNumTextures 7, the last one holds the phases) */

typedef struct { int done, half, regen; int32_t first, phase, inc; float einc; } ClWin;

typedef struct ClModes {
    /* STRETCH: WSOLA player and its correlator */
    ClWin win[2];
    int32_t wsize, src, tgt, elapsed;
    float pitch, spitch, pos, sizef, next_ratio, envph, envinc;
    int loaded;
    uint32_t cs[CL_COR_W], cd[2 * CL_COR_W];
    int32_t coff, cinc, csize, ccand, cbest; uint32_t cscore; int cdone;
    /* LOOPING DELAY */
    float lph, ldel, lpt, ldur, ltail0, ltail, lreset; int lsync; int32_t ltap, ltapc;
    /* pitch shifter after the LOOPING DELAY, two 16-bit lines */
    float psl[CL_PS], psr[CL_PS]; int psw; float psph, psize;
    /* low- and high-pass after STRETCH and LOOPING DELAY */
    ClSvf lp[2], hp[2];
    /* SPECTRAL */
    float fa[CL_FFT], fb[CL_FFT];        /* fft_in = ifft_in, fft_out = ifft_out, as in the module */
    int16_t ana[CL_STB], syn[CL_STB];
    int bptr, pptr, bfill, ready, fdone;
    float tex[CL_TEXN][CL_TSIZE];
    uint16_t ph[CL_TSIZE], dph[CL_TSIZE];
    uint32_t sph[CL_TSIZE];              /* synthesis phases (the module keeps them in the upper half of ifft_in) */
    int glitch_alg, gate_n;
    uint32_t lcg;                        /* stmlib Random */
} ClModes;

/* ---------- shared tables ---------- */
static const uint16_t cl_atan_lut[513] = {   /* stmlib: 65536 / (2 pi) * asin(i / 512) */
    0, 20, 40, 61, 81, 101, 122, 142, 162, 183, 203, 224, 244, 264, 285, 305,
    326, 346, 366, 387, 407, 427, 448, 468, 489, 509, 529, 550, 570, 591, 611, 631,
    652, 672, 693, 713, 733, 754, 774, 795, 815, 836, 856, 877, 897, 917, 938, 958,
    979, 999, 1020, 1040, 1061, 1081, 1102, 1122, 1143, 1163, 1184, 1204, 1225, 1245, 1266, 1286,
    1307, 1327, 1348, 1368, 1389, 1409, 1430, 1451, 1471, 1492, 1512, 1533, 1554, 1574, 1595, 1615,
    1636, 1657, 1677, 1698, 1719, 1739, 1760, 1780, 1801, 1822, 1843, 1863, 1884, 1905, 1925, 1946,
    1967, 1988, 2008, 2029, 2050, 2071, 2091, 2112, 2133, 2154, 2175, 2195, 2216, 2237, 2258, 2279,
    2300, 2321, 2342, 2362, 2383, 2404, 2425, 2446, 2467, 2488, 2509, 2530, 2551, 2572, 2593, 2614,
    2635, 2656, 2677, 2698, 2719, 2740, 2761, 2783, 2804, 2825, 2846, 2867, 2888, 2910, 2931, 2952,
    2973, 2994, 3016, 3037, 3058, 3079, 3101, 3122, 3143, 3165, 3186, 3207, 3229, 3250, 3272, 3293,
    3315, 3336, 3357, 3379, 3400, 3422, 3443, 3465, 3487, 3508, 3530, 3551, 3573, 3595, 3616, 3638,
    3660, 3681, 3703, 3725, 3747, 3768, 3790, 3812, 3834, 3856, 3877, 3899, 3921, 3943, 3965, 3987,
    4009, 4031, 4053, 4075, 4097, 4119, 4141, 4163, 4185, 4207, 4230, 4252, 4274, 4296, 4318, 4341,
    4363, 4385, 4408, 4430, 4452, 4475, 4497, 4520, 4542, 4565, 4587, 4610, 4632, 4655, 4677, 4700,
    4723, 4745, 4768, 4791, 4813, 4836, 4859, 4882, 4905, 4927, 4950, 4973, 4996, 5019, 5042, 5065,
    5088, 5111, 5134, 5158, 5181, 5204, 5227, 5250, 5274, 5297, 5320, 5344, 5367, 5390, 5414, 5437,
    5461, 5484, 5508, 5532, 5555, 5579, 5603, 5626, 5650, 5674, 5698, 5721, 5745, 5769, 5793, 5817,
    5841, 5865, 5889, 5914, 5938, 5962, 5986, 6010, 6035, 6059, 6084, 6108, 6132, 6157, 6181, 6206,
    6231, 6255, 6280, 6305, 6330, 6354, 6379, 6404, 6429, 6454, 6479, 6504, 6529, 6554, 6580, 6605,
    6630, 6656, 6681, 6706, 6732, 6757, 6783, 6809, 6834, 6860, 6886, 6912, 6937, 6963, 6989, 7015,
    7041, 7068, 7094, 7120, 7146, 7173, 7199, 7225, 7252, 7278, 7305, 7332, 7358, 7385, 7412, 7439,
    7466, 7493, 7520, 7547, 7574, 7602, 7629, 7656, 7684, 7711, 7739, 7767, 7795, 7822, 7850, 7878,
    7906, 7934, 7962, 7991, 8019, 8047, 8076, 8104, 8133, 8162, 8190, 8219, 8248, 8277, 8306, 8335,
    8365, 8394, 8423, 8453, 8483, 8512, 8542, 8572, 8602, 8632, 8662, 8692, 8723, 8753, 8784, 8814,
    8845, 8876, 8907, 8938, 8969, 9000, 9032, 9063, 9095, 9127, 9158, 9190, 9223, 9255, 9287, 9319,
    9352, 9385, 9418, 9451, 9484, 9517, 9550, 9584, 9617, 9651, 9685, 9719, 9753, 9788, 9822, 9857,
    9892, 9927, 9962, 9998, 10033, 10069, 10105, 10141, 10177, 10213, 10250, 10287, 10324, 10361, 10399, 10436,
    10474, 10512, 10550, 10589, 10628, 10667, 10706, 10745, 10785, 10825, 10865, 10906, 10946, 10988, 11029, 11070,
    11112, 11155, 11197, 11240, 11283, 11327, 11371, 11415, 11460, 11505, 11550, 11596, 11642, 11688, 11736, 11783,
    11831, 11879, 11928, 11978, 12028, 12078, 12129, 12181, 12233, 12286, 12340, 12394, 12449, 12505, 12561, 12618,
    12676, 12735, 12795, 12856, 12918, 12981, 13045, 13111, 13177, 13245, 13315, 13386, 13459, 13533, 13610, 13688,
    13769, 13853, 13939, 14028, 14121, 14218, 14319, 14425, 14537, 14657, 14785, 14925, 15079, 15254, 15461, 15731,
    16383
};
static float cl_sin_lut[1281];           /* clouds lut_sin: sin(2 pi i / 1024), i = 0 .. 1280 */
static float cl_swin[CL_FFT];            /* clouds lut_sine_window_4096 */
static float cl_fft_rot[18];             /* RotationPhasor: cos and sin of pi / 2^pass, passes 3 .. 11 */
static uint8_t cl_bitrev[256];
static int cl_modes_lut_ok;
static void cl_modes_luts(void) {
    for (int i = 0; i < 1281; i++) cl_sin_lut[i] = efs_sin2pi((float)i / 1024.f);
    for (int i = 0; i < CL_FFT; i++) {                  /* (1 - (2t - 1)^2)^1.25, power-compensated for an overlap of 2 */
        float t = (float)i / (float)CL_FFT, u = 1.f - (2.f * t - 1.f) * (2.f * t - 1.f);
        cl_swin[i] = u * efs_sqrt(efs_sqrt(u));
    }
    for (int i = 0; i < CL_FFT / 2; i++) {
        float a = cl_swin[i], b = cl_swin[i + CL_FFT / 2], c = efs_sqrt(a * a + b * b);
        cl_swin[i] = a / c; cl_swin[i + CL_FFT / 2] = b / c;
    }
    for (int p = 3; p < 12; p++) { float x = 1.f / (float)(1 << (p + 1)); cl_fft_rot[(p - 3) * 2] = efs_sin2pi(x + 0.25f); cl_fft_rot[(p - 3) * 2 + 1] = efs_sin2pi(x); }
    for (int i = 0; i < 256; i++) { int r = 0; for (int b = 0; b < 8; b++) if (i & (1 << b)) r |= 128 >> b; cl_bitrev[i] = (uint8_t)r; }
    cl_modes_lut_ok = 1;
}
static inline uint32_t cl_word(ClModes *m) { m->lcg = m->lcg * 1664525u + 1013904223u; return m->lcg; }
static inline int16_t cl_rsample(ClModes *m) { return (int16_t)(cl_word(m) >> 16); }
static inline int16_t cl_clip16(int32_t x) { return (int16_t)(x < -32768 ? -32768 : x > 32767 ? 32767 : x); }
static inline int32_t cl_toi(float x) { return x != x ? 0 : x > 2.1e9f ? 2100000000 : x < -2.1e9f ? -2100000000 : (int32_t)x; }

static void cl_modes_init(ClModes *m, uint32_t seed) {
    if (!cl_modes_lut_ok) cl_modes_luts();
    for (unsigned i = 0; i < sizeof *m; i++) ((char *)m)[i] = 0;
    m->win[0].done = m->win[1].done = 1;
    m->wsize = CL_WS_MAX / 2; m->envinc = 0.5f; m->next_ratio = 1.f; m->loaded = 1; m->cdone = 1;
    m->ltail = 1.f;
    m->psize = 2047.f;
    m->pptr = (2 * CL_HOP) % CL_STB;
    m->lcg = seed;
}

/* ---------- stmlib Svf, FREQUENCY_FAST ---------- */
static inline void cl_svf_set(ClSvf *f, float fc, float q) {
    const float a = 3.260e-01f * 31.00627668f, b = 1.823e-01f * 306.0196848f;
    float f2 = fc * fc; f->g = fc * (3.14159265f + f2 * (a + b * f2)); f->r = 1.f / q; f->h = 1.f / (1.f + f->r * f->g + f->g * f->g);
}
static inline float cl_svf_tick(ClSvf *f, float in, int lp) {
    float hp = (in - f->r * f->s1 - f->g * f->s1 - f->s2) * f->h, bp = f->g * hp + f->s1;
    f->s1 = f->g * hp + bp; float l = f->g * bp + f->s2; f->s2 = f->g * bp + l;
    return lp ? l : hp;
}

/* ---------- STRETCH ---------- */
static inline void cl_win_start(ClWin *w, int32_t bsize, int32_t start, int32_t width, int32_t inc) {
    w->first = (start + bsize) % bsize; if (w->first < 0) w->first += bsize;
    w->inc = inc; w->phase = 0; w->done = 0; w->regen = 0;
    w->einc = 2.f / (float)width;
}
static inline float cl_win_add(const Clouds *c, ClWin *w) {
    if (w->done) return 0.f;
    int32_t pi = w->phase >> 16, pf = w->phase & 0xffff;
    float e = (float)pi * w->einc;
    w->done = e >= 2.f; w->half = e >= 1.f;
    float gain = e >= 1.f ? 2.f - e : e;
    w->phase += w->inc;
    return cl_read(c, w->first + pi, (uint32_t)pf, 2) * gain;
}
static int32_t cl_sign_bits(const Clouds *c, int32_t inc, int32_t source, int32_t size, uint32_t *dst, int maxw) {
    int32_t phase = 0, n = 0; uint32_t bits = 0, cnt = 0;
    if (source < 0) source += c->bsize;
    while ((phase >> 16) < size) {
        int32_t integral = source + (phase >> 16);
        while (integral >= 2 * c->bsize) integral -= c->bsize;
        float s = cl_read(c, integral, (uint32_t)(phase & 0xffff), 1);
        bits |= s > 0.f ? 1u : 0u;
        if ((cnt & 31) == 31) { if ((int)(cnt >> 5) < maxw) dst[cnt >> 5] = bits; n += 32; }
        ++cnt; bits <<= 1; phase += inc;
    }
    while (cnt & 31) { if ((cnt & 31) == 31) { if ((int)(cnt >> 5) < maxw) dst[cnt >> 5] = bits; n += 32; } ++cnt; bits <<= 1; }
    return n;
}
static void cl_cor_search(ClModes *m) {                  /* Correlator: the whole search at once */
    while (!m->cdone) {
        uint32_t nw = (uint32_t)m->csize >> 5, ow = (uint32_t)m->ccand >> 5, ob = (uint32_t)m->ccand & 31, x = 0;
        const uint32_t *s = m->cs, *d = &m->cd[ow];
        for (uint32_t i = 0; i < nw && ow + i + 1 < 2 * CL_COR_W; i++) {
            uint32_t db = (d[i] << ob) | (ob ? d[i + 1] >> (32 - ob) : 0u);
            uint32_t k = ~(s[i] ^ db);
            k = k - ((k >> 1) & 0x55555555u);
            k = (k & 0x33333333u) + ((k >> 2) & 0x33333333u);
            k = (((k + (k >> 4)) & 0x0f0f0f0fu) * 0x01010101u) >> 24;
            x += k;
        }
        if (x > m->cscore) { m->cbest = m->ccand; m->cscore = x; }
        ++m->ccand; m->cdone = m->ccand >= m->csize;
    }
}
static void cl_ws_load(const Clouds *c, ClModes *m) {    /* LoadCorrelator */
    if (m->loaded) return;
    float stride = efs_clamp((float)m->wsize / (2048.f * c->k), 1.f, 2.f) * c->k * 65536.f;
    int32_t inc = (int32_t)(stride * (m->next_ratio < 1.25f ? 1.25f : m->next_ratio));
    int32_t n = cl_sign_bits(c, inc, m->src, m->wsize, m->cs, CL_COR_W);
    cl_sign_bits(c, inc, m->tgt - m->wsize, m->wsize * 2, m->cd, 2 * CL_COR_W);
    m->coff = m->tgt - m->wsize + (m->wsize >> 1); m->cinc = inc;
    m->cscore = 0; m->cbest = 0; m->ccand = 0; m->csize = n > CL_COR_W * 32 ? CL_COR_W * 32 : n; m->cdone = 0;
    m->loaded = 1;
}
static void cl_ws_schedule(const Clouds *c, ClModes *m, ClWin *w) {
    int32_t next = m->coff + (int32_t)(((int64_t)m->cbest * (m->cinc >> 4)) >> 12);
    m->loaded = 0;
    cl_win_start(w, c->bsize, next - (m->wsize >> 1), m->wsize, (int32_t)(m->next_ratio * 65536.f));
    float err = m->pitch - m->spitch, sg = err < 0.f ? -1.f : 1.f;
    err *= sg; if (err >= 12.f) err = 12.f;
    m->spitch += err * sg;
    float ratio = efs_exp2(m->spitch / 12.f), inv = 1.f / ratio;
    m->next_ratio = ratio;
    float sf = efs_exp2((m->sizef - 1.f) * 5.f);       /* SemitonesToRatio((size - 1) * 60) */
    int32_t wmax = (int32_t)((float)CL_WS_MAX * c->k), nws = (int32_t)(sf * (float)wmax), th = (int32_t)(64.f * c->k);
    if ((nws > m->wsize ? nws - m->wsize : m->wsize - nws) > th) {
        int32_t e = (nws - m->wsize) >> 5;
        nws = m->wsize + e;
        m->wsize = nws - (nws % 4);
    }
    int32_t limit = c->bsize - (int32_t)(2.f * (float)m->wsize * inv) - 2 * m->wsize;
    if (limit < 0) limit = 0;
    int32_t target = c->head - (int32_t)((float)limit * m->pos) - m->wsize;
    m->src = next; m->tgt = target;
}
static void cl_ws_play(Clouds *c, ClModes *m, float *l, float *r, int n) {
    m->elapsed++;
    if (c->trigger) { m->envph = 0.f; m->envinc = efs_clamp(1.f / (float)m->elapsed, 0.0001f, 0.1f); m->elapsed = 0; }
    m->envph += m->envinc; if (m->envph >= 1.f) m->envph = 1.f;
    m->pos = c->position + (1.f - m->envph) * (1.f - c->position);
    m->pitch = c->pitch; m->sizef = c->size;
    if (m->win[0].done && m->win[1].done) { m->win[1].regen = 1; cl_ws_schedule(c, m, &m->win[0]); }
    for (int t = 0; t < n; t++) {
        float o = cl_win_add(c, &m->win[0]) + cl_win_add(c, &m->win[1]);
        for (int i = 0; i < 2; i++)
            if (m->win[i].half && !m->win[i].regen) { m->win[i].regen = 1; cl_ws_schedule(c, m, &m->win[1 - i]); o += cl_win_add(c, &m->win[1 - i]); }
        l[t] = r[t] = o;
    }
}

/* ---------- LOOPING DELAY ---------- */
static void cl_loop_play(Clouds *c, ClModes *m, float *l, float *r, int n) {
    float xf = 64.f * c->k;                               /* kCrossfadeDuration */
    int32_t maxd = c->bsize - (int32_t)xf, size = n;
    m->ltapc += n;
    if (m->ltapc > maxd) { m->ltap = 0; m->ltapc = 0; m->lsync = 0; }
    if (c->trigger) { m->ltap = m->ltapc; m->ltapc = 0; m->lsync = (float)m->ltap > 128.f * c->k; m->lreset = m->lph; m->lph = 0.f; }
    float sm = cl_coef(0.00005f, c->k);
    if (!c->freeze) {
        for (int t = 0; t < n; t++) {
            size--;
            float target = m->lsync ? (float)m->ltap : c->position * (float)maxd;
            m->ldel += sm * (target - m->ldel);
            int32_t di = (c->head - 4 - size + c->bsize) << 12;
            di -= (int32_t)(m->ldel * 4096.f);
            float s = cl_read(c, di >> 12, (uint32_t)(di << 4) & 0xffff, 2);
            l[t] = r[t] = s;
        }
        m->lph = 0.f;
    } else {
        float lpt = c->position * (float)maxd * 15.f / 16.f + xf;
        float d = c->size, ldur = (0.01f + 0.99f * d * d * d) * (float)maxd;
        if (m->lsync) ldur = (float)m->ltap;
        if (lpt + ldur >= (float)maxd) lpt = (float)maxd - ldur;
        float inc = m->lsync ? 1.f : efs_exp2(c->pitch / 12.f);
        for (int t = 0; t < n; t++) {
            if (m->lph >= m->ldur || m->lph == 0.f) {
                if (m->lph >= m->ldur) m->lreset = m->ldur;
                if (m->lreset >= m->ldur) m->lreset = m->ldur;
                m->ltail0 = m->ldur - m->lreset + m->lpt;
                m->lph = 0.f;
                m->ltail = xf < xf * inc ? xf : xf * inc;
                m->lpt = lpt; m->ldur = ldur;
            }
            m->lph += inc;
            float gain = 1.f;
            if (m->ltail != 0.f) gain = efs_clamp(m->lph / m->ltail, 0.f, 1.f);
            int32_t di = (c->head - 4 + c->bsize) << 12;
            int32_t p = di - (int32_t)((m->ldur - m->lph + m->lpt) * 4096.f);
            float s = cl_read(c, p >> 12, (uint32_t)(p << 4) & 0xffff, 2) * gain;
            if (gain != 1.f) {
                int32_t q = di - (int32_t)((-m->lph + m->ltail0) * 4096.f);
                s += cl_read(c, q >> 12, (uint32_t)(q << 4) & 0xffff, 2) * (1.f - gain);
            }
            l[t] = r[t] = s;
        }
    }
}
static void cl_pitch_shift(Clouds *c, ClModes *m, float *l, float *r, int n, float ratio, float size) {
    float target = (128.f + (2047.f - 128.f) * size * size * size) * c->k;
    m->psize += 0.05f * (target - m->psize);                /* once per block, as on the module */
    for (int t = 0; t < n; t++) {
        m->psph += (1.f - ratio) / m->psize;
        if (m->psph >= 1.f) m->psph -= 1.f;
        if (m->psph <= 0.f) m->psph += 1.f;
        float tri = 2.f * (m->psph >= 0.5f ? 1.f - m->psph : m->psph);
        float a = m->psph * m->psize, b = a + m->psize * 0.5f;
        if (b >= m->psize) b -= m->psize;
        int w = m->psw;
        m->psl[w & (CL_PS - 1)] = cl_q16(l[t]); m->psr[w & (CL_PS - 1)] = cl_q16(r[t]);
        int ai = (int)a, bi = (int)b; float af = a - (float)ai, bf = b - (float)bi;
        #define PSR(buf, i, f) (buf[(w - (i)) & (CL_PS - 1)] + (buf[(w - (i) - 1) & (CL_PS - 1)] - buf[(w - (i)) & (CL_PS - 1)]) * (f))
        l[t] = PSR(m->psl, ai, af) * tri + PSR(m->psl, bi, bf) * (1.f - tri);
        r[t] = PSR(m->psr, ai, af) * tri + PSR(m->psr, bi, bf) * (1.f - tri);
        #undef PSR
        m->psw++;
    }
}
/* TEXTURE in STRETCH and LOOPING DELAY: low-pass to the left, high-pass to the right */
static void cl_tex_filters(Clouds *c, ClModes *m, float *l, float *r, int n) {
    float cut = c->texture, fb = c->feedback, s32 = 1.f / c->k;
    float lpc = 0.5f * efs_exp2((cut < 0.5f ? cut - 0.5f : 0.f) * 18.f);
    float hpc = 0.25f * efs_exp2((cut < 0.5f ? -0.5f : cut - 1.f) * 18.f);
    lpc = efs_clamp(lpc, 0.f, 0.499f); hpc = efs_clamp(hpc, 0.f, 0.499f);
    float q = 1.f + 3.f * (1.f - fb) * (0.5f - lpc);
    cl_svf_set(&m->lp[0], lpc * s32, q); m->lp[1].g = m->lp[0].g; m->lp[1].r = m->lp[0].r; m->lp[1].h = m->lp[0].h;
    cl_svf_set(&m->hp[0], hpc * s32, 1.f); m->hp[1].g = m->hp[0].g; m->hp[1].r = m->hp[0].r; m->hp[1].h = m->hp[0].h;
    for (int t = 0; t < n; t++) {
        l[t] = cl_svf_tick(&m->hp[0], cl_svf_tick(&m->lp[0], l[t], 1), 0);
        r[t] = cl_svf_tick(&m->hp[1], cl_svf_tick(&m->lp[1], r[t], 1), 0);
    }
}

/* ---------- SPECTRAL: shy_fft, 4096 points ---------- */
static void cl_fft_direct(float *in, float *out) {
    const int N = CL_FFT, P = 12;
    float *s, *d = out;
    for (int i = 0; i < N; i += 4) {
        int r0 = ((cl_bitrev[i & 0xff] << 8) | cl_bitrev[i >> 8]) >> (16 - P);
        int r1 = r0 + 2 * (N >> 2), r2 = r0 + (N >> 2), r3 = r0 + 3 * (N >> 2);
        d[1] = in[r0] - in[r1]; d[3] = in[r2] - in[r3];
        float a = in[r0] + in[r1], b = in[r2] + in[r3];
        d[0] = a + b; d[2] = a - b; d += 4;
    }
    s = out; d = in;
    for (int i = 0; i < N; i += 8) {
        float v;
        d[i] = s[i] + s[i + 4]; d[i + 4] = s[i] - s[i + 4];
        d[i + 2] = s[i + 2]; d[i + 6] = s[i + 6];
        v = (s[i + 5] - s[i + 7]) * 0.7071067811865476f;
        d[i + 1] = s[i + 1] + v; d[i + 3] = s[i + 1] - v;
        v = (s[i + 5] + s[i + 7]) * 0.7071067811865476f;
        d[i + 5] = v + s[i + 3]; d[i + 7] = v - s[i + 3];
    }
    for (int pass = 3; pass < P; pass++) {
        { float *tmp = s; s = d; d = tmp; }
        int n = 1 << pass, n2 = n >> 1;
        float sc = cl_fft_rot[(pass - 3) * 2], ss = cl_fft_rot[(pass - 3) * 2 + 1];
        for (int i = 0; i < N; i += n << 1) {
            float *s1r = s + i, *s2r = s1r + n, *dr = d + i, *di = dr + n;
            dr[0] = s1r[0] + s2r[0]; di[0] = s1r[0] - s2r[0];
            dr[n2] = s1r[n2]; di[n2] = s2r[n2];
            float *s1i = s1r + n2, *s2i = s1i + n;
            float c = sc, sn = ss;
            for (int j = 1; j < n2; j++) {
                float v = s2r[j] * c - s2i[j] * sn;
                dr[j] = s1r[j] + v; di[-j] = s1r[j] - v;
                v = s2r[j] * sn + s2i[j] * c;
                di[j] = v + s1i[j]; di[n - j] = v - s1i[j];
                float tmp = c * sc - sn * ss; sn = c * ss + sn * sc; c = tmp;
            }
        }
    }
    if (d != out) for (int i = 0; i < N; i++) out[i] = d[i];
}
static void cl_fft_inverse(float *in, float *out) {
    const int N = CL_FFT, P = 12;
    float *s = in, *d = out;
    for (int pass = P - 1; pass >= 3; --pass) {
        int n = 1 << pass, n2 = n >> 1;
        float sc = cl_fft_rot[(pass - 3) * 2], ss = cl_fft_rot[(pass - 3) * 2 + 1];
        for (int i = 0; i < N; i += n << 1) {
            float *sr = s + i, *si = sr + n, *d1r = d + i, *d2r = d1r + n;
            d1r[0] = sr[0] + si[0]; d2r[0] = sr[0] - si[0];
            d1r[n2] = sr[n2] * 2.f; d2r[n2] = si[n2] * 2.f;
            float *d1i = d1r + n2, *d2i = d1i + n;
            float c = sc, sn = ss;
            for (int j = 1; j < n2; j++) {
                d1r[j] = sr[j] + si[-j];
                d1i[j] = si[j] - si[n - j];
                float vr = sr[j] - si[-j], vi = si[j] + si[n - j];
                d2r[j] = vr * c + vi * sn;
                d2i[j] = vi * c - vr * sn;
                float tmp = c * sc - sn * ss; sn = c * ss + sn * sc; c = tmp;
            }
        }
        if (d == out) { s = out; d = in; } else { s = in; d = out; }
    }
    if (d == out) for (int i = 0; i < N; i++) out[i] = s[i];
    s = out; d = in;
    for (int i = 0; i < N; i += 8) {
        float vr, vi;
        d[i] = s[i] + s[i + 4]; d[i + 4] = s[i] - s[i + 4];
        d[i + 2] = s[i + 2] * 2.f; d[i + 6] = s[i + 6] * 2.f;
        d[i + 1] = s[i + 1] + s[i + 3]; d[i + 3] = s[i + 5] - s[i + 7];
        vr = s[i + 1] - s[i + 3]; vi = s[i + 5] + s[i + 7];
        d[i + 5] = (vr + vi) * 0.7071067811865476f; d[i + 7] = (vi - vr) * 0.7071067811865476f;
    }
    s = in; d = out;
    for (int i = 0; i < N; i += 4) {
        int r0 = ((cl_bitrev[i & 0xff] << 8) | cl_bitrev[i >> 8]) >> (16 - P);
        int r1 = r0 + 2 * (N >> 2), r2 = r0 + (N >> 2), r3 = r0 + 3 * (N >> 2);
        float b0 = s[0] + s[2], b2 = s[0] - s[2], b1 = s[1] * 2.f, b3 = s[3] * 2.f;
        d[r0] = b0 + b1; d[r1] = b0 - b1; d[r2] = b2 + b3; d[r3] = b2 - b3;
        s += 4;
    }
}

/* ---------- SPECTRAL: frame transformation ---------- */
static inline float cl_rsqrt(float x) {                  /* fast_rsqrt_carmack */
    union { float f; uint32_t u; } v; v.f = x; v.u = 0x5f3759dfu - (v.u >> 1);
    return v.f * (1.5f - x * 0.5f * v.f * v.f);
}
static inline uint16_t cl_atan2r(float y, float x, float *r) {
    float sq = x * x + y * y;
    if (sq == 0.f) { *r = 0.f; return 0; }
    float ri = cl_rsqrt(sq); *r = ri * sq;
    union { float f; uint32_t u; } ux, uy; ux.f = x; uy.f = y;
    uint32_t xs = ux.u & 0x80000000u, ys = uy.u & 0x80000000u, quad = ((~xs & ys) >> 29) | (xs >> 30);
    uint16_t a;
    x = x < 0.f ? -x : x; y = y < 0.f ? -y : y;
    uint32_t ix = (uint32_t)(x * ri * 512.f + 0.5f), iy = (uint32_t)(y * ri * 512.f + 0.5f);
    if (ix > 512) ix = 512; if (iy > 512) iy = 512;
    if (y > x) a = (uint16_t)(16384 - cl_atan_lut[ix]); else a = cl_atan_lut[iy];
    if (xs ^ ys) a = (uint16_t)-a;
    return (uint16_t)(a + (quad << 14));
}
static inline float cl_lerp(const float *t, float i) { int a = (int)i; float f = i - (float)a; return t[a] + (t[a + 1] - t[a]) * f; }
static const float CL_WARP[6][4] = {
    { 10.5882f, -14.8824f, 5.29412f, 0.0f }, { -7.3333f, 9.0f, -1.79167f, 0.125f }, { 0.0f, 0.0f, 1.0f, 0.0f },
    { 0.0f, 0.5f, 0.5f, 0.0f }, { -7.3333f, 9.5f, -2.416667f, 0.25f }, { -7.3333f, 9.5f, -2.416667f, 0.25f } };

static void cl_frame(Clouds *c, ClModes *m, float *fo, float *fi, float qz, float refresh, float warp, float prand) {
    const int S = CL_TSIZE, H = CL_FFT >> 1, NT = CL_TEXN;
    fo[0] = 0.f; fo[H] = 0.f;
    int glitch = m->gate_n > 0;
    float ratio = efs_exp2(c->pitch / 12.f);
    if (!c->freeze) {
        /* RectangularToPolar */
        for (int i = 1; i < S; i++) { uint16_t a = cl_atan2r(fo[H + i], fo[i], &fo[i]); m->dph[i] = (uint16_t)(a - m->ph[i]); m->ph[i] = a; }
        /* StoreMagnitudes */
        float idx = c->position * (float)(NT - 1); int ii = (int)idx; float fr = idx - (float)ii, ga = 1.f - fr, gb = fr;
        float *A = m->tex[ii], *B = m->tex[ii + (c->position == 1.f ? 0 : 1)];
        float fb = refresh; const float *x = fo;
        if (fb >= 0.5f) {
            fb = 2.f * (fb - 0.5f);
            if (fb < 0.5f) {
                ga *= 1.f - fb; gb *= 1.f - fb;
                for (int i = 0; i < S; i++) { float v = x[i]; A[i] += (v - A[i]) * ga; B[i] += (v - B[i]) * gb; }
            } else {
                float t = (fb - 0.5f) * 0.7f + 0.5f, gn = t - 0.5f; gn = gn * gn * 2.f + 0.5f;
                float na = ga * gn, nb = gb * gn, oa = 1.f - ga * (1.f - t), ob = 1.f - gb * (1.f - t);
                for (int i = 0; i < S; i++) { float v = x[i]; A[i] = A[i] * oa + v * na; B[i] = B[i] * ob + v * nb; }
            }
        } else {
            fb *= 2.f; fb *= fb;
            uint16_t th = (uint16_t)(fb * 65535.f);
            for (int i = 0; i < S; i++) {
                float v = x[i], g = (uint16_t)cl_rsample(m) <= th ? 1.f : 0.f;
                A[i] += (v - A[i]) * ga * g; B[i] += (v - B[i]) * gb * g;
            }
        }
    }
    float *temp = fo;
    {   /* ReplayMagnitudes */
        float idx = c->position * (float)(NT - 1); int ii = (int)idx; float fr = idx - (float)ii;
        float *A = m->tex[ii], *B = m->tex[ii + (c->position == 1.f ? 0 : 1)];
        for (int i = 0; i < S; i++) fi[i] = A[i] + (B[i] - A[i]) * fr;
    }
    {   /* WarpMagnitudes */
        float bw = 1.f / (float)S, f = 0.f, am = warp * 4.f; int ai = (int)am; float af = am - (float)ai, k[4];
        if (ai > 4) { ai = 4; af = 1.f; } if (ai < 0) { ai = 0; af = 0.f; }
        for (int i = 0; i < 4; i++) k[i] = CL_WARP[ai][i] + (CL_WARP[ai + 1][i] - CL_WARP[ai][i]) * af;
        for (int i = 1; i < S; i++) {
            f += bw;
            float wf = (k[3] + f * (k[2] + f * (k[1] + k[0] * f))) * (float)S;
            wf = efs_clamp(wf, 0.f, (float)(CL_FFT - 2));
            temp[i] = cl_lerp(fi, wf);
        }
    }
    {   /* ShiftMagnitudes */
        float *dst = fi, *tmp = &fi[S];
        if (ratio == 1.f) for (int i = 0; i < S; i++) tmp[i] = temp[i];
        else if (ratio > 1.f) {
            float ix = 1.f, inc = 1.f / ratio;
            for (int i = 1; i < S; i++) { tmp[i] = cl_lerp(temp, ix); ix += inc; }
        } else {
            for (int i = 0; i < S; i++) tmp[i] = 0.f;
            float ix = 1.f, inc = ratio;
            for (int i = 1; i < S; i++) {
                int a = (int)ix; float fr = ix - (float)a;
                tmp[a] += (1.f - fr) * temp[i]; tmp[a + 1] += fr * temp[i];
                ix += inc;
            }
        }
        for (int i = 0; i < S; i++) dst[i] = tmp[i];
    }
    if (glitch) {                                       /* AddGlitch */
        float *x = fi;
        switch (m->glitch_alg) {
        case 0: { float held = 0.f; for (int i = 0; i < S; i++) { if ((cl_rsample(m) & 15) == 0) held = x[i]; x[i] = held; held *= 1.01f; } break; }
        case 1: { float fac = 1.f + (float)(cl_rsample(m) & 7) / 4.f, src = 0.f;
                  for (int i = 0; i < S; i++) { src += fac; if (src >= (float)S) src = 0.f; x[i] = x[(int)src]; } break; }
        case 2: { int b = 0; for (int i = 1; i < S; i++) if (x[i] > x[b]) b = i; x[b] = 0.f;
                  b = 0; for (int i = 1; i < S; i++) if (x[i] > x[b]) b = i; x[b] *= 8.f; break; }
        default: for (int i = 0; i < S; i++) if ((cl_rsample(m) & 15) == 0) x[i] *= (float)i / 16.f; break;
        }
    }
    /* QuantizeMagnitudes */
    if (qz <= 0.48f) {
        float a = qz * 2.f, down = 0.5f * efs_exp2(-9.f * (1.f - a * a)) / (float)CL_FFT, up = 1.f / down;
        for (int i = 0; i < S; i++) fi[i] = up * (float)cl_toi(down * fi[i]);
    } else if (qz >= 0.52f) {
        float a = (qz - 0.52f) * 2.f, nm = fi[0];
        for (int i = 1; i < S; i++) if (fi[i] > nm) nm = fi[i];
        float inv = 1.f / (nm + 0.0001f);
        for (int i = 1; i < S; i++) { float x = fi[i] * inv, w = 4.f * x * (1.f - x) * (1.f - x) * (1.f - x); fi[i] = (x + (w - x) * a) * nm; }
    }
    {   /* SetPhases */
        for (int i = 0; i < S; i++) {
            m->sph[i] = m->ph[i];
            float dp = (float)m->dph[i] * ratio;
            m->ph[i] = (uint16_t)(m->ph[i] + (uint16_t)(uint32_t)dp);
        }
        float r = efs_clamp((prand - 0.05f) * 1.06f, 0.f, 1.f); r *= r;
        int32_t amt = (int32_t)(r * 32768.f);
        for (int i = 0; i < S; i++) m->sph[i] += (uint32_t)(((int32_t)cl_rsample(m) * amt) >> 14);
    }
    /* PolarToRectangular */
    for (int i = 1; i < S; i++) {
        uint16_t a = (uint16_t)(m->sph[i] & 0xffff); a >>= 6;
        float mag = fi[i];
        fi[i] = mag * cl_sin_lut[a + 256]; fi[H + i] = mag * cl_sin_lut[a];
    }
    for (int i = S; i < H; i++) fi[i] = fi[H + i] = 0.f;
    if (!glitch) m->glitch_alg = cl_rsample(m) & 3;
    fi[0] = 0.f; fi[H] = 0.f;
}
static void cl_stft_frame(Clouds *c, ClModes *m, float qz, float refresh, float warp, float prand) {   /* STFT::Buffer */
    if (m->ready == m->fdone) return;
    int sp = m->pptr;
    for (int i = 0; i < CL_FFT; i++) { m->fa[i] = cl_swin[i] * (float)m->ana[sp]; if (++sp >= CL_STB) sp -= CL_STB; }
    cl_fft_direct(m->fa, m->fb);
    cl_frame(c, m, m->fb, m->fa, qz, refresh, warp, prand);
    cl_fft_inverse(m->fa, m->fb);
    int dp = m->pptr;
    const float iw = 1.f / (float)(CL_FFT * CL_FFT / CL_HOP >> 1);
    for (int i = 0; i < CL_FFT; i++) {
        int32_t x = cl_toi(m->fb[i] * cl_swin[i] * iw);
        if (i < CL_FFT - CL_HOP) x += m->syn[dp];
        m->syn[dp] = cl_clip16(x);
        if (++dp >= CL_STB) dp -= CL_STB;
    }
    ++m->fdone;
    m->pptr += CL_HOP; if (m->pptr >= CL_STB) m->pptr -= CL_STB;
}
static void cl_spectral(Clouds *c, ClModes *m, const float *in, float *l, float *r, int n) {
    float qz = c->texture, refresh = 0.01f + 0.99f * c->density;
    float w = c->size - 0.5f, warp = 4.f * w * w * w + 0.5f;
    float pr = c->density - 0.5f; pr *= pr * 4.2f; pr -= 0.05f; pr = efs_clamp(pr, 0.f, 1.f);
    for (int t = 0; t < n; t++) {                       /* STFT::Process */
        m->ana[m->bptr] = cl_clip16(cl_toi(in[t] * 32768.f));
        l[t] = r[t] = (float)m->syn[m->bptr] / 16384.f;
        if (++m->bptr >= CL_STB) m->bptr -= CL_STB;
        if (++m->bfill >= CL_HOP) { m->bfill -= CL_HOP; ++m->ready; }
    }
    if (m->gate_n > 0) m->gate_n -= n;
    while (m->ready != m->fdone) cl_stft_frame(c, m, qz, refresh, warp, pr);
}
#endif

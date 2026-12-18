/* EFOS HALL: the send reverb HALL, a port of Galactic by Chris Johnson / Airwindows (2016, MIT license):
 * a vibrato pre-delay, then three blocks of four delays mixed by a Householder-style matrix, the left and
 * right feedback crossed (so a mono send comes out stereo), low-pass before and after.
 * The algorithm, delay lengths and parameter curves are Galactic's own; like the original it does not
 * rescale its delays below 88.2 kHz. Differences: float instead of double, no output dither, mono in.
 * Knobs: SIZE (Bigness), DECAY (1 - Replace), TONE (Brightness), MOD (Detune). Fully wet (the send).
 * Memory: slices of the send's stereo delay buffer. */
#ifndef EFS_HALL_H
#define EFS_HALL_H
#include "efs_math.h"

enum { HL_I, HL_J, HL_K, HL_L, HL_A, HL_B, HL_C, HL_D, HL_E, HL_F, HL_G, HL_H, HL_M, HL_N };
static const int HL_LEN[HL_N] = { 6480, 3660, 1720, 680, 9700, 6000, 2320, 940, 15220, 8460, 4540, 3200, 3111 };
static const float HL_BASE[12] = { 3407.f, 1823.f, 859.f, 331.f, 4801.f, 2909.f, 1153.f, 461.f, 7607.f, 4217.f, 2269.f, 1597.f };

typedef struct {
    float *a[2][HL_N];
    int   cnt[HL_N], dly[HL_N];
    float iirA[2], iirB[2], fb[2][4], lastRef[2][7];
    float vibM, oldfpd; uint32_t fpd;
    float regen, attenuate, lowpass, drift, ret;
    int   cycle, cycleEnd, ok; float rate;
} Hall;

static void hall_init(Hall *h, float *bl, float *br, int n, float rate) {
    for (int c = 0; c < 2; c++) {
        float *b = c ? br : bl; int u = 0;
        for (int i = 0; i < HL_N; i++) { h->a[c][i] = b + u; u += HL_LEN[i]; }
        for (int i = 0; i < u && i < n; i++) b[i] = 0.f;
        h->iirA[c] = h->iirB[c] = 0.f;
        for (int i = 0; i < 4; i++) h->fb[c][i] = 0.f;
        for (int i = 0; i < 7; i++) h->lastRef[c][i] = 0.f;
    }
    for (int i = 0; i < HL_N; i++) h->cnt[i] = 1;
    h->cycle = 0; h->vibM = 3.f; h->oldfpd = 429496.7295f; h->fpd = 0x9E3779B9u;
    int ce = (int)(rate / 44100.f); h->cycleEnd = ce < 1 ? 1 : ce > 4 ? 4 : ce;
    h->rate = rate; h->ok = 1;
}

/* size, decay, tone, mod 0..1 (Galactic: D, 1 - A, B, C) */
static void hall_set(Hall *h, float size, float decay, float tone, float mod, float ret) {
    float A = 1.f - decay, B = tone, C = mod, D = size;
    float os = h->rate / 44100.f;
    h->regen = 0.0625f + (1.f - A) * 0.0625f;
    h->attenuate = (1.f - (h->regen / 0.125f)) * 1.333f;
    float lp = 1.00001f - (1.f - B); h->lowpass = lp * lp / efs_sqrt(os);
    h->drift = C * C * C * 0.001f;
    float sz = D * 1.77f + 0.1f;
    for (int i = 0; i < 12; i++) h->dly[i] = (int)(HL_BASE[i] * sz);
    h->dly[HL_M] = 256;
    h->ret = ret;
}

#define HL_STEP(i) do { h->cnt[i]++; if (h->cnt[i] < 0 || h->cnt[i] > h->dly[i]) h->cnt[i] = 0; } while (0)
#define HL_RD(c, i) (h->a[c][i][h->cnt[i] - ((h->cnt[i] > h->dly[i]) ? h->dly[i] + 1 : 0)])

static inline void hall_tick(Hall *h, float in, float *L, float *R) {
    float s[2] = { in, in };
    for (int c = 0; c < 2; c++) if (s[c] < 1.18e-23f && s[c] > -1.18e-23f) s[c] = (float)h->fpd * 1.18e-17f;
    h->vibM += h->oldfpd * h->drift;
    if (h->vibM > 6.2831853f) { h->vibM = 0.f; h->oldfpd = 0.4294967295f + (float)h->fpd * 0.0000000000618f; }
    for (int c = 0; c < 2; c++) h->a[c][HL_M][h->cnt[HL_M]] = s[c] * h->attenuate;
    HL_STEP(HL_M);
    int dm = h->dly[HL_M];
    for (int c = 0; c < 2; c++) {                              /* the pre-delay with vibrato, the right channel a quarter cycle on */
        float off = (efs_sin2pi(h->vibM * 0.15915494f + (c ? 0.25f : 0.f)) + 1.f) * 127.f;
        int w = h->cnt[HL_M] + (int)off; float fr = off - (float)(int)off;
        float *m = h->a[c][HL_M];
        float y = m[w - ((w > dm) ? dm + 1 : 0)] * (1.f - fr);
        y += m[w + 1 - ((w + 1 > dm) ? dm + 1 : 0)] * fr;
        h->iirA[c] = h->iirA[c] * (1.f - h->lowpass) + y * h->lowpass; s[c] = h->iirA[c];
    }
    h->cycle++;
    if (h->cycle == h->cycleEnd) {
        for (int c = 0; c < 2; c++) {                          /* the feedback is crossed: left gets the right's, and back */
            float *f = h->fb[1 - c];
            h->a[c][HL_I][h->cnt[HL_I]] = s[c] + f[0] * h->regen;
            h->a[c][HL_J][h->cnt[HL_J]] = s[c] + f[1] * h->regen;
            h->a[c][HL_K][h->cnt[HL_K]] = s[c] + f[2] * h->regen;
            h->a[c][HL_L][h->cnt[HL_L]] = s[c] + f[3] * h->regen;
        }
        HL_STEP(HL_I); HL_STEP(HL_J); HL_STEP(HL_K); HL_STEP(HL_L);
        for (int c = 0; c < 2; c++) {
            float oI = HL_RD(c, HL_I), oJ = HL_RD(c, HL_J), oK = HL_RD(c, HL_K), oL = HL_RD(c, HL_L);
            h->a[c][HL_A][h->cnt[HL_A]] = oI - (oJ + oK + oL);
            h->a[c][HL_B][h->cnt[HL_B]] = oJ - (oI + oK + oL);
            h->a[c][HL_C][h->cnt[HL_C]] = oK - (oI + oJ + oL);
            h->a[c][HL_D][h->cnt[HL_D]] = oL - (oI + oJ + oK);
        }
        HL_STEP(HL_A); HL_STEP(HL_B); HL_STEP(HL_C); HL_STEP(HL_D);
        for (int c = 0; c < 2; c++) {
            float oA = HL_RD(c, HL_A), oB = HL_RD(c, HL_B), oC = HL_RD(c, HL_C), oD = HL_RD(c, HL_D);
            h->a[c][HL_E][h->cnt[HL_E]] = oA - (oB + oC + oD);
            h->a[c][HL_F][h->cnt[HL_F]] = oB - (oA + oC + oD);
            h->a[c][HL_G][h->cnt[HL_G]] = oC - (oA + oB + oD);
            h->a[c][HL_H][h->cnt[HL_H]] = oD - (oA + oB + oC);
        }
        HL_STEP(HL_E); HL_STEP(HL_F); HL_STEP(HL_G); HL_STEP(HL_H);
        for (int c = 0; c < 2; c++) {
            float oE = HL_RD(c, HL_E), oF = HL_RD(c, HL_F), oG = HL_RD(c, HL_G), oH = HL_RD(c, HL_H);
            float *f = h->fb[c];
            f[0] = oE - (oF + oG + oH); f[1] = oF - (oE + oG + oH);
            f[2] = oG - (oE + oF + oH); f[3] = oH - (oE + oF + oG);
            float x = (oE + oF + oG + oH) / 8.f, *r = h->lastRef[c];
            if (h->cycleEnd == 4) { r[0] = r[4]; r[2] = (r[0] + x) / 2; r[1] = (r[0] + r[2]) / 2; r[3] = (r[2] + x) / 2; r[4] = x; }
            else if (h->cycleEnd == 3) { r[0] = r[3]; r[2] = (r[0] + r[0] + x) / 3; r[1] = (r[0] + x + x) / 3; r[3] = x; }
            else if (h->cycleEnd == 2) { r[0] = r[2]; r[1] = (r[0] + x) / 2; r[2] = x; }
            else r[0] = x;
        }
        h->cycle = 0;
    }
    for (int c = 0; c < 2; c++) {
        float x = h->lastRef[c][h->cycle];
        h->iirB[c] = h->iirB[c] * (1.f - h->lowpass) + x * h->lowpass; s[c] = h->iirB[c];
    }
    h->fpd ^= h->fpd << 13; h->fpd ^= h->fpd >> 17; h->fpd ^= h->fpd << 5;   /* Galactic's noise source, also its drift seed */
    *L = s[0] * h->ret; *R = s[1] * h->ret;
}
#undef HL_STEP
#undef HL_RD
#endif

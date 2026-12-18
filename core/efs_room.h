/* EFOS ROOM: the send reverb ROOM, a port of Freeverb by Jezar at Dreampoint (June 2000, public domain):
 * 8 parallel low-pass-feedback combs and 4 series allpasses per channel, the right channel 23 samples wider.
 * Tunings, gains and scalings are Freeverb's own (given at 44.1 kHz, scaled to the running rate).
 * Knobs: SIZE (Freeverb's room size), DAMP, TONE (on the input: low-pass < open > high-pass, as on PLATE), WIDTH.
 * Mono in (the send), stereo out. Memory: slices of the send's stereo delay buffer. */
#ifndef EFS_ROOM_H
#define EFS_ROOM_H
#include "efs_math.h"

#define RM_COMBS 8
#define RM_APS 4
static const int RM_COMB[RM_COMBS] = { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 };
static const int RM_AP[RM_APS] = { 556, 441, 341, 225 };
#define RM_SPREAD 23
#define RM_FIXEDGAIN 0.015f
#define RM_SCALEWET 3.f
#define RM_SCALEDAMP 0.4f
#define RM_SCALEROOM 0.28f
#define RM_OFFSETROOM 0.7f

typedef struct {
    float *cb[2][RM_COMBS], *ab[2][RM_APS];
    int   cl[2][RM_COMBS], al[2][RM_APS], ci[2][RM_COMBS], ai[2][RM_APS];
    float cf[2][RM_COMBS];                 /* comb filter stores */
    float fb, d1, d2, wet1, wet2, gain, rate;
    float tlc, thc, tl1, tl2, th1, th2;    /* TONE on the input */
    int   ok;
} Room;

/* the buffers come out of two float arrays of n each (left, right) */
static void room_init(Room *r, float *bl, float *br, int n, float rate) {
    float k = rate / 44100.f; int u[2] = { 0, 0 };
    for (int c = 0; c < 2; c++) {
        float *b = c ? br : bl;
        for (int i = 0; i < RM_COMBS; i++) {
            int len = (int)((float)(RM_COMB[i] + (c ? RM_SPREAD : 0)) * k + 0.5f); if (len < 1) len = 1;
            if (u[c] + len > n) len = n - u[c];
            r->cb[c][i] = b + u[c]; r->cl[c][i] = len; r->ci[c][i] = 0; r->cf[c][i] = 0.f; u[c] += len;
        }
        for (int i = 0; i < RM_APS; i++) {
            int len = (int)((float)(RM_AP[i] + (c ? RM_SPREAD : 0)) * k + 0.5f); if (len < 1) len = 1;
            if (u[c] + len > n) len = n - u[c];
            r->ab[c][i] = b + u[c]; r->al[c][i] = len; r->ai[c][i] = 0; u[c] += len;
        }
        for (int i = 0; i < u[c]; i++) b[i] = 0.f;
    }
    r->tl1 = r->tl2 = r->th1 = r->th2 = 0.f;
    r->rate = rate; r->ok = 1;
}

/* size, damp, width 0..1; freeze (Freeverb's mode): the tail holds and nothing new comes in */
static void room_set(Room *r, float size, float damp, float width, float ret, int freeze) {
    r->fb = freeze ? 1.f : size * RM_SCALEROOM + RM_OFFSETROOM;
    r->d1 = freeze ? 0.f : damp * RM_SCALEDAMP; r->d2 = 1.f - r->d1;
    r->gain = freeze ? 0.f : RM_FIXEDGAIN;
    float wet = RM_SCALEWET * ret / 3.f * 2.f; /* Freeverb's initial wet (1/3 of its scale), x2: as loud as PLATE and SPRING */
    r->wet1 = wet * (width * 0.5f + 0.5f); r->wet2 = wet * ((1.f - width) * 0.5f);
}

static inline void room_tick(Room *r, float in, float *L, float *R) {
    float x = in;
    if (r->tlc > 0.f) { r->tl1 += r->tlc * (x - r->tl1); r->tl2 += r->tlc * (r->tl1 - r->tl2); x = r->tl2; }
    if (r->thc > 0.f) { r->th1 += r->thc * (x - r->th1); x -= r->th1; r->th2 += r->thc * (x - r->th2); x -= r->th2; }
    float input = (x + x) * r->gain, o[2];
    for (int c = 0; c < 2; c++) {
        float acc = 0.f;
        for (int i = 0; i < RM_COMBS; i++) {
            float *b = r->cb[c][i]; int j = r->ci[c][i];
            float y = b[j];
            r->cf[c][i] = y * r->d2 + r->cf[c][i] * r->d1;
            b[j] = input + r->cf[c][i] * r->fb;
            if (++j >= r->cl[c][i]) j = 0; r->ci[c][i] = j;
            acc += y;
        }
        for (int i = 0; i < RM_APS; i++) {
            float *b = r->ab[c][i]; int j = r->ai[c][i];
            float bo = b[j], y = -acc + bo;
            b[j] = acc + bo * 0.5f;
            if (++j >= r->al[c][i]) j = 0; r->ai[c][i] = j;
            acc = y;
        }
        o[c] = acc;
    }
    *L = o[0] * r->wet1 + o[1] * r->wet2;
    *R = o[1] * r->wet1 + o[0] * r->wet2;
}
#endif

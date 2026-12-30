/* EFOS stutter: per-track stutter and master repeat, with a modulation that always runs over the repeats.
 * Every unit records its input into a ring buffer. A held pad arms the unit; it starts on the next 1/16
 * (at once when stopped), records one slice from there and repeats it. Each repeat is shaped by an
 * envelope and an LFO, each driving a destination (filters, pitch through the read speed, volume, pan).
 * Included once by efs_core.c after efs_fx.h. No allocation: buffers are static. */
#ifndef EFS_STUTTER_H
#define EFS_STUTTER_H
#include "efs_fx.h"

#define ST_BUF 262144                    /* per channel, power of two: ~5.4 s at 48 kHz */
#define ST_MASK (ST_BUF - 1)
#define ST_LENS 10
#define ST_LFO_RATES 8
#define ST_DESTS 8

/* repeat lengths in 16th notes: 1/128 1/64 1/32 1/16 1/8T 1/8 3/16 1/4 1/2 1 bar */
static const float ST_LEN16[ST_LENS] = { 0.125f, 0.25f, 0.5f, 1.f, 4.f / 3.f, 2.f, 3.f, 4.f, 8.f, 16.f };
/* STUTTER LFO speed: one cycle per repeat (left), else its period in 16ths: 1 bar 1/2 1/4 1/8 1/16 1/32 1/64 */
static const float ST_LFO16[ST_LFO_RATES] = { 0.f, 16.f, 8.f, 4.f, 2.f, 1.f, 0.5f, 0.25f };
enum { ST_LP_OPEN, ST_LP_CLOSE, ST_HP_OPEN, ST_BP_SWEEP, ST_PITCH_DOWN, ST_PITCH_UP, ST_VOLUME, ST_PAN };
enum { ST_OFF, ST_ARMED, ST_ON, ST_RELEASE };

/* shared settings, worked out once per block */
static int st_playing;                   /* set by the core: releases wait for the grid only while playing */

typedef struct {
    int   edest, ldest, pans;            /* the ENV's and the LFO's destination; pans: one of them moves the pan */
    float edepth, ldepth, lper;          /* depths; lper: LFO period in samples, 0 = one cycle per repeat */
    float snap, mix, glitch, varc;      /* varc: VAR.C, bipolar -1..1: left = slower clock (longer repeats), right = faster; how far = how often */
    float step;                          /* samples per 16th */
    int   ramp;                          /* RAMP: how many times the repeat halves over the stutter, 0..3 */
    float fade;                          /* 1 / samples of the 10 ms in / out fade */
    float sweep, rise;                   /* REPEAT pads: samples to move the LFO DEST from 0 to full / to fade in from silence, 0 = off */
    int   rq, sq;                        /* the RISE / SWEEP pad (1..4, 0 = off): a PROB stutter uses them as parts of its own length */
} StP;

typedef struct {
    float *bl, *br;                      /* br = 0 for a mono unit */
    int   want, state, rev_pad, rp;      /* rev_pad: master REVERSE plays the last slice backwards; rp: started by a REPEAT pad (SWEEP) */
    int   relq;                          /* let go while playing: the release waits for the next 16th */
    int   held, auto16;                  /* a held pad; 16ths left of an automatic stutter (AUTO) */
    int   nr, fire;                      /* nr: NOTE REPEAT (a REPEAT pad, Lef 15 nov): the engine is struck again on every repeat and the
                                            live track passes through (FX tails stay); fire: strike now (2 = only if this 16th had no hit) */
    int   left;                          /* samples left of a CHAOS glitch, 0 = none */
    float span;                          /* samples the sweep over the whole stutter takes */
    float tail;                          /* 1 = fade out towards the end (AUTO and CHAOS) */
    float len16;                         /* base length in 16ths */
    int   wpos, start, filled;
    float t, cur, off, act, env_b_t;
    long  el, swel;                      /* swel: samples since the RISE / SWEEP (re)started */
    int   halves, rev, skip, fcnt, fdst, vmute;   /* vmute: repeats VAR.C leaves silent (a slower clock) */   /* fdst: the filter the modulation drives now, -1 = none */
    float rate, gain, pan;
    Svf   f[2];
    uint32_t rng;
} Stut;

static inline float st_rnd(uint32_t *s) { uint32_t x = *s; x ^= x << 13; x ^= x >> 17; x ^= x << 5; *s = x; return (float)(x >> 8) * (1.f / 16777216.f); }

static void stut_clear(Stut *s) {
    s->state = ST_OFF; s->act = 0.f; s->want = 0; s->relq = 0; s->left = 0; s->tail = 0.f;
    for (int c = 0; c < 2; c++) { s->f[c].ic1 = s->f[c].ic2 = 0.f; }
}

static inline int st_len_index(float v) { int i = (int)(v * (float)ST_LENS); return i < 0 ? 0 : (i >= ST_LENS ? ST_LENS - 1 : i); }

/* k: RAMP, ENV DEST, ENV DEPTH, GLITCH, SNAP, MIX (the knobs after LENGTH); l: LFO DEPTH, SPEED, DEST */
static inline int st_dest(float v) { int d = (int)(v * (float)ST_DESTS); return d < 0 ? 0 : (d >= ST_DESTS ? ST_DESTS - 1 : d); }
static void stut_update(StP *p, const float *k, const float *l, float sr, float bpm) {
    p->edest = st_dest(k[1]); p->ldest = st_dest(l[2]);
    p->edepth = 0.f; p->ldepth = l[0];   /* the ENV is gone; its depth slot k[2] is now VAR.C (Lef 13 nov) */
    p->varc = k[2] * 2.f - 1.f; if (p->varc > -0.02f && p->varc < 0.02f) p->varc = 0.f;   /* 0 in the middle */
    p->pans = (p->edest == ST_PAN && p->edepth > 0.f) || (p->ldest == ST_PAN && p->ldepth > 0.f);
    p->snap = k[4]; p->mix = k[5];
    p->step = sr * 60.f / (bpm * 4.f);
    int r = (int)(l[1] * (float)ST_LFO_RATES); if (r >= ST_LFO_RATES) r = ST_LFO_RATES - 1; if (r < 0) r = 0;
    p->lper = ST_LFO16[r] * p->step;
    /* RAMP: 0..3 steps, each halving the repeat, spread evenly over the stutter; never faster than 1/64 (Lef 13 nov) */
    p->ramp = (int)(k[0] * 3.f + 0.5f); if (p->ramp < 0) p->ramp = 0; if (p->ramp > 3) p->ramp = 3;
    p->glitch = k[3];
    p->fade = 1.f / (0.01f * sr);
}

/* called on every 16th of the master clock (and right away when stopped) */
static void stut_start(Stut *s, const StP *p) {
    if (s->relq) { s->relq = 0; if (!s->want && s->state == ST_ON) s->state = ST_RELEASE; }   /* on and off on the grid */
    if (s->state != ST_ARMED) return;
    s->state = ST_ON; s->el = 0; s->swel = 0; s->t = 0.f; s->halves = 0; s->skip = 0; s->vmute = 0;
    /* a stutter of known length (AUTO) sweeps over exactly that length and fades out; a held one over a bar */
    s->tail = s->auto16 > 0 && !s->held ? 1.f : 0.f;
    s->span = (s->tail > 0.f ? (float)s->auto16 : 16.f) * p->step;
    s->cur = s->len16 * p->step;
    if (s->tail > 0.f) while (s->cur > s->span * 0.5f && s->cur > 16.f) s->cur *= 0.5f;   /* at least two repeats; halving keeps it on the grid */
    if (s->cur > (float)(ST_BUF - 2)) s->cur = (float)(ST_BUF - 2);
    if (s->cur < 16.f) s->cur = 16.f;
    s->f[0].ic1 = s->f[0].ic2 = s->f[1].ic1 = s->f[1].ic2 = 0.f;
    if (s->rev_pad) {                    /* the slice that just played, backwards */
        s->start = (s->wpos - (int)s->cur) & ST_MASK; s->filled = (int)s->cur; s->rev = 1; s->off = s->cur - 1.f;
    } else {
        s->start = s->wpos; s->filled = 0; s->rev = 0; s->off = 0.f;
    }
    s->fcnt = 0;
    s->fire = s->nr && !s->rev_pad;
}

/* a CHAOS glitch: starts on the hit itself, lasts one step of the track (swing included), at least two repeats */
static void stut_hit(Stut *s, const StP *p, float steplen) {
    if (s->state != ST_OFF || s->held || s->auto16 > 0) return;
    s->state = ST_ARMED; s->auto16 = 0;
    stut_start(s, p);
    s->tail = 1.f; s->span = steplen;
    s->cur = s->len16 * p->step; if (s->cur > steplen * 0.5f) s->cur = steplen * 0.5f;
    if (s->cur < 16.f) s->cur = 16.f;
    s->left = (int)steplen; s->want = 0;
}

/* pressed just after a 16th: start on that 16th, from the audio already recorded, so the hit is caught */
static void stut_start_back(Stut *s, const StP *p, int back) {
    if (s->state != ST_ARMED || s->rev_pad) return;
    stut_start(s, p);
    if (back <= 0) return;
    if (s->fire) s->fire = 2;           /* NOTE REPEAT: strike late only when that 16th had no hit of its own */
    s->start = (s->wpos - back) & ST_MASK; s->filled = back; s->el = back;
    float t = (float)back; while (t >= s->cur) t -= s->cur;
    s->t = t; s->off = t;
}

static inline void stut_set(Stut *s, int on) {
    s->want = on != 0;
    if (s->want && (s->state == ST_OFF || s->state == ST_RELEASE)) s->state = ST_ARMED;
    if (!s->want && (s->state == ST_ARMED)) s->state = ST_OFF;
    if (!s->want && s->state == ST_ON) { if (st_playing) s->relq = 1; else s->state = ST_RELEASE; }
}

/* the length the next repeat should have, with RAMP */
static inline float st_next_len(const Stut *s, const StP *p) {
    if (s->left > 0) { float c = s->len16 * p->step, h = s->span * 0.5f; if (c > h) c = h; return c < 16.f ? 16.f : c; }   /* a CHAOS glitch keeps its fitted length */
    float l = s->len16;
    if (s->tail > 0.f) { float h = s->span * 0.5f / p->step; while (l > h && l > 0.13f) l *= 0.5f; }   /* AUTO: halved until two repeats fit, then RAMP as well (Lef 13 nov) */
    if (p->ramp > 0 && s->span > 0.f) {   /* step h of ramp+1 equal parts; the change waits for a repeat boundary, so it stays on the grid */
        int h = (int)((float)s->el * (float)(p->ramp + 1) / s->span); if (h > p->ramp) h = p->ramp;
        while (h-- > 0 && l > 0.26f) l *= 0.5f;
    }
    if (l < 0.125f) l = 0.125f;
    float n = l * p->step;
    return n > (float)(ST_BUF - 2) ? (float)(ST_BUF - 2) : (n < 16.f ? 16.f : n);
}

/* NOTE REPEAT velocity: no swell any more (RISE became SWEEP UP, Lef 6 dec) */
static inline float st_nr_vel(const Stut *s, const StP *p) { (void)s; (void)p; return 1.f; }

static inline float st_read(const float *b, int start, float o) {
    int i = (int)o; float fr = o - (float)i;
    float a = b[(start + i) & ST_MASK], c = b[(start + i + 1) & ST_MASK];
    return a + (c - a) * fr;
}

/* one sample; x[0] (and x[1] for a stereo unit) are replaced in place */
static inline void stut_tick(Stut *s, const StP *p, float *x, int ch, float sr) {
    /* record: freely while idle, one contiguous slice while repeating */
    if (s->state == ST_ON) {
        if (s->filled < ST_BUF - 2 && (float)s->filled < s->cur + 2.f && !s->rev_pad) {
            int w = (s->start + s->filled) & ST_MASK;
            s->bl[w] = x[0]; if (ch > 1) s->br[w] = x[1];
            s->filled++;
        }
        s->wpos = (s->start + s->filled) & ST_MASK;
        if (s->rev_pad) s->wpos = (s->start + (int)s->cur) & ST_MASK;
    } else {
        s->bl[s->wpos] = x[0]; if (ch > 1) s->br[s->wpos] = x[1];
        s->wpos = (s->wpos + 1) & ST_MASK;
    }
    if (s->left > 0 && --s->left == 0 && s->state == ST_ON && !s->held) s->state = ST_RELEASE;   /* a CHAOS glitch ends after its step */
    float target = s->state == ST_ON ? 1.f : 0.f;
    if (s->act < target) { s->act += p->fade; if (s->act > 1.f) s->act = 1.f; }
    else if (s->act > target) { s->act -= p->fade; if (s->act <= 0.f) { s->act = 0.f; if (s->state == ST_RELEASE) { s->state = ST_OFF; s->nr = 0; } } }
    if (s->act <= 0.f) return;

    /* repeat boundary: next length, BREAK (reverse, skip) */
    if (s->t >= s->cur) {
        s->t -= s->cur;
        s->skip = 0;
        int muted = 0;
        if (s->vmute > 0) { s->vmute--; s->skip = 1; muted = 1; }   /* a silent slot of a slower clock keeps its length */
        if (s->halves > 0) s->halves--;
        else if (!muted) {
            s->cur = st_next_len(s, p);
            s->rev = s->rev_pad;
            float r = st_rnd(&s->rng);
            if (r < p->glitch * 0.55f) s->rev = !s->rev;                    /* BREAK: only reverse and skip; RAMP alone changes the length (Lef 13 nov) */
            else if (r < p->glitch * 0.9f) s->skip = 1;   /* full: 9 of 10 repeats broken */
            /* VAR.C: now and then this repeat's slot gets another clock. Faster = the slot split in 2 (or 4) repeats;
               slower = this repeat plays and the next 1 (or 3) stay silent. Both fill whole slots: never off the grid */
            float va = p->varc < 0.f ? -p->varc : p->varc;
            if (va > 0.f && st_rnd(&s->rng) < va * 0.7f) {
                int big = va > 0.7f && st_rnd(&s->rng) < 0.5f;
                if (p->varc > 0.f) { float n = s->cur * (big ? 0.25f : 0.5f); if (n >= 16.f) { s->cur = n; s->halves = big ? 3 : 1; } }   /* faster */
                else s->vmute = big ? 3 : 1;                                                                                     /* slower */
            }
        }
        s->off = s->rev ? s->cur - 1.f : 0.f;
        if (s->nr && !s->skip && s->state == ST_ON) s->fire = 1;   /* NOTE REPEAT: BREAK skip and a slower VAR.C slot leave this strike out */
    }

    /* ENV: a one-shot over each repeat, its fall as tight as SNAP; LFO: a sine that starts with the stutter,
       one cycle per repeat or on the clock. Each drives its own destination; two on a filter add up on one filter */
    float ph = s->t / s->cur, sn = p->snap;
    float fd = 0.03f + 0.97f * (1.f - sn);
    float ep = 1.f - ph / fd; if (ep < 0.f) ep = 0.f; ep *= ep;
    float lph = p->lper > 0.f ? (float)s->el / p->lper : ph; lph -= (float)(int)lph;
    float lm = 0.5f - 0.5f * efs_sin2pi(lph + 0.25f);
    float eb = (float)s->el / s->span; if (eb > 1.f) eb = 1.f;
    float mv[ST_DESTS] = { 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f }, on[ST_DESTS] = { 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f };
    if (p->edepth > 0.f) { mv[p->edest] += p->edepth * ep; on[p->edest] = 1.f; }
    if (p->ldepth > 0.f) { mv[p->ldest] += p->ldepth * lm; on[p->ldest] = 1.f; }
    /* RISE / SWEEP: a held REPEAT over 1/4 .. 4 bars; a PROB stutter over parts of its own length: RISE 1/8 .. 1/2 of it,
       SWEEP 1/4 .. all of what is left after the RISE (Lef 22 nov) */
    int au = !s->rp && s->tail > 0.f && s->left <= 0;
    float rT = s->rp ? p->rise : au && p->rq > 0 ? s->span * 0.125f * (float)p->rq : 0.f;
    float sT = s->rp ? p->sweep : au && p->sq > 0 ? (s->span - rT) * 0.25f * (float)p->sq : 0.f;
    int swon = rT > 0.f || sT > 0.f;
    if (swon) { float sw;   /* SWEEP UP 0 > open over rT, then SWEEP DOWN open > closed over sT; only DOWN starts open; only UP stays open (Lef 6 dec) */
        if (rT > 0.f && (float)s->swel < rT) sw = (float)s->swel / rT;
        else if (sT > 0.f) { sw = 1.f - ((float)s->swel - rT) / sT; if (sw < 0.f) sw = 0.f; if (sw > 1.f) sw = 1.f; }
        else sw = 1.f;
        mv[p->ldest] += sw; on[p->ldest] = 1.f; }
    float dmax = p->edepth > p->ldepth ? p->edepth : p->ldepth;
    s->rate = 1.f; s->pan = 0.f;
    s->gain = 1.f - 0.6f * dmax * eb;    /* the repeats fade: up to -8 dB over the stutter */
    if (!s->nr) s->gain *= 1.f - sn * (1.f - ep);                   /* SHAPE: each repeat strikes and dies, fully tight at the top (a NOTE REPEAT has the engine's own envelope) */
    if (s->left > 0) s->gain *= 1.f - 0.8f * eb * eb;              /* a CHAOS glitch fades out towards its end; PROB stutters play at full level */
    if (on[ST_PITCH_DOWN] > 0.f) s->rate *= 1.f - 0.95f * efs_clamp(mv[ST_PITCH_DOWN], 0.f, 1.f);
    if (on[ST_PITCH_UP] > 0.f) s->rate *= efs_exp2(2.f * mv[ST_PITCH_UP]);
    if (on[ST_VOLUME] > 0.f) s->gain *= 1.f - efs_clamp(mv[ST_VOLUME], 0.f, 1.f);
    if (on[ST_PAN] > 0.f) s->pan = efs_clamp(mv[ST_PAN] * 2.f - (p->edest == ST_PAN ? p->edepth : 0.f) - (p->ldest == ST_PAN ? p->ldepth : 0.f) - (swon && p->ldest == ST_PAN ? 0.5f : 0.f), -1.f, 1.f);
    int fdst = p->edepth > 0.f && p->edest <= ST_BP_SWEEP ? p->edest : (p->ldepth > 0.f || swon) && p->ldest <= ST_BP_SWEEP ? p->ldest : -1;
    s->fdst = fdst;
    if (fdst >= 0 && (s->fcnt++ & 7) == 0) {     /* filters follow every 8 samples, fast enough for 1/128 */
        float m = efs_clamp(mv[ST_LP_OPEN] + mv[ST_LP_CLOSE] + mv[ST_HP_OPEN] + mv[ST_BP_SWEEP], 0.f, 1.f), hz, q = 0.3f;
        if (fdst == ST_LP_OPEN) hz = 18000.f * efs_exp2(-8.f * (1.f - m));
        else if (fdst == ST_LP_CLOSE) hz = 18000.f * efs_exp2(-8.f * m);
        else if (fdst == ST_HP_OPEN) hz = 20.f * efs_exp2(9.5f * m);
        else { hz = 120.f * efs_exp2(7.f * m); q = 0.6f; }
        svf_set(&s->f[0], hz, q, sr);
        s->f[1].a1 = s->f[0].a1; s->f[1].a2 = s->f[0].a2; s->f[1].a3 = s->f[0].a3; s->f[1].k = s->f[0].k;
    }

    /* read the slice; while it is still being recorded never read past what is there */
    if (s->nr) {                         /* NOTE REPEAT: the live track (the engine struck again), through the LFO DEST and SWEEP only */
        for (int c = 0; c < ch; c++) {
            float y = x[c], bp, hp;
            if (s->fdst >= 0) { float lp = svf_tick(&s->f[c], y, &bp, &hp); y = s->fdst == ST_HP_OPEN ? hp : s->fdst == ST_BP_SWEEP ? bp * 1.5f : lp; }
            float a = s->act * p->mix;
            x[c] = x[c] * (1.f - a) + y * s->gain * a;
        }
        s->t += 1.f; s->el++; s->swel++;
        return;
    }
    float o = s->off, lim = (float)(s->filled - 1);
    if (o > lim) o = lim < 0.f ? 0.f : lim;
    float w[2];
    w[0] = st_read(s->bl, s->start, o);
    w[1] = ch > 1 ? st_read(s->br, s->start, o) : 0.f;
    s->off += s->rev ? -s->rate : s->rate;
    if (s->off >= s->cur) s->off -= s->cur;
    if (s->off < 0.f) s->off += s->cur;

    /* short fades at both ends of a repeat: no clicks */
    float F = s->cur * 0.25f; if (F > 96.f) F = 96.f;
    float e = s->t < F && s->el >= (long)F ? s->t / F : 1.f, e2 = (s->cur - s->t) / F; if (e2 < e) e = e2; if (e < 0.f) e = 0.f;
    if (s->skip) e = 0.f;
    for (int c = 0; c < ch; c++) {
        float y = w[c], bp, hp;
        if (s->fdst >= 0) {
            float lp = svf_tick(&s->f[c], y, &bp, &hp);
            y = s->fdst == ST_HP_OPEN ? hp : s->fdst == ST_BP_SWEEP ? bp * 1.5f : lp;
        }
        float a = s->act * p->mix;
        x[c] = x[c] * (1.f - a) + y * e * s->gain * a;
    }
    s->t += 1.f; s->el++; s->swel++;
}
#endif

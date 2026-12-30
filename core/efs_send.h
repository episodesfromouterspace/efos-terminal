/* EFOS send slots A and B (one effect each, chosen by TYPE, fed by the per-track sends)
 * and the master bus compressor. Included once by efs_core.c after efs_fx.h. No allocation. */
#ifndef EFS_SEND_H
#define EFS_SEND_H
#include "efs_fx.h"
#include "efs_room.h"
#include "efs_hall.h"
#include "efs_cloudseed.h"

#define SD_BUF 131072                       /* per channel, ~2.7 s at 48 kHz */
#define SD_MASK (SD_BUF - 1)
#define HL_GAIN 3.2f                        /* level match of HALL and CLOUDSEED with PLATE (measured) */
#define CS_GAIN 1.22f
enum { SD_REVERB, SD_DELAY, SD_TAPE, SD_BBD, SD_PHASER, SD_FLANGER, SD_CHORUS, SD_LOOP, SD_GRAIN, SD_SPRING, SD_ROOM,
       SD_HALL, SD_SHIMMER, SD_CSEED, SD_TYPES };
/* the TYPE knob's order (the reverbs first: ROOM, HALL, PLATE = SD_REVERB, SPRING, SHIMMER, CLOUDSEED) to the types above */
static const int SD_ORDER[SD_TYPES] = { SD_ROOM, SD_HALL, SD_REVERB, SD_SPRING, SD_SHIMMER, SD_CSEED, SD_DELAY, SD_TAPE, SD_BBD, SD_PHASER, SD_FLANGER, SD_CHORUS, SD_LOOP, SD_GRAIN };

/* delay times in sixteenths: 1/32, 1/16T, 1/16, 1/8T, 1/16D, 1/8, 1/4T, 1/8D, 1/4, 1/4D, 1/2 */
static const float SD_DIV[11] = { 0.5f, 0.6667f, 1.f, 1.3333f, 1.5f, 2.f, 2.6667f, 3.f, 4.f, 6.f, 8.f };

typedef struct {
    int   type, idle;
    float p[4], ret, filt;                  /* the four type knobs, RETURN and TAPE's FILTER, 0..1 */
    Plate *pl; Loop *lp;                    /* reverb and feedback loop state of this slot */
    float *bl, *br; int w;                  /* stereo delay buffer */
    float t_now, t_tgt;                     /* delay time in samples; it glides to the target */
    float fbk, tc, width, sat, depth, center, mdel, hpc;
    float ph, phinc, ph2, phinc2;           /* LFO phases (cycles) and increments */
    float zl, zr, z2l, z2r, hl, hr, fl, fr; /* filter states and the last feedback samples */
    float apl[6], apr[6];                   /* phaser allpass states */
    Fx    gx;                               /* GRAIN: Clouds on the left delay buffer, stereo out */
    Svf   flp[2], fhp[2];                   /* TAPE FILTER, as the track FILTER: low-pass then high-pass, both open in the middle */
    Room  rm;                               /* ROOM (Freeverb) on the stereo delay buffer */
    Hall  ha;                               /* HALL (Airwindows Galactic) on the stereo delay buffer */
    CloudSeed *cs;                          /* CLOUDSEED: its own (large) state */
} Send;

static void send_clear(Send *s) {
    for (int i = 0; i < SD_BUF; i++) s->bl[i] = s->br[i] = 0.f;
    float *q = &s->zl; for (int i = 0; i < 8; i++) q[i] = 0.f;
    for (int i = 0; i < 6; i++) s->apl[i] = s->apr[i] = 0.f;
    for (int i = 0; i < 2; i++) { s->flp[i].ic1 = s->flp[i].ic2 = s->fhp[i].ic1 = s->fhp[i].ic2 = 0.f; }
    Plate *p = s->pl; for (int i = 0; i < RV_LINES; i++) for (int j = 0; j < RV_LINE; j++) p->line[i][j] = 0.f;
    for (int j = 0; j < RV_PRE; j++) p->pre[j] = 0.f;
    p->k = 0.f; p->bwz = p->daz = p->dbz = p->fa = p->fb = 0.f; p->tl1 = p->tl2 = p->th1 = p->th2 = 0.f;
    Loop *l = s->lp; for (int j = 0; j < FB_BUF; j++) l->buf[j] = 0.f;
    l->lpz = l->hpz = l->dcz = 0.f;
    s->gx.cl_ok = 0; s->gx.sp_ok = 0; s->rm.ok = 0; s->ha.ok = 0; if (s->cs) s->cs->ok = 0;
    p->shim = 0.f; p->sph = 0.f; p->ssize = 2047.f; p->sw = 0; for (int j = 0; j < 4096; j++) p->sbuf[j] = 0.f;
    s->t_now = 0.f; s->idle = 0;
}

static inline float sd_time(float knob, float bpm, float rate) {
    int i = (int)(knob * 11.f); if (i > 10) i = 10;
    return efs_clamp(SD_DIV[i] * 60.f / (bpm * 4.f) * rate, 2.f, (float)(SD_BUF - 8));
}

/* once per block. push = PERF FDBK: raises the slot's feedback-like knob */
static void send_update(Send *s, int type, float rate, float bpm, float push) {
    if (type != s->type) { s->type = type; send_clear(s); }
    float *p = s->p, inv = 1.f / rate;
    switch (type) {
    case SD_SHIMMER:                                                    /* SIZE, DECAY, SHIMMER, TONE: PLATE with the octave fed back */
    case SD_REVERB: {
        Plate *q = s->pl;
        float pp[4] = { p[0], p[1], p[2], p[3] };
        if (type == SD_SHIMMER) { pp[2] = p[3]; pp[3] = 0.5f; q->shim = p[2] * 0.45f; } else q->shim = 0.f;
        p = pp;
        float base = rate / 29761.f, dec = p[1] + push * (0.96f - p[1]) * (p[1] < 0.96f);
        int freeze = p[1] > 0.97f;
        q->k_t = efs_clamp(base * (0.35f + 1.05f * p[0]), 0.1f, (float)(RV_LINE - 64) / (4453.f + 40.f));
        if (q->k <= 0.f) q->k = q->k_t;
        q->plen = 0.f;
        /* TONE, only on what goes into the reverb: left = low-pass down to 300 Hz, middle open, right = high-pass up to 3 kHz */
        q->tlc = p[2] < 0.47f ? onepole_c(300.f * efs_exp2(p[2] / 0.47f * 6.f), rate) : 0.f;
        q->thc = p[2] > 0.53f ? onepole_c(20.f * efs_exp2((p[2] - 0.53f) / 0.47f * 7.23f), rate) : 0.f;
        q->bw = 0.9f;
        q->damp = freeze ? 0.f : 0.05f + 0.4f * (1.f - p[2]);   /* the tail darkens a little along with it */
        q->decay = freeze ? 1.f : 0.2f + 0.77f * dec;
        q->dd2 = efs_clamp(q->decay + 0.15f, 0.25f, 0.5f);
        q->exc = p[3] * 16.f * base;
        q->phinc = (0.3f + 1.7f * p[3]) * inv;
        q->in_gain = freeze ? 0.f : 1.f;
        q->ret = s->ret * 1.2f;
        break; }
    case SD_ROOM: {                                                     /* SIZE, DAMP, TONE, WIDTH; FDBK pushes the SIZE, SIZE at the top = FREEZE */
        Room *r = &s->rm;
        if (!r->ok || r->rate != rate) room_init(r, s->bl, s->br, SD_BUF, rate);
        float sz = p[0] + push * (0.96f - p[0]) * (p[0] < 0.96f);
        room_set(r, sz, p[1], p[3], s->ret, p[0] > 0.97f);
        r->tlc = p[2] < 0.47f ? onepole_c(300.f * efs_exp2(p[2] / 0.47f * 6.f), rate) : 0.f;
        r->thc = p[2] > 0.53f ? onepole_c(20.f * efs_exp2((p[2] - 0.53f) / 0.47f * 7.23f), rate) : 0.f;
        break; }
    case SD_HALL: {                                                     /* SIZE, DECAY, TONE, MOD; FDBK pushes the DECAY */
        Hall *h = &s->ha;
        if (!h->ok || h->rate != rate) hall_init(h, s->bl, s->br, SD_BUF, rate);
        hall_set(h, p[0], p[1] + push * (0.98f - p[1]) * (p[1] < 0.98f), p[2], p[3], s->ret * HL_GAIN);
        break; }
    case SD_CSEED: {                                                    /* SIZE, DECAY, MOD, TONE; FDBK pushes the DECAY */
        CloudSeed *c = s->cs;
        if (!c->ok || c->rate != rate) cs_init(c, rate);
        cs_set(c, p[0], p[1] + push * (0.95f - p[1]) * (p[1] < 0.95f), p[2], p[3], s->ret * CS_GAIN);
        break; }
    case SD_DELAY:
        s->t_tgt = sd_time(p[0], bpm, rate);
        s->fbk = efs_clamp(p[1] * 0.95f + push * 0.3f, 0.f, 0.97f);
        s->tc = onepole_c(500.f * efs_exp2(p[2] * 5.3f), rate);
        s->width = p[3];
        break;
    case SD_TAPE:
        s->t_tgt = sd_time(p[0], bpm, rate);
        s->fbk = efs_clamp(p[1] * 1.05f + push * 0.3f, 0.f, 1.2f);   /* above 1 the saturation holds it: dub */
        s->depth = p[2];
        s->sat = p[3];
        s->tc = onepole_c(9000.f * efs_exp2(-p[3] * 1.8f), rate);
        s->hpc = onepole_c(60.f, rate);
        s->phinc = 0.6f * inv; s->phinc2 = 6.5f * inv;
        { float fk = s->filt;                                        /* in the feedback: every repeat darker, or thinner */
          for (int i = 0; i < 2; i++) {
            svf_set(&s->flp[i], fk < 0.47f ? 20000.f * efs_exp2(-(0.47f - fk) / 0.47f * 7.6f) : 20000.f, 0.3f, rate);
            svf_set(&s->fhp[i], fk > 0.53f ? 20.f * efs_exp2((fk - 0.53f) / 0.47f * 7.6f) : 20.f, 0.3f, rate); } }
        break;
    case SD_BBD:
        s->t_tgt = efs_clamp(0.005f * efs_exp2(p[0] * 6.3f) * rate, 2.f, (float)(SD_BUF - 8));   /* 5..400 ms */
        s->fbk = efs_clamp(p[1] * 0.92f + push * 0.3f, 0.f, 0.97f);
        s->tc = onepole_c(1200.f * efs_exp2(p[2] * 2.3f), rate);
        s->depth = p[3];
        s->phinc = (0.4f + 1.6f * p[3]) * inv;
        break;
    case SD_PHASER:
        s->phinc = 0.05f * efs_exp2(p[0] * 7.3f) * inv;              /* 0.05..8 Hz */
        s->depth = p[1];
        s->fbk = efs_clamp(p[2] * 0.85f + push * 0.3f, 0.f, 0.9f);
        s->center = 200.f * efs_exp2(p[3] * 4.3f);                    /* 200 Hz..4 kHz */
        break;
    case SD_FLANGER: {
        s->phinc = 0.02f * efs_exp2(p[0] * 8.f) * inv;               /* 0.02..5 Hz */
        s->depth = p[1];
        float f = (p[2] - 0.5f) * 1.8f;                              /* -0.9..0.9, middle = none */
        f += (f < 0.f ? -push : push) * 0.3f;
        s->fbk = efs_clamp(f, -0.93f, 0.93f);
        s->mdel = (0.0005f + p[3] * 0.009f) * rate;                  /* 0.5..9.5 ms */
        break; }
    case SD_CHORUS:
        s->phinc = 0.1f * efs_exp2(p[0] * 4.9f) * inv;               /* 0.1..3 Hz */
        s->depth = efs_clamp(p[1] + push * 0.3f, 0.f, 1.f);
        s->width = p[2];
        s->tc = onepole_c(2000.f * efs_exp2(p[3] * 3.2f), rate);
        break;
    case SD_LOOP: {
        Loop *l = s->lp;
        l->amount = p[0] * 0.6f + push * 0.75f;                         /* > 1 rings on its own */
        l->lpc = onepole_c(300.f * efs_exp2(p[1] * 5.7f), rate);
        l->hpc = onepole_c(20.f * efs_exp2(p[1] * 5.6f), rate);
        l->gain = (1.f + p[2] * 15.f) * (1.f + push * 3.f);
        l->len = efs_clamp(0.001f * efs_exp2(p[3] * 9.f) * rate, 2.f, (float)(FB_BUF - 4));
        l->limit = 0.8f;
        l->ret = s->ret;
        l->drift = 0.3f;
        if (rnd01(&l->rng) < 0.02f) l->wob_t = rndpm(&l->rng);
        l->wob += (l->wob_t - l->wob) * 0.01f;
        break; }
    case SD_GRAIN: {                                                    /* SIZE, DENS, PITCH, TEXTURE; FDBK = Clouds FEEDBACK */
        Fx *g = &s->gx;
        g->type = FX_GRAIN; g->buf = s->bl; g->blen = SD_BUF;
        g->a = p[0]; g->b = p[1]; g->c = p[2]; g->d = 1.f;
        g->tex = p[3]; g->pos = 0.f; g->rev = 0.3f; g->frz = efs_clamp(push * 0.9f, 0.f, 0.9f);
        fx_update(g, rate, 0.f);
        g->cl->spread = 0.8f;
        break; }
    case SD_SPRING: {                                                   /* SIZE, INTENSITY, TONE, DRIVE; FDBK pushes the INTENSITY */
        Fx *g = &s->gx;
        g->buf = s->bl; g->blen = SD_BUF;
        if (!g->sp_ok || g->sp->rate != rate) { tank_init(g->sp, s->bl, s->br, SD_BUF, rate, 0x5B12u ^ (uint32_t)(unsigned long)s); g->sp_ok = 1; }
        {   float k = p[1] + push * (1.f - p[1]), dec = k < 0.85f ? k / 0.85f : 1.f, f = k < 0.85f ? 0.f : (k - 0.85f) / 0.15f;
            /* INTENSITY: up to 85 % the decay; above it the output goes back into the tank, past the point where it rings forever:
               fully open it runs away like TAPE, held by the tanh in the tank (Lef 13 nov); same calibration as the slot's FEEDBK */
            float th = 0.22f - 0.19f * dec;
            tank_set(g->sp, p[0], dec, p[2], p[3], !playing ? 0.f : th * (f < 0.75f ? SP_FBK * f / 0.75f : SP_FBK + (f - 0.75f) * 8.8f)); }   /* the tank needs more than one spring: fully open 3x the ringing point */
        break; }
    }
}

static inline float loop_run(Loop *l, float in) {
    if (l->amount <= 0.f && in == 0.f && l->ret <= 0.f) return 0.f;
    in += rndpm(&l->rng) * 0.0004f * (0.2f + l->drift);                /* noise floor: lets the loop start by itself */
    float d = buf_read(l->buf, l->w, l->len * (1.f + l->drift * 0.03f * l->wob), FB_BUF - 1);
    float x = in + d * l->amount;
    x = onepole(&l->lpz, x, l->lpc);
    x -= onepole(&l->hpz, x, l->hpc);
    x = efs_tanh(x * l->gain) / efs_sqrt(l->gain);
    x -= onepole(&l->dcz, x, 0.0005f);
    x = l->limit * efs_tanh(x / l->limit);
    l->buf[(++l->w) & (FB_BUF - 1)] = x;
    return x * l->ret;
}

static inline float ap1(float *z, float x, float a) { float y = a * x + *z; *z = x - a * y; return y; }

/* one sample: mono in, stereo out (already scaled by RETURN) */
static inline void send_tick(Send *s, float in, float rate, float *L, float *R) {
    /* an idle slot (no input, tail died out) costs nothing; it wakes on input */
    if (in == 0.f && s->type != SD_LOOP) { if (s->idle > (int)rate) { *L = *R = 0.f; return; } }
    else s->idle = 0;
    float l = 0.f, r = 0.f, ret = s->ret;
    s->t_now += (s->t_tgt - s->t_now) * 0.0002f;                       /* time changes glide, no clicks */
    if (s->t_now < 2.f) s->t_now = s->t_tgt;
    switch (s->type) {
    case SD_SHIMMER:
    case SD_REVERB: plate_tick(s->pl, in, &l, &r); break;
    case SD_HALL: hall_tick(&s->ha, in, &l, &r); break;
    case SD_CSEED: cs_tick(s->cs, in, &l, &r); break;
    case SD_ROOM: room_tick(&s->rm, in, &l, &r); break;
    case SD_DELAY: {
        float dl = buf_read(s->bl, s->w, s->t_now, SD_MASK), dr = buf_read(s->br, s->w, s->t_now, SD_MASK);
        float fl = onepole(&s->zl, dl, s->tc), fr = onepole(&s->zr, dr, s->tc), wd = s->width;
        s->w++;
        s->bl[s->w & SD_MASK] = in + s->fbk * (wd * fr + (1.f - wd) * fl);   /* width 1 = ping-pong */
        s->br[s->w & SD_MASK] = (1.f - wd) * in + s->fbk * (wd * fl + (1.f - wd) * fr);
        l = dl * ret; r = dr * ret;
        break; }
    case SD_TAPE: {
        s->ph += s->phinc; if (s->ph >= 1.f) s->ph -= 1.f;
        s->ph2 += s->phinc2; if (s->ph2 >= 1.f) s->ph2 -= 1.f;
        float w1 = efs_sin2pi(s->ph), w2 = efs_sin2pi(s->ph2), m = s->depth * rate;
        float yl = buf_read(s->bl, s->w, s->t_now + 4.f + m * (0.003f * (1.f + w1) + 0.0004f * (1.f + w2)), SD_MASK);
        float yr = buf_read(s->bl, s->w, s->t_now + 4.f + m * (0.003f * (1.f + efs_sin2pi(s->ph + 0.23f)) + 0.0004f * (1.f - w2)), SD_MASK);
        yl = onepole(&s->zl, yl, s->tc); yr = onepole(&s->zr, yr, s->tc);
        { float h;                                                        /* FILTER, open in the middle */
            yl = svf_tick(&s->flp[0], yl, 0, 0); svf_tick(&s->fhp[0], yl, 0, &h); yl = h;
            yr = svf_tick(&s->flp[1], yr, 0, 0); svf_tick(&s->fhp[1], yr, 0, &h); yr = h; }
        float x = in + s->fbk * yl;
        x -= onepole(&s->hl, x, s->hpc);
        float dr = 1.f + s->sat * 3.f;
        x = efs_tanh(x * dr) / (1.f + s->sat * 1.5f);
        s->bl[(++s->w) & SD_MASK] = x;
        l = yl * ret; r = yr * ret;
        break; }
    case SD_BBD: {
        s->ph += s->phinc; if (s->ph >= 1.f) s->ph -= 1.f;
        float md = s->depth * 0.03f * s->t_now;
        float yl = buf_read(s->bl, s->w, s->t_now + md * (1.f + efs_sin2pi(s->ph)), SD_MASK);
        float yr = buf_read(s->bl, s->w, s->t_now + md * (1.f - efs_sin2pi(s->ph)), SD_MASK);
        yl = onepole(&s->z2l, onepole(&s->zl, yl, s->tc), s->tc);        /* dark, two poles */
        yr = onepole(&s->z2r, onepole(&s->zr, yr, s->tc), s->tc);
        float x = in + s->fbk * yl;
        x = efs_tanh(x * 1.5f) * 0.6667f;                                 /* compander grit */
        s->bl[(++s->w) & SD_MASK] = x;
        l = yl * ret; r = yr * ret;
        break; }
    case SD_PHASER: {
        s->ph += s->phinc; if (s->ph >= 1.f) s->ph -= 1.f;
        float lfl = efs_sin2pi(s->ph), lfr = efs_sin2pi(s->ph + 0.25f), sp = s->depth * 2.f;
        float fcl = efs_clamp(s->center * efs_exp2(lfl * sp), 30.f, rate * 0.4f);
        float fcr = efs_clamp(s->center * efs_exp2(lfr * sp), 30.f, rate * 0.4f);
        float tl = efs_tanpi(fcl / rate), tr2 = efs_tanpi(fcr / rate);
        float al = (tl - 1.f) / (tl + 1.f), ar = (tr2 - 1.f) / (tr2 + 1.f);
        float xl = in + s->fbk * s->fl, xr = in + s->fbk * s->fr;
        for (int i = 0; i < 6; i++) { xl = ap1(&s->apl[i], xl, al); xr = ap1(&s->apr[i], xr, ar); }
        s->fl = xl; s->fr = xr;
        l = 0.5f * (in + xl) * ret; r = 0.5f * (in + xr) * ret;
        break; }
    case SD_FLANGER: {
        s->ph += s->phinc; if (s->ph >= 1.f) s->ph -= 1.f;
        float ul = 0.5f + 0.5f * efs_sin2pi(s->ph), ur = 0.5f + 0.5f * efs_sin2pi(s->ph + 0.25f);
        float dl = 1.f + s->mdel * (1.f - s->depth * 0.9f * ul), dr = 1.f + s->mdel * (1.f - s->depth * 0.9f * ur);
        float yl = buf_read(s->bl, s->w, dl, SD_MASK), yr = buf_read(s->br, s->w, dr, SD_MASK);
        s->w++;
        s->bl[s->w & SD_MASK] = efs_tanh(in + s->fbk * yl);
        s->br[s->w & SD_MASK] = efs_tanh(in + s->fbk * yr);
        l = 0.5f * (in + yl) * ret; r = 0.5f * (in + yr) * ret;
        break; }
    case SD_CHORUS: {
        s->ph += s->phinc; if (s->ph >= 1.f) s->ph -= 1.f;
        float base = 0.012f * rate, sw = s->depth * 0.006f * rate, t[3];
        for (int k = 0; k < 3; k++)
            t[k] = buf_read(s->bl, s->w, base * (1.f + 0.35f * (float)k) + sw * (0.5f + 0.5f * efs_sin2pi(s->ph + (float)k * 0.3333f)), SD_MASK);
        s->bl[(++s->w) & SD_MASK] = in;
        float nw = 1.f - s->width;
        float cl = t[0] + 0.5f * t[1] + nw * t[2], cr = t[2] + 0.5f * t[1] + nw * t[0];
        l = onepole(&s->zl, cl, s->tc) * 0.55f * ret; r = onepole(&s->zr, cr, s->tc) * 0.55f * ret;
        break; }
    case SD_LOOP: l = r = loop_run(s->lp, in); break;
    case SD_GRAIN: cl_tick(s->gx.cl, in, &l, &r); l *= ret; r *= ret; break;
    case SD_SPRING: tank_tick(s->gx.sp, in, &l, &r); l *= ret; r *= ret; break;
    }
    if (in == 0.f) { if (l * l + r * r < 1e-14f) s->idle++; else s->idle = 0; }
    *L = l; *R = r;
}

/* ---------- master bus compressor ----------
 * Own code after the published design of Giannoulis, Massberg and Reiss (2012): gain computer in dB
 * with a soft knee, smooth attack/release branches. Three characters:
 * GLUE  - feed-forward, RMS detector (peaks still count) with a 90 Hz side-chain high-pass, wide knee: calm bus glue
 * PUNCH - feedback (detects its own output), peak, hard knee, faster: FET-like bite
 * SMASH - feed-forward peak, high ratio plus upward compression of quiet parts: OTT-like, thick
 * SAT adds saturation after the gain stage; MIX blends with the dry bus (parallel compression).
 * Make-up is loudness matched: the compressed bus is brought back to the level of the dry bus
 * (both measured over ~1.5 s), so turning it up never just makes it quieter; you hear density and punch. */
enum { CP_GLUE, CP_PUNCH, CP_SMASH, CP_TYPES };
#define CP_LA 64                                   /* look-ahead (~1.3 ms): the gain is ready when a hit arrives */
typedef struct {
    int   type;
    float thr, ratio, knee, aa, ar, sat, mix, crms, cavg;
    float e2, y, hpz, pl, pr, gr_min, avg, ein, eout, mk, pkf, u, env;
    float dl_[CP_LA], dr_[CP_LA]; int dw;
    float vxl, vyl, vxr, vyr;                     /* VCA colour: DC blocker */
    float man;                                    /* MAKE-UP by hand (gain), 0 = AUTO */
} Comp;

static void comp_update(Comp *c, const float *q, float rate, float push) {
    int t = (int)(q[0] * (float)CP_TYPES); if (t >= CP_TYPES) t = CP_TYPES - 1;
    c->type = t;
    c->thr = -40.f + q[1] * 40.f - push * 18.f - 6.02f;                       /* -40..0 dB, PERF COMP pushes it down; -6 dB: the bus has 12 dB headroom now, the knob reads as before (Lef 4 dec) */
    c->ratio = 1.f + 19.f * q[2] * q[2];                                     /* 1:1 (off) .. 20:1 */
    if (t == CP_SMASH) c->ratio = efs_clamp(1.f + (c->ratio - 1.f) * 2.f, 1.f, 40.f);
    if (q[2] >= 0.99f) c->ratio = 1000.f;                                    /* fully right = LIMIT (Lef 15 nov) */
    c->knee = t == CP_GLUE ? 10.f : t == CP_PUNCH ? 2.f : 6.f;
    float atk = 0.0001f * efs_exp2(q[3] * 10.f) * (t == CP_PUNCH ? 0.5f : 1.f);   /* 0.1..100 ms */
    float rel = 0.01f * efs_exp2(q[4] * 7.2f);                                     /* 10 ms..1.5 s */
    c->aa = efs_exp(-1.f / (atk * rate));
    c->ar = efs_exp(-1.f / (rel * rate));
    c->crms = onepole_c(120.f, rate);                                        /* RMS window ~1.3 ms: transients are seen */
    c->cavg = 1.f - efs_exp(-1.f / (1.5f * rate));                           /* ~1.5 s loudness windows for the make-up */
    c->sat = efs_clamp(q[5] + push * 0.4f, 0.f, 1.f);
    c->mix = q[6];
}

static inline float comp_sat(float x, float s, int t) {
    if (s <= 0.f) return x;
    float d = 1.f + s * (t == CP_SMASH ? 10.f : t == CP_PUNCH ? 5.f : 3.f);
    float b = t == CP_GLUE ? 0.f : 0.12f * s;                                /* a little asymmetry: even harmonics */
    return (efs_tanh(x * d + b) - efs_tanh(b)) / efs_sqrt(d);
}

/* VCA colour: a light, analog-like colouring of the gain stage, as a VCA bus compressor has: a little
 * second harmonic (asymmetry) and a touch of third, a bit more the harder it compresses. A DC blocker
 * (~3.5 Hz) takes away the offset the asymmetry leaves. */
static inline float comp_vca(float x, float a) { float x2 = x * x; return x + a * (0.5f * x2 - 0.2f * x2 * x); }
static inline float comp_dc(float x, float *px, float *py) { float y = x - *px + 0.9995f * *py; *px = x; *py = y; return y; }

static inline void comp_tick(Comp *c, float *L, float *R) {
    float il = *L, ir = *R, x;
    /* the detector hears the input now, the gain acts on it CP_LA samples later (feed-forward types) */
    float dl = c->dl_[c->dw], dr = c->dr_[c->dw]; c->dl_[c->dw] = il; c->dr_[c->dw] = ir; c->dw = (c->dw + 1) % CP_LA;
    if (c->type == CP_PUNCH) { dl = il; dr = ir; }
    if (c->ratio <= 1.001f && c->sat <= 0.f) { *L = dl; *R = dr; return; }   /* off */
    if (c->type == CP_GLUE) {
        float m = 0.5f * (il + ir); m -= onepole(&c->hpz, m, 0.012f);        /* side-chain high-pass ~90 Hz */
        c->e2 += c->crms * (m * m - c->e2);
        x = efs_sqrt(c->e2 > 0.f ? c->e2 : 0.f) * 1.414f;
        float pk = m < 0.f ? -m : m; if (pk * 0.8f > x) x = pk * 0.8f;          /* peaks still count, so hits are caught */
    } else if (c->type == CP_PUNCH) {
        x = c->pl > c->pr ? c->pl : c->pr;
    } else {
        float a = il < 0.f ? -il : il, b = ir < 0.f ? -ir : ir; x = a > b ? a : b;
    }
    float xdb = 6.0206f * efs_log2(x + 1e-6f), over = xdb - c->thr, k = c->knee, gr;
    float sl = 1.f / c->ratio - 1.f;
    if (2.f * over < -k) gr = 0.f;
    else if (2.f * over <= k) { float u = over + 0.5f * k; gr = sl * u * u / (2.f * k); }
    else gr = sl * over;
    c->y = gr < c->y ? c->aa * c->y + (1.f - c->aa) * gr : c->ar * c->y + (1.f - c->ar) * gr;
    float up = 0.f;
    /* SMASH also lifts what is below the threshold (upward compression, OTT-like): tails and room come up */
    if (c->type == CP_SMASH) {
        /* level for the lift: peak envelope with a ~30 ms fall, so the lift follows the sound, not each waveform cycle */
        c->env = x > c->env ? x : c->env * 0.9993f;
        float edb = 6.0206f * efs_log2(c->env + 1e-6f);
        float ut = edb > -70.f ? efs_clamp((c->thr - 6.f - edb) * 0.6f, 0.f, 18.f) * efs_clamp((c->ratio - 1.f) / 4.f, 0.f, 1.f) : 0.f;
        c->u = ut < c->u ? c->aa * c->u + (1.f - c->aa) * ut : c->ar * c->u + (1.f - c->ar) * ut;
        up = c->u;
    }
    if (c->y < c->gr_min) c->gr_min = c->y;
    float g = efs_exp2((c->y + up) * 0.1661f);                               /* dB -> gain */
    float m = 0.5f * (dl + dr), mg = m * g;
    c->ein += c->cavg * (m * m - c->ein); c->eout += c->cavg * (mg * mg - c->eout);
    float want = c->eout > 1e-9f ? efs_sqrt(c->ein / c->eout) : 1.f;
    /* AUTO make-up never clips (Lef 7 dec): the loudness match first (-6 .. +18 dB), then the peak limit, which may go lower (to -26 dB).
       The peak is the larger side of the input before the delay (a look-ahead of CP_LA samples) times the compressor gain, so the make-up
       is cut before the peak arrives; the target is -3.3 dBFS at the output (x4 after the bus headroom) = below the OUT meter's overload block */
    float ia = il < 0.f ? -il : il, ib = ir < 0.f ? -ir : ir, pin = (ia > ib ? ia : ib) * g;
    c->pkf = pin > c->pkf ? pin : c->pkf * 0.99998f;                          /* peak follower, ~1 s fall */
    want = efs_clamp(want, 0.5f, 8.f);                                        /* the loudness match */
    if (c->pkf * 1.1f * want > 0.172f) want = 0.172f / (c->pkf * 1.1f);       /* VCA colour and SAT may add about 10 % */
    want = efs_clamp(want, 0.05f, 8.f);
    if (pin * 1.1f * c->mk > 0.172f) c->mk = 0.172f / (pin * 1.1f + 1e-9f);   /* a peak that would pass: cut at once */
    c->mk += 0.0005f * (want - c->mk); if (!(c->mk > 0.f)) c->mk = 1.f;
    g *= c->man > 0.f ? c->man : c->mk;                                      /* MAKE-UP: AUTO (loudness matched) or by hand */
    float va = 0.03f + 0.09f * efs_clamp(-c->y / 12.f, 0.f, 1.f);              /* VCA colour: 3 %, up to 12 % at 12 dB reduction */
    /* VCA colour and SAT work at the old bus level (x2), so they colour as much as before the -12 dB headroom */
    float wl = 0.5f * comp_sat(comp_dc(comp_vca(2.f * dl * g, va), &c->vxl, &c->vyl), c->sat, c->type);
    float wr = 0.5f * comp_sat(comp_dc(comp_vca(2.f * dr * g, va), &c->vxr, &c->vyr), c->sat, c->type);
    float ol = dl + (wl - dl) * c->mix, orr = dr + (wr - dr) * c->mix;
    c->pl = ol < 0.f ? -ol : ol; c->pr = orr < 0.f ? -orr : orr;
    *L = ol; *R = orr;
}

#endif

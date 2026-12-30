/* SAMPLE engine (Lef 18 nov): records the Move's audio input (the internal microphone, or line-in when a cable is in)
 * into one buffer per track; every new recording overwrites the old one. A hit plays one slice of the part between
 * START and END, at PITCH + TUNE (+ the pitch lane), optionally time-stretched.
 *
 * Recording: REC pad (efs_sample_rec) or the MOD destination REC (a new LFO / RND cycle or a new ENV starts one).
 * RATE (44 / 22 / 11 kHz, sample and hold, no anti-alias filter: lo-fi on purpose) and BITS (16 / 12 / 8) are taken
 * when recording; a lower RATE gives a longer maximum time in the same memory (16 s at 44 kHz, 64 s at 11 kHz).
 * TIME.M = the maximum time of a recording; SYNC = record exactly 1, 2 or 4 bars, starting on the next bar while playing.
 * Playback: SLICE parts of equal length, INDEX picks one (an LFO destination), VAR.I = chance of a random slice per hit,
 * DIR = FWD / REV / PING (forward, then back), once or as a LOOP (L.FWD L.REV L.PING: until the envelope or the next hit;
 * the 64-sample edge fade makes the loop point a short dip, no click). STRETCH 0 = OFF (the speed follows the pitch, like tape), else the slice
 * lasts 25 % .. 400 % of its length while PITCH stays: two overlapping grains of 46 ms with a Hann window
 * (the classic overlap-add stretch). MON.L: the input goes on into the track (filter, slots, channel strip, sends).
 * No allocation: one static buffer of int16 per track. */
#ifndef EFS_SAMPLE_H
#define EFS_SAMPLE_H

#define SAMPLE_ENGINE 16
#define GRAIN_ENGINE 25                     /* GRAINBRAIN (efs_grain.h) keeps its source in the same buffers: loading, REC and the peaks are shared */
#define SM_ENG(e) ((e) == SAMPLE_ENGINE || (e) == GRAIN_ENGINE)
#define SM_MAX (44100 * 16)                 /* samples per track buffer: 16 s at 44.1 kHz (1.4 MB) */
#define SM_GRAIN 2048                       /* stretch grain, 46 ms at 44.1 kHz */
#define SM_FADE 64.f                        /* samples of fade at the slice edges: no clicks */
static int16_t sm_pool[EFS_TRACKS + 1][SM_MAX];   /* one buffer per track + one spare: a file loads into the spare, then they swap */
static int16_t *sm_buf[EFS_TRACKS] = { sm_pool[0], sm_pool[1], sm_pool[2], sm_pool[3], sm_pool[4], sm_pool[5], sm_pool[6], sm_pool[7] };
static int16_t *sm_spare = sm_pool[EFS_TRACKS];
static int sm_srcm;                         /* 1: records take the master out of the block before (DATA REC) */
static float sm_mtap[EFS_MAX_BLOCK];       /* the master (mono); sm_mtap[n] is read before this block writes it, so it is one block old */
void efs_sample_src(int master) { sm_srcm = master != 0; }
static int sm_new_ver, sm_new_len; static const int16_t *sm_new_buf;   /* the newest recording, from anywhere (Sample button, REC, OVERDUB): the wavetable BUFFER (Lef 22 nov) */
static int sm_ver[EFS_TRACKS];               /* +1 whenever a buffer gets new content (a recording ends, a load): the Move saves it as a WAV */
static float sm_in[EFS_MAX_BLOCK];           /* this block's input, mono */
static float sm_rad[EFS_MAX_BLOCK];          /* RADIO: this block of the stream, mono (efos_radio.h on the Move) */
static int   sm_in_n;
#define SM_PKN 512                          /* waveform overview: peak per bin of the recording's target length */
static uint16_t sm_pk[EFS_TRACKS][SM_PKN];   /* linear peaks 0..32768; the screen gets them in dB */
static int   sm_guard;                     /* the Move's speaker is on and the internal mic records: no MIC monitor (feedback) */

typedef struct {
    int len, div;                           /* recorded samples (in buffer units) and the RATE divider they were taken at */
    int rec;                                /* 0 off, 1 waiting for the bar (SYNC), 2 recording */
    int rpos, rlen, rdiv, rbits, dcnt;      /* write position, target length, divider and bits of this recording, decimation count */
    float a, b;                             /* the slice playing: start and end (buffer units) */
    double pos;                             /* read position (no stretch) or scan position (stretch) */
    int dir, back;                          /* -1 / +1; PING: 1 = on the way back */
    double gst[2]; float gph[2];            /* stretch grains: start position and phase 0..1 */
    float inc, ginc, mon, ing, rg;              /* per output sample: read step (buffer units), grain read step; monitor and input gain */
    float wd; int run;                      /* ENV mode: the slice width, and whether the sound runs on to the end of the sample */
    int stretch, play, env_new, radio, loop; /* loop: DIR L.FWD / L.REV / L.PING */
    int pkl;                                /* the length the peaks are binned over */
    int file;                               /* ALGO FILE or BUFFER: no input */
    int gv;                                 /* BUFFER: the Sample-button take it holds (take number + 1, 0 = none) */
    int pv; double pvpos;                   /* PLAY: the whole buffer once, from the start, through the track */
    int od;                                 /* OVERDUB: the recording mixes into the buffer, same length, round and round */     /* radio: ALGO RADIO, the stream is the input */
    float lfac;                             /* STRETCH: length factor */
    uint32_t rng;
} Smp;
static Smp smp[EFS_TRACKS];
static void sm_newest(int ti) { if (smp[ti].len >= 64) { sm_new_buf = sm_buf[ti]; sm_new_len = smp[ti].len; sm_new_ver++; } }
#define SM_LEN(s) ((s)->rec == 2 && !(s)->od ? (s)->rpos : (s)->len)   /* what can play now */

static inline int sm_idx(float p, int n) { int i = (int)(p * (127.f / 128.f) * (float)n); return i < 0 ? 0 : (i >= n ? n - 1 : i); }
static const float SM_TIMES[8] = { 0.5f, 1.f, 2.f, 4.f, 8.f, 16.f, 32.f, 64.f };
static const int   SM_DIVS[3] = { 1, 2, 4 };
static const int   SM_BITS[3] = { 16, 12, 8 };

void efs_input(const int16_t *lr, int frames) {   /* the Move's audio in (stereo interleaved), mixed to mono */
    if (frames > EFS_MAX_BLOCK) frames = EFS_MAX_BLOCK;
    for (int i = 0; i < frames; i++) sm_in[i] = ((float)lr[2 * i] + (float)lr[2 * i + 1]) * (0.5f / 32768.f);
    sm_in_n = frames;
}

void efs_radio_input(const float *x, int frames) {
    if (frames > EFS_MAX_BLOCK) frames = EFS_MAX_BLOCK;
    for (int i = 0; i < frames; i++) sm_rad[i] = x[i];
}
#define SM_ALGOS 4                          /* MIC RADIO FILE BUFFER */
#define SM_IS_FILE(t) (sm_idx((t)->p[EFS_SM_ALGO], SM_ALGOS) >= 2)   /* ALGO FILE (a loaded WAV) or BUFFER (the Sample-button take): no input, no recording */
#define SM_IS_BUF(t) (sm_idx((t)->p[EFS_SM_ALGO], SM_ALGOS) == 3)
int efs_radio_wanted(void) {               /* a SAMPLE track with ALGO RADIO: the stream should run */
    for (int i = 0; i < EFS_TRACKS; i++) if (tr[i].engine == SAMPLE_ENGINE && sm_idx(tr[i].p[EFS_SM_ALGO], SM_ALGOS) == 1) return 1;
    return 0;
}
static void sm_start(int ti) {             /* a new recording: on the next bar with SYNC while playing, else now */
    Track *t = &tr[ti]; Smp *s = &smp[ti];
    if (SM_IS_FILE(t)) return;              /* FILE: nothing to record (also not from the MOD destination REC) */
    int div = SM_DIVS[sm_idx(t->p[EFS_SM_RATE], 3)];
    int sy = sm_idx(t->p[EFS_SM_SYNC], 4);
    float sec = sy ? (float)(4 << (sy - 1)) * 60.f / bpm : SM_TIMES[sm_idx(t->p[EFS_SM_TIME], 8)];
    long n = (long)(sec * sr / (float)div); if (n > SM_MAX) n = SM_MAX; if (n < 64) n = 64;
    s->rdiv = div; s->rbits = SM_BITS[sm_idx(t->p[EFS_SM_BITS], 3)]; s->rlen = (int)n; s->rpos = 0; s->dcnt = 0;
    s->rec = sy && playing ? 1 : 2; s->od = 0;
    if (s->rec == 2) { s->len = 0; s->div = div; s->pkl = s->rlen; for (int k = 0; k < SM_PKN; k++) sm_pk[ti][k] = 0; }
}
void efs_sample_rec(int ti, int on) {
    if (ti < 0 || ti >= EFS_TRACKS) return;
    Smp *s = &smp[ti];
    if (on == 2 && SM_ENG(tr[ti].engine) && !SM_IS_FILE(&tr[ti]) && s->len >= 64) {          /* OVERDUB: into what is there, same length, same RATE and BITS */
        s->od = 1; s->rdiv = s->div > 0 ? s->div : 1; s->rbits = SM_BITS[sm_idx(tr[ti].p[EFS_SM_BITS], 3)];
        s->rlen = s->len; s->rpos = 0; s->dcnt = 0; s->rec = 2; return;
    }
    if (on) { if (SM_ENG(tr[ti].engine)) sm_start(ti); }
    else if (s->rec) { if (s->rec == 2) { if (!s->od) s->len = s->rpos; sm_ver[ti]++; sm_newest(ti); } s->rec = 0; s->od = 0; }
}
/* ---------- loading a buffer from outside (the Move reads WAV files in its UI process, not on the audio thread) ----------
 * begin: the size and RATE divider; data: samples into the spare buffer (peaks on the way); commit: the spare and the
 * track's buffer swap, so a load never stops what plays until the new sound is complete. */
static int sm_ld_t = -1, sm_ld_len, sm_ld_div;
static uint16_t sm_ld_pk[SM_PKN];
void efs_sample_load_begin(int ti, int len, int div) {
    if (ti < 0 || ti >= EFS_TRACKS) { sm_ld_t = -1; return; }
    if (len > SM_MAX) len = SM_MAX; if (len < 0) len = 0;
    sm_ld_t = ti; sm_ld_len = len; sm_ld_div = div == 2 || div == 4 ? div : 1;
    for (int k = 0; k < SM_PKN; k++) sm_ld_pk[k] = 0;
}
void efs_sample_load_data(int off, const int16_t *x, int n) {
    if (sm_ld_t < 0 || off < 0) return;
    if (off + n > sm_ld_len) n = sm_ld_len - off;
    int P = sm_ld_len > 0 ? sm_ld_len : 1;
    for (int i = 0; i < n; i++) {
        int q = x[i], a = q < 0 ? -q : q, k = (int)((long)(off + i) * SM_PKN / P);
        sm_spare[off + i] = (int16_t)q;
        if (k < SM_PKN && a > sm_ld_pk[k]) sm_ld_pk[k] = (uint16_t)(a > 65535 ? 65535 : a);
    }
}
void efs_sample_load_commit(void) {
    int ti = sm_ld_t; if (ti < 0) return; sm_ld_t = -1;
    Smp *s = &smp[ti]; int16_t *b = sm_buf[ti];
    sm_buf[ti] = sm_spare; sm_spare = b;
    s->rec = 0; s->od = 0; s->play = 0; s->pv = 0; s->len = sm_ld_len; s->div = sm_ld_div; s->pkl = sm_ld_len > 0 ? sm_ld_len : 1;
    for (int k = 0; k < SM_PKN; k++) sm_pk[ti][k] = sm_ld_pk[k];
    sm_ver[ti]++;
}
/* ---------- the GENERAL buffer (Lef 19 nov): the Sample button records the mic here, whatever track is selected ----------
 * 44.1 kHz, 16 bit, at most 16 s; press = start at once, again = stop. A SAMPLE track takes the newest take on its PLAY pad. */
static int16_t sm_gen[SM_MAX];
static int sm_gen_len, sm_gen_rec, sm_gen_pos, sm_gen_ver, sm_gen_tgt, sm_gen_bar;   /* rec: 0 off, 1 waiting for the bar, 2 recording */
static uint16_t sm_gen_pk[SM_PKN];
static int sm_play;                         /* the sequencer runs (set by the frame loop) */
static float sm_bpm = 120.f;
/* Lef 19 nov: whole bars, so the take loops in time: the next bar starts it (playing), at most 4 bars (as many as fit),
   a second press ends it at the end of the bar it is in */
void efs_sample_grec(int on) {
    if (on) {
        float b = 240.f * sr / (sm_bpm > 1.f ? sm_bpm : 120.f); int bar = (int)(b + 0.5f), nb = bar > 0 ? SM_MAX / bar : 0;
        if (nb > 4) nb = 4;
        sm_gen_bar = bar; sm_gen_tgt = nb >= 1 ? nb * bar : SM_MAX;
        sm_gen_rec = sm_play ? 1 : 2; sm_gen_pos = 0; for (int k = 0; k < SM_PKN; k++) sm_gen_pk[k] = 0;
    } else if (sm_gen_rec == 1) sm_gen_rec = 0;                                  /* still waiting: cancelled */
    else if (sm_gen_rec == 2) {                                                  /* the end of the bar it is in */
        int bar = sm_gen_bar > 0 ? sm_gen_bar : SM_MAX, t = (sm_gen_pos / bar + 1) * bar;
        if (t < sm_gen_tgt) sm_gen_tgt = t;
    }
}
static inline void sample_gen_io(int n, int bar) {   /* every sample: the mic into the general buffer */
    if (sm_gen_rec == 1 && bar) sm_gen_rec = 2;
    if (sm_gen_rec != 2) return;
    float x = n < sm_in_n ? sm_in[n] : 0.f; x = x > 1.f ? 1.f : (x < -1.f ? -1.f : x);
    int q = (int)(x * 32767.f), a = q < 0 ? -q : q, k = (int)((long)sm_gen_pos * SM_PKN / SM_MAX);
    if (a > sm_gen_pk[k]) sm_gen_pk[k] = (uint16_t)a;
    sm_gen[sm_gen_pos++] = (int16_t)q;
    if (sm_gen_pos >= sm_gen_tgt || sm_gen_pos >= SM_MAX) { sm_gen_rec = 0; sm_gen_len = sm_gen_pos; sm_gen_ver++; sm_new_buf = sm_gen; sm_new_len = sm_gen_len; sm_new_ver++; }   /* the bars are full: the take is there */
}
void efs_sample_gtake(int ti) {           /* the newest take into track ti (it stays in the general buffer for the other tracks) */
    if (ti < 0 || ti >= EFS_TRACKS || sm_gen_len < 64 || tr[ti].engine != SAMPLE_ENGINE) return;
    Smp *s = &smp[ti]; int L = sm_gen_len;
    for (int i = 0; i < L; i++) sm_spare[i] = sm_gen[i];
    int16_t *b = sm_buf[ti]; sm_buf[ti] = sm_spare; sm_spare = b;
    s->rec = 0; s->od = 0; s->play = 0; s->pv = 0; s->len = L; s->div = 1; s->pkl = L;
    for (int k = 0; k < SM_PKN; k++) sm_pk[ti][k] = 0;   /* the peaks over the take's own length */
    for (int i = 0; i < L; i++) { int q = sm_gen[i], a = q < 0 ? -q : q, k = (int)((long)i * SM_PKN / L); if (a > sm_pk[ti][k]) sm_pk[ti][k] = (uint16_t)a; }
    sm_ver[ti]++;
}
int efs_sample_gstate(void) { return sm_gen_ver * 8 + (sm_gen_rec == 2 ? 1 : 0) + (sm_gen_len >= 64 ? 2 : 0) + (sm_gen_rec == 1 ? 4 : 0); }   /* take number x 8, +1 recording, +2 a take is there, +4 waiting for the bar */
/* for saving: the length, divider, version and recording state of a track, and its samples */
void efs_sample_info(int ti, int *o) { Smp *s = &smp[ti]; o[0] = s->rec == 2 && !s->od ? 0 : s->len; o[1] = s->div > 0 ? s->div : 1; o[2] = sm_ver[ti]; o[3] = s->rec; }
const int16_t *efs_sample_data(int ti) { return ti == EFS_TRACKS ? sm_gen : sm_buf[ti]; }   /* EFS_TRACKS = the Sample-button take */
int efs_sample_glen(void) { return sm_gen_rec == 2 ? 0 : sm_gen_len; }
int efs_sample_state(void) {               /* bits 0-7: recording or waiting; bits 8-15: waiting for the bar (SYNC); 16-23 overdub */
    int b = 0; for (int i = 0; i < EFS_TRACKS; i++) { if (smp[i].rec) b |= 1 << i; if (smp[i].rec == 1) b |= 256 << i; if (smp[i].od) b |= 65536 << i; if (smp[i].pv) b |= (int)(1u << (24 + i)); } return b;   /* bits 16-23: OVERDUB */
}
void efs_sample_guard(int on) { sm_guard = on != 0; }
void efs_sample_preview(int ti, int on) {   /* PLAY: on = from START at once, off = stop */
    if (ti < 0 || ti >= EFS_TRACKS) return; Smp *s = &smp[ti];
    if (on && SM_ENG(tr[ti].engine) && SM_LEN(s) >= 64) { s->pv = 1; s->pvpos = (double)(tr[ti].p[EFS_SM_START] * (float)(SM_LEN(s) - 1)); } else s->pv = 0;   /* at once, from START, so you hear where START sits (Lef 22 nov) */
}
/* the screen: info[0] state (0 off, 1 waiting, 2 recording), [1] recorded / target length in 1/1000, [2] recorded ms,
 * [3] target ms, [4] play position in 1/1000 of the buffer (-1 = silent); pk = 128 peaks 0..63 over the buffer
 * (while recording: over the target length, so the wave grows from left to right) */
void efs_sample_wave(int ti, int *info, uint8_t *pk) {
    Smp *s = &smp[ti]; int L = SM_LEN(s), R = s->rec == 2 && !s->od ? s->rlen : (L > 0 ? L : 1);
    float us = (float)(s->rec ? s->rdiv : (s->div > 0 ? s->div : 1)) * 1000.f / sr;
    info[0] = s->rec; info[1] = s->rec == 2 && s->rlen > 0 ? (int)((long)s->rpos * 1000 / s->rlen) : 0;
    info[2] = (int)((float)L * us); info[3] = (int)((float)(s->rec && !s->od ? s->rlen : L) * us);
    info[4] = s->play && L > 0 ? (int)(s->pos * 1000.0 / (double)L) : -1;
    int P = s->pkl > 0 ? s->pkl : 1;                                   /* the bins cover 0 .. pkl */
    for (int c = 0; c < 128; c++) {
        long a = (long)c * R / 128, b = (long)(c + 1) * R / 128;          /* this column, in samples */
        int ka = (int)(a * SM_PKN / P), kb = (int)(b * SM_PKN / P); if (kb <= ka) kb = ka + 1;
        int m = 0; for (int k = ka; k < kb && k < SM_PKN; k++) if (sm_pk[ti][k] > m) m = sm_pk[ti][k];
        int db = m > 0 ? (int)(63.f + 6.0206f * efs_log2((float)m / 32767.f) * (63.f / 60.f) + 0.5f) : 0;   /* 0..63 = -60..0 dB */
        pk[c] = (uint8_t)(a < L && db > 0 ? (db > 63 ? 63 : db) : 0);
    }
}

/* per block: gains, pitch, stretch */
static void sample_update(int ti, Track *t, const float *m) {
    Smp *s = &smp[ti];
    if (!SM_ENG(t->engine)) { s->rec = 0; s->od = 0; s->play = 0; s->pv = 0; return; }
    s->radio = sm_idx(t->p[EFS_SM_ALGO], SM_ALGOS) == 1;
    if (SM_IS_FILE(t) && s->rec) { if (s->rec == 2) { if (!s->od) s->len = s->rpos; sm_ver[ti]++; } s->rec = 0; s->od = 0; }   /* switched to FILE while recording: stop */
    s->file = SM_IS_FILE(t);
    if (!SM_IS_BUF(t)) s->gv = 0;                                                       /* BUFFER (Lef 3 dec): the newest Sample-button take, at once and every new one */
    else if (sm_gen_rec == 0 && sm_gen_len >= 64 && s->gv != sm_gen_ver + 1) { efs_sample_gtake(ti); s->gv = sm_gen_ver + 1; }
    float mg = t->p[EFS_SM_MON]; s->mon = sm_guard && !s->radio ? 0.f : mg * mg * 2.f;   /* MIC + speaker: no monitor */                                 /* 0 = off .. +6 dB */
    s->ing = efs_exp2((t->p[EFS_SM_ING] * 127.f - 64.f) / 63.f * 4.f);                    /* -24 .. +24 dB, 64 = 0 dB */
    s->rg = efs_exp2((t->p[EFS_SM_RGN] * 127.f - 64.f) / 63.f * 4.f);                     /* IN.GN: the same range, before the recording */
    if (t->engine == GRAIN_ENGINE) { s->mon = 0.f; s->gv = 0; s->radio = 0; s->file = 0; return; }   /* GRAINBRAIN: records the mic (REC) or holds a loaded file; the grains play in efs_grain.h */
    float st = 0.f;                                                                     /* EFS_SM_PITCH unused since 0.118.82: PITCH is the PITCH page's knob (Lef 18 nov) */
    float tu = (t->p[EFS_SM_TUNE] * 127.f - 64.f) / 63.f;                                 /* TUNE +-100 cents */
    float extra = t->pst - (m[EFS_PITCH] * 96.f + t->ps - 44.5137f);                      /* the TUNE drift and modulation on TUNE (not the PITCH macro) */
    float pb = t->p[EFS_PITCH] * 127.f - 64.f;                                          /* the PITCH knob (PITCH page): +-24 ST, 64 = 0 */
    float mp = (float)(int)(pb / 63.f * 24.f + (pb < 0 ? -.5f : .5f)) + (m[EFS_PITCH] - t->p[EFS_PITCH]) * 127.f / 63.f * 24.f;   /* whole semitones + its modulation */
    float semi = st + mp + tu + t->ps + extra;
    float ratio = efs_exp2(semi / 12.f) * t->v.cp * efs_exp2(t->oct * t->v.penv);         /* + CHAOS pitch, ENV.P */
    float base = s->div > 0 ? 1.f / (float)s->div : 1.f;
    float sx = t->p[EFS_SM_STRETCH];
    s->stretch = sx > 0.004f;
    { float xk = sx * 127.f, u = xk <= 1.f ? 0.f : xk <= 32.f ? (xk - 1.f) / 31.f : xk <= 64.f ? 1.f + (xk - 32.f) / 32.f : xk <= 96.f ? 2.f + (xk - 64.f) / 32.f : 3.f + (xk - 96.f) / 31.f; s->lfac = 0.25f * efs_exp2(u); }                       /* 25 % .. 400 %, knob 64 = exactly 100 % */
    if (t->p[EFS_SM_FIT] >= 0.5f && (s->run ? s->wd : s->b - s->a) >= 64.f) {   /* FIT (Lef 5 dec): one hit plays the slice over the whole track length, follows tempo and LENGTH */
        float T = (float)t->len * 60.f / (bpm * 4.f) * CDIV[(int)efs_clamp(t->p[EFS_CDIV] * 8.f, 0.f, 7.f)] * sr;   /* the track length in output samples */
        float nat = (s->run ? s->wd : s->b - s->a) / base * (s->play == 2 ? 2.f : 1.f);                     /* the slice at 100 % (PING plays it twice) */
        s->stretch = 1; s->lfac = efs_clamp(T / nat, 0.25f, 16.f); }
    if (s->stretch) { s->inc = base / s->lfac; s->ginc = base * ratio; }
    else s->inc = base * ratio;
}

static void sm_grain_new(Smp *s, int g) { s->gst[g] = s->pos; }
static void sample_trigger(int ti, Track *t) {
    Smp *s = &smp[ti];
    s->play = 0;
    int L = SM_LEN(s);
    if (L < 64) return;
    /* LENGTH (Lef 18 nov): the part = START + a length, 1 ms .. all, so it moves with START */
    float unit = sr / (float)(s->div > 0 ? s->div : 1) / 1000.f;                    /* buffer samples per ms */
    float s0 = t->p[EFS_SM_START] * (float)L, pl = t->p[EFS_SM_END];
    float len = pl >= 0.996f ? (float)L : unit * efs_exp2(pl * efs_log2((float)L / unit));
    if (len < 16.f) len = 16.f;
    float s1 = s0 + len; if (s1 > (float)L) s1 = (float)L;
    if (s1 - s0 < 16.f) { s0 = s1 - 16.f; if (s0 < 0.f) s0 = 0.f; }
    /* SLICES 1 .. 128 (Lef 26 nov): 1 = the part from START; more = the whole buffer in that many equal slices, START and LENGTH do not count */
    float w = s1 - s0; int n = (int)(t->p[EFS_SM_SLICE] * 127.f + 0.5f) + 1; if (n > 128) n = 128;
    if (n > 1) { s0 = 0.f; w = (float)L / (float)n; while (n > 1 && w < 64.f) { n--; w = (float)L / (float)n; } }
    int k = sm_idx(t->p[EFS_SM_INDEX], n);
    if (!s->rng) s->rng = 0x51ADu + (uint32_t)ti * 7919u;
    float vi = t->p[EFS_SM_VARI];
    if (vi > 0.f && rnd01(&s->rng) < vi) k = (int)(rnd01(&s->rng) * (float)n) % n;
    s->a = s0 + w * (float)k; s->b = s->a + w;
    if (s->b - s->a < 8.f) return;
    int d6 = sm_idx(t->p[EFS_SM_DIR], 6), d = d6 % 3;
    s->loop = d6 >= 3;
    s->dir = d == 1 ? -1 : 1; s->back = 0;
    s->pos = s->dir > 0 ? s->a : s->b - 1.f;
    s->gph[0] = 0.f; s->gph[1] = 0.5f; s->gst[0] = s->gst[1] = s->pos;
    s->play = 1 + (d == 2);                   /* 2 = PING */
    s->wd = w; s->run = 0;
    if (t->p[EFS_SM_RUN] >= 0.5f && d == 0 && !s->loop) { s->b = (float)L; s->run = 1; }   /* SLC.M ENV (Lef 15 dec): on to the end of the sample while the envelope lasts */
}

static inline float sm_read(const int16_t *buf, int L, double x) {
    if (x < 0.0) x = 0.0;
    int i = (int)x; if (i >= L - 1) return (float)buf[L - 1] * (1.f / 32768.f);
    float f = (float)(x - (double)i);
    return ((float)buf[i] + ((float)buf[i + 1] - (float)buf[i]) * f) * (1.f / 32768.f);
}
/* one output sample of the slice; 0 and play off at its end */
static inline float sample_tick(int ti) {
    Smp *s = &smp[ti];
    if (!s->play) return 0.f;
    int L = SM_LEN(s);
    if (L < 2) { s->play = 0; return 0.f; }
    const int16_t *buf = sm_buf[ti];
    float x;
    if (!s->stretch) x = sm_read(buf, L, s->pos);
    else {
        x = 0.f;
        for (int g = 0; g < 2; g++) {
            float ph = s->gph[g], win = efs_sin2pi(ph * 0.5f); win *= win;              /* Hann: the two grains sum to 1 */
            double rp = s->gst[g] + (double)(ph * (float)SM_GRAIN * s->ginc);
            if (rp >= s->a && rp < s->b) x += sm_read(buf, L, rp) * win;
            s->gph[g] += 1.f / (float)SM_GRAIN;
            if (s->gph[g] >= 1.f) { s->gph[g] -= 1.f; sm_grain_new(s, g); }
        }
    }
    float e = s->stretch ? SM_FADE * 4.f : SM_FADE, wq = (s->b - s->a) * 0.25f; if (e > wq) e = wq;   /* fades at the slice edges; short slices: shorter */
    float da = (float)(s->pos - s->a), db = (float)(s->b - s->pos), dm = da < db ? da : db;
    if (dm < e) x *= dm > 0.f ? dm / e : 0.f;
    s->pos += (double)(s->dir * s->inc);
    if (s->pos >= s->b || s->pos < s->a) {
        if (s->play == 2 && (!s->back || s->loop)) { s->back = !s->back; s->dir = -s->dir; s->pos += (double)(2 * s->dir * s->inc); }
        else if (s->loop) s->pos = s->dir > 0 ? s->a : s->b - 1.f;   /* LOOP: back to the start of the slice */
        else s->play = 0;
    }
    return x * s->ing;                                                                  /* GAIN: the sample's level (Lef 18 nov) */
}

/* the input side, every sample of a SAMPLE track: recording and the monitor */
static inline float sample_io(int ti, int n, int bar) {
    Smp *s = &smp[ti];
    float pvo = 0.f;                                                                     /* PLAY (Lef 18 nov): a preview of the whole buffer */
    if (s->pv == 2 && bar) s->pv = 1;
    if (s->pv == 1) { int L = SM_LEN(s); if (L < 2 || s->pvpos >= (double)(L - 1)) s->pv = 0;
        else { pvo = sm_read(sm_buf[ti], L, s->pvpos) * s->ing; s->pvpos += 1.0 / (double)(s->div > 0 ? s->div : 1); } }
    if (s->file) return pvo;                                                             /* FILE: no input, no monitor */
    float x = n < sm_in_n || s->radio || sm_srcm ? (s->radio ? sm_rad[n] : sm_srcm ? sm_mtap[n] : sm_in[n]) * s->rg : 0.f;   /* IN.GN before the recording; GAIN is on the playback and the monitor */
    if (s->rec == 1 && bar) { s->rec = 2; s->len = 0; s->div = s->rdiv; s->pkl = s->rlen; for (int k = 0; k < SM_PKN; k++) sm_pk[ti][k] = 0; }
    if (s->rec == 2) {
        if (s->dcnt == 0) {
            float y = x > 1.f ? 1.f : (x < -1.f ? -1.f : x);
            int q = (int)(y * 32767.f);
            if (s->od) { q += sm_buf[ti][s->rpos]; if (q > 32767) q = 32767; if (q < -32768) q = -32768; }   /* OVERDUB: on top of what is there */
            if (s->rbits < 16) { int sh = 16 - s->rbits; q = (q >> sh) << sh; }
            { int k = (int)((long)s->rpos * SM_PKN / s->pkl), a = q < 0 ? -q : q; if (k < SM_PKN && a > sm_pk[ti][k]) sm_pk[ti][k] = (uint16_t)a; }
            sm_buf[ti][s->rpos++] = (int16_t)q;
            if (s->rpos >= s->rlen) { if (s->od) s->rpos = 0; else { s->len = s->rpos; s->rec = 0; sm_ver[ti]++; sm_newest(ti); } }   /* OVERDUB goes round until stopped */
        }
        if (++s->dcnt >= s->rdiv) s->dcnt = 0;
    }
    return (sm_srcm ? 0.f : x * s->ing * s->mon) + pvo;   /* master source: no monitor, it would feed back */
}
#endif

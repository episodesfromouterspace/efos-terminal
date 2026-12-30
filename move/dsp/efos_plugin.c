/* EFOS Terminal on Ableton Move (Schwung overtake module): the DSP side.
 * The whole EFOS core (core/efs_core.c, the same C the web app runs as WebAssembly) in one Schwung
 * plugin (API v2). The UI (ui.js) sends text commands through set_param("cmd", ...) and reads the
 * position through get_param("pos"). Built without a C library: no allocation, no file I/O, nothing
 * that blocks the audio thread.
 *
 * MIDI clock: Move passes its transport (also when Move follows an external MIDI clock) as realtime
 * bytes; the core follows them (efs_midi_rt in core/efs_core.c, the same code as the web app). */
#include "../../core/efs_core.c"
#include "efos_radio.h"

typedef struct {               /* the start of Schwung's host_api_v1_t (src/host/plugin_api_v1.h), field for field up to what this file uses */
    uint32_t api_version;
    int sample_rate;
    int frames_per_block;
    uint8_t *mapped_memory;
    int audio_out_offset;
    int audio_in_offset;
    void (*log)(const char *msg);
    int (*midi_send_internal)(const uint8_t *msg, int len);
    int (*midi_send_external)(const uint8_t *msg, int len);   /* 4-byte USB-MIDI packet: to USB-A */
} efos_host_t;
static const efos_host_t *host;
#define SR 44100.0

/* ---------- MIDI clock out (MENU > MIDI > CLOCK OUT): 24 per quarter on EFOS's own grid, START / STOP with PLAY.
   Each 16th of the core sends one clock at once and five more spread over the 16th; none while EFOS follows a clock. */
static int mco_on, mco_run, mco_sub, mco_gp;
static long mco_ok, mco_fail;   /* shown in MENU > MIDI > CLOCK SENT */
static double mco_acc;
static void mco_send(uint8_t b) {
    if (!host || !host->midi_send_external) { mco_fail++; return; }
    uint8_t p[4] = { 0x2F, b, 0, 0 };                     /* cable 2 = the USB-A port, CIN F = one byte */
    if (host->midi_send_external(p, 4) || host->midi_send_external(p, 4)) mco_ok++; else mco_fail++;   /* the ring may be full: one retry */
}
static void mco_block(int n) {
    int cs = efs_clock_state(), play = (cs >> 1) & 1, ext = cs & 1, want = mco_on && play && !ext;
    if (!want) { if (mco_run) { mco_send(0xFC); mco_run = 0; } return; }
    if (!mco_run) { mco_send(0xFA); mco_run = 1; mco_gp = -1; }
    int gp = efs_global_pos();
    if (gp != mco_gp) { mco_gp = gp; mco_send(0xF8); mco_sub = 1; mco_acc = 0.0; return; }
    mco_acc += n;
    double spt = SR * 60.0 / ((double)efs_bpm_now() * 24.0);
    while (mco_sub < 6 && mco_acc >= mco_sub * spt) { mco_send(0xF8); mco_sub++; }
}

typedef struct {               /* Schwung's plugin_api_v2_t, field for field */
    uint32_t api_version;
    void *(*create_instance)(const char *module_dir, const char *json_defaults);
    void (*destroy_instance)(void *instance);
    void (*on_midi)(void *instance, const uint8_t *msg, int len, int source);
    void (*set_param)(void *instance, const char *key, const char *val);
    int  (*get_param)(void *instance, const char *key, char *buf, int buf_len);
    int  (*get_error)(void *instance, char *buf, int buf_len);
    void (*render_block)(void *instance, int16_t *out_lr, int frames);
} efos_plugin_api_t;

static int inited;
/* CPU: the share of the block time the render takes (the core's own counter, no libc) */
static double cpu_busy, cpu_span; static float cpu_out;

static inline uint64_t ticks_now(void) {
#if defined(__aarch64__)
    uint64_t v; __asm__ volatile("mrs %0, cntvct_el0" : "=r"(v)); return v;
#else
    return 0;
#endif
}
static inline double ticks_hz(void) {
#if defined(__aarch64__)
    uint64_t v; __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(v)); return v ? (double)v : 1.0;
#else
    return 1.0;
#endif
}


/* ---------- a small text reader: numbers separated by spaces ---------- */
static const char *skip(const char *s) { while (*s == ' ' || *s == '\t' || *s == ',') s++; return s; }
static double rd(const char **ps) {
    const char *s = skip(*ps); int neg = 0; double v = 0.0, f = 0.1;
    if (*s == '-') { neg = 1; s++; } else if (*s == '+') s++;
    while (*s >= '0' && *s <= '9') v = v * 10.0 + (*s++ - '0');
    if (*s == '.') { s++; while (*s >= '0' && *s <= '9') { v += (*s++ - '0') * f; f *= 0.1; } }
    if (*s == 'e' || *s == 'E') { s++; int en = 0, e = 0; if (*s == '-') { en = 1; s++; } else if (*s == '+') s++;
        while (*s >= '0' && *s <= '9') e = e * 10 + (*s++ - '0'); while (e--) v = en ? v * 0.1 : v * 10.0; }
    *ps = s; return neg ? -v : v;
}
static void rest(const char **ps, char *o, int cap, int stop_sp) {   /* a word (up to a space) or the rest of the line (up to a new line or ;) */
    const char *s = skip(*ps); int n = 0;
    while (*s && *s != '\n' && *s != ';' && !(stop_sp && *s == ' ') && n < cap - 1) o[n++] = *s++;
    o[n] = 0; *ps = s;
}
static int more(const char *s) { s = skip(s); return *s && *s != '\n' && *s != ';'; }
static int ri(const char **ps) { return (int)rd(ps); }
static uint32_t ru(const char **ps) { double v = rd(ps); return (uint32_t)(int64_t)v; }

/* one line: a letter (or word) then numbers */
static void line(const char *s) {
    s = skip(s); char c = *s; if (!c) return;
    char w[8]; int n = 0; while (s[n] && s[n] != ' ' && s[n] != '\n' && s[n] != ';' && n < 7) { w[n] = s[n]; n++; } w[n] = 0; s += n;
#define IS(x) (w[0] == x[0] && __builtin_strcmp(w, x) == 0)
    if (IS("B")) efs_set_bpm((float)rd(&s));
    else if (IS("M")) efs_master_len(ri(&s));
    else if (IS("V")) efs_set_volume((float)rd(&s));
    else if (IS("G")) { int k = 0; while (more(s)) efs_set_global(k++, (float)rd(&s)); }
    else if (IS("P")) { int t = ri(&s), k = 0; while (more(s)) efs_set_param(t, k++, (float)rd(&s)); }
    else if (IS("R")) { int t = ri(&s), k = 0; while (more(s)) efs_set_route(t, k++, ri(&s)); }
    else if (IS("D")) { int t = ri(&s), k = 0; while (more(s)) efs_set_mdest(t, k++, ri(&s)); }
    else if (IS("U")) { int t = ri(&s); efs_set_mute(t, ri(&s)); }
    else if (IS("L")) { int t = ri(&s); efs_set_length(t, ri(&s)); }
    else if (IS("S")) { int t = ri(&s); uint32_t w[8] = { 0 }; for (int k = 0; k < 8 && more(s); k++) w[k] = ru(&s); efs_set_steps(t, w[0], w[1], w[2], w[3]); efs_set_ghost(t, w[4], w[5], w[6], w[7]); }   /* 128 steps + VAR.2 ghosts */
    else if (IS("O")) { int t = ri(&s); efs_micro_clear(t); while (more(s)) { int st = ri(&s), o = ri(&s); efs_micro_set(t, st, o, ri(&s)); } }   /* TURING+: delay and velocity per step */
    else if (IS("lv")) { int t = ri(&s); float v = (float)rd(&s); efs_live_hit(t, v, (float)rd(&s)); }   /* TURING+ pad: track, pressure 0..1, quantize 0..1 */
    else if (IS("LK")) { int t = ri(&s); efs_set_loop_lock(t, ri(&s)); }   /* LOOP LOCK */
    else if (IS("Y")) { int t = ri(&s), k = 0; while (more(s)) efs_set_prio(t, k++, ri(&s)); }   /* TRIG.D: rank of every step */
    else if (IS("Q")) { int t = ri(&s), k = 0; while (more(s)) efs_set_cond(t, k++, ri(&s)); }   /* TRIG CONDITIONS per step */
    else if (IS("OT")) { int m = ri(&s), c[64], n = 0; while (more(s) && n < 64) c[n++] = ri(&s); efs_set_oto(m, n, c); }   /* OTOMAT: track mask, cells */
    else if (IS("F")) efs_set_fill(ri(&s));                 /* FILL held: one bit per track */
    else if (IS("LB")) efs_set_last(ri(&s));                /* LAST: the bar before a preset change */
    else if (IS("A")) { int t = ri(&s); uint32_t w[8] = { 0 }; for (int k = 0; k < 8 && more(s); k++) w[k] = ru(&s); efs_set_acid(t, w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7]); }   /* ACID slides, accents */
    else if (IS("N")) { int t = ri(&s), k = 0; int pl = ri(&s); while (more(s)) efs_set_note(t, k++, (float)rd(&s)); efs_set_pitch_length(t, pl); }
    else if (IS("C")) { int t = ri(&s), k = 0, cnt = ri(&s); efs_set_scale_notes(t, cnt); while (more(s) && k < cnt) efs_scale_note(t, k++, (float)rd(&s)); }
    else if (IS("H")) { int t = ri(&s), k = 0; while (more(s)) { float a = (float)rd(&s); efs_set_chord(t, k++, a, (float)rd(&s)); } }
    else if (IS("K")) { int t = ri(&s), l = ri(&s), p = ri(&s), k = 0; efs_lock_lane(t, l, p); while (more(s)) efs_lock_step(t, l, k++, (float)rd(&s)); }
    else if (IS("GL")) efs_glock_len(ri(&s));
    else if (IS("GK")) { int l = ri(&s), p = ri(&s), k = 0; efs_glock_lane(l, p); while (more(s)) efs_glock_step(l, k++, (float)rd(&s)); }
    else if (IS("rs")) { int t = ri(&s); efs_reseed(t, ri(&s)); }
    else if (IS("st")) { int t = ri(&s); efs_stutter(t, ri(&s)); }
    else if (IS("cap")) efs_cap(ri(&s));
    else if (IS("cev")) { int a = ri(&s), b = ri(&s); efs_cap_evo(a, b, ri(&s)); }
    else if (IS("clr")) efs_clear();
    else if (IS("rep")) efs_repeat(ri(&s));
    else if (IS("rept")) { int t = ri(&s); efs_repeat_track(t, ri(&s)); }
    else if (IS("swr")) efs_sweep_restart();
    else if (IS("rpt")) { int t = ri(&s); efs_rpt(t, ri(&s)); }
    else if (IS("trig")) { int t = ri(&s); efs_trigger(t, (float)rd(&s)); }
    else if (IS("prev")) { int t = ri(&s); efs_preview(t, (float)rd(&s)); }
    else if (IS("prevs")) { int t = ri(&s); efs_preview_step(t, ri(&s)); }
    else if (IS("play")) efs_play(ri(&s));
    else if (IS("rr")) { if (rad.want) radio_new(); }                  /* RND.R: a new random station */
    else if (IS("rt")) { rest(&s, rad.purl, sizeof rad.purl, 1); rest(&s, rad.pname, sizeof rad.pname, 0); rad.pend = 1; if (rad.want) radio_go(); }   /* a saved station: stream url, name */
    else if (IS("rfp")) { int i = ri(&s); if (i >= 0 && i < rad.nres && rad.want) radio_tune(rad.rurl[i], rad.rname[i]); }   /* SEARCH: tune result i */
    else if (IS("rfs")) { rest(&s, rad.pq, sizeof rad.pq, 0); rad.pend = 3; if (rad.want) radio_go(); }                                                       /* SEARCH: a list of stations with these words */
    else if (IS("rq")) { rest(&s, rad.pq, sizeof rad.pq, 0); rad.pend = 2; if (rad.want) radio_go(); }                                                   /* FIND: words to search for */
    else if (IS("smr")) { int t = ri(&s); efs_sample_rec(t, ri(&s)); }   /* SAMPLE: REC on / off */
    else if (IS("prof")) efs_prof_set(ri(&s));                           /* MONITOR on / off */
    else if (IS("sms")) efs_sample_src(ri(&s));                          /* SAMPLE: record source (0 input, 1 master) */
    else if (IS("smp")) { int t = ri(&s); efs_sample_preview(t, ri(&s)); }   /* SAMPLE: PLAY on / off */
    else if (IS("sgr")) efs_sample_grec(ri(&s));                         /* the Sample button: GENERAL buffer on / off */
    else if (IS("sgt")) efs_sample_gtake(ri(&s));                        /* its newest take into a SAMPLE track */
    else if (IS("smg")) efs_sample_guard(ri(&s));                       /* SAMPLE: speaker on + internal mic = no MIC monitor */
    else if (IS("co")) mco_on = ri(&s) != 0;            /* MIDI clock out on / off */
    else if (IS("ck")) efs_clock_follow(ri(&s));           /* follow Move's clock only when Move itself follows an external clock */                  /* the core ignores it while a MIDI clock leads */
#undef IS
}
static void commands_now(const char *s) {
    while (*s) { line(s); while (*s && *s != '\n' && *s != ';') s++; if (*s) s++; }
}
/* PRESET SWITCH (1.0.8): the app hands over the whole new preset a few 16ths before the bar line, marked STG; it is kept here and applied
   in the audio thread in the block that holds the bar line, so the new pattern and sound start exactly on step 1 */
#define STG_CAP 262144
static char stg_buf[STG_CAP]; static int stg_len, stg_age;
static void stage_apply(void) { if (stg_len) { stg_buf[stg_len] = 0; commands_now(stg_buf); } stg_len = 0; stg_age = 0; }
static void commands(const char *s) {
    if (s[0] == 'S' && s[1] == 'T' && s[2] == 'G' && s[3] == '\n') {
        int n = 0; s += 4; while (s[n]) n++;
        if (efs_bar_eta() < 0.0 || stg_len + n + 2 >= STG_CAP) { stage_apply(); commands_now(s); return; }   /* stopped, or too big: at once */
        for (int i = 0; i < n; i++) stg_buf[stg_len + i] = s[i];
        stg_len += n; stg_buf[stg_len++] = '\n'; stg_age = 0; return;
    }
    commands_now(s);
}

/* ---------- small number writer for get_param ---------- */
static int wint(char *b, int n, int cap, long v) {
    char t[24]; int k = 0, neg = v < 0; unsigned long u = neg ? (unsigned long)(-v) : (unsigned long)v;
    do { t[k++] = (char)('0' + u % 10); u /= 10; } while (u && k < 22);
    if (neg && n < cap - 1) b[n++] = '-';
    while (k && n < cap - 1) b[n++] = t[--k];
    return n;
}
static int wsp(char *b, int n, int cap) { if (n < cap - 1) b[n++] = ' '; return n; }

/* ---------- SAMPLE buffers to and from the UI (WAV files are read and written in the UI process, never here) ----------
 * The samples travel as base64 of 16-bit little-endian: set_param smb "track len div", smd "offset base64", smc;
 * get_param smi = "len div version rec" for the 8 tracks, smx<track>:<offset> = base64 of the next samples. */
static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static int b64v(char c) { return c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1; }
#define SMD_N 16384
static int16_t smd_tmp[SMD_N];
static void sm_data(const char *s) {
    int off = ri(&s); s = skip(s);
    uint8_t *o = (uint8_t *)smd_tmp; int n = 0; uint32_t acc = 0; int bits = 0;
    for (; *s && n < SMD_N * 2; s++) { int v = b64v(*s); if (v < 0) { if (*s == '=') break; continue; }
        acc = (acc << 6) | (uint32_t)v; bits += 6; if (bits >= 8) { bits -= 8; o[n++] = (uint8_t)(acc >> bits); } }
    efs_sample_load_data(off, smd_tmp, n / 2);
}
/* WAVETABLE files: wtb "slot frames pool-offset", wtd "sample-index base64" (frames x 2048), wte, wtx "slot" (empties it) */
static void wt_data(const char *s) {
    int off = ri(&s); s = skip(s);
    uint8_t *o = (uint8_t *)smd_tmp; int n = 0; uint32_t acc = 0; int bits = 0;
    for (; *s && n < SMD_N * 2; s++) { int v = b64v(*s); if (v < 0) { if (*s == '=') break; continue; }
        acc = (acc << 6) | (uint32_t)v; bits += 6; if (bits >= 8) { bits -= 8; o[n++] = (uint8_t)(acc >> bits); } }
    efs_wt_load_data(off, smd_tmp, n / 2);
}
static int sm_out(const char *key, char *b, int cap) {          /* "smx<t>:<off>" */
    int t = key[3] - '0'; if (t < 0 || t > EFS_TRACKS || key[4] != ':') return -1;   /* t = 8: the Sample-button take */
    const char *q = key + 5; int off = ri(&q), info[4]; if (t < EFS_TRACKS) efs_sample_info(t, info); else info[0] = efs_sample_glen();
    int n = info[0] - off; if (n < 0) n = 0;
    int most = (cap - 8) / 8 * 3; if (n > most) n = most; if (n > SMD_N) n = SMD_N;   /* 4 characters per 3 bytes */
    const uint8_t *x = (const uint8_t *)(efs_sample_data(t) + off); int bytes = n * 2, k = 0;
    for (int i = 0; i < bytes; i += 3) {
        uint32_t v = (uint32_t)x[i] << 16 | (i + 1 < bytes ? (uint32_t)x[i + 1] << 8 : 0) | (i + 2 < bytes ? x[i + 2] : 0);
        b[k++] = B64[v >> 18 & 63]; b[k++] = B64[v >> 12 & 63];
        b[k++] = i + 1 < bytes ? B64[v >> 6 & 63] : '='; b[k++] = i + 2 < bytes ? B64[v & 63] : '=';
    }
    b[k] = 0; return k;
}

/* ---------- plugin entry points ---------- */
static int dummy_instance;
static void *create_instance(const char *dir, const char *defaults) {
    (void)dir; (void)defaults;
    efs_init((float)SR); inited = 1;
    efs_clock_follow(0); efs_play(0); efs_clock_follow(1);   /* a (re)loaded EFOS starts stopped: the core's statics outlive an unload */
    return &dummy_instance;
}
static void destroy_instance(void *inst) { (void)inst; efs_play(0); if (mco_run) { mco_send(0xFC); mco_run = 0; } }

/* MIDI IN monitor (MENU > MIDI > MIDI IN, Lef 6 dec): everything the host passes to the DSP, by source, with the last 16 messages (packed
   source << 24 | status << 16 | d1 << 8 | d2), so a controller is seen even when the UI callbacks do not fire */
static volatile long md_seq, md_c[4], md_clk; static volatile unsigned long md_ring[16];
static void on_midi(void *inst, const uint8_t *m, int len, int source) {
    (void)inst;
    if (len >= 1 && m[0] >= 0xF8) efs_midi_rt(m[0]);       /* clock, start, continue, stop: the core follows (efs_core.c) */
    md_c[source < 0 || source > 3 ? 3 : source]++;
    if (len < 1) return;
    if (m[0] == 0xF8) { md_clk++; return; }
    if (len == 4 && m[0] < 16 && m[1] >= 0x80) { m++; len = 3; }   /* a USB-MIDI packet: the plain message */
    unsigned long v = ((unsigned long)(source & 3) << 24) | ((unsigned long)m[0] << 16) | (len > 1 ? (unsigned long)m[1] << 8 : 0) | (len > 2 ? m[2] : 0);
    md_ring[md_seq & 15] = v; md_seq++;
}

static void set_param(void *inst, const char *key, const char *val) {
    (void)inst;
    if (!key || !val) return;
    if (key[0] == 'c' && key[1] == 'm' && key[2] == 'd' && key[3] == 0) commands(val);
    else if (__builtin_strcmp(key, "smd") == 0) sm_data(val);
    else if (__builtin_strcmp(key, "smb") == 0) { const char *s = val; int t = ri(&s), len = ri(&s); efs_sample_load_begin(t, len, ri(&s)); }
    else if (__builtin_strcmp(key, "smc") == 0) efs_sample_load_commit();
    else if (__builtin_strcmp(key, "wtd") == 0) wt_data(val);
    else if (__builtin_strcmp(key, "wtb") == 0) { const char *s = val; int sl = ri(&s), fr = ri(&s); efs_wt_load_begin(sl, fr, ri(&s)); }
    else if (__builtin_strcmp(key, "wte") == 0) efs_wt_load_end();
    else if (__builtin_strcmp(key, "wtx") == 0) { const char *s = val; efs_wt_clear(ri(&s)); }
}

static int get_param(void *inst, const char *key, char *b, int cap) {
    (void)inst;
    if (!key || cap < 64) return -1;
    if (__builtin_strcmp(key, "mco") == 0) {             /* clock out: has the host a send function, clocks sent, clocks failed */
        int n = wint(b, 0, cap, host && host->midi_send_external ? 1 : 0);
        n = wsp(b, n, cap); n = wint(b, n, cap, mco_ok); n = wsp(b, n, cap); n = wint(b, n, cap, mco_fail);
        b[n] = 0; return n;
    }
    if (__builtin_strcmp(key, "midmon") == 0) {           /* total, per source 0..3, clocks, then the last 16 messages oldest first */
        int n = wint(b, 0, cap, md_seq);
        for (int i = 0; i < 4; i++) { n = wsp(b, n, cap); n = wint(b, n, cap, md_c[i]); }
        n = wsp(b, n, cap); n = wint(b, n, cap, md_clk);
        long q = md_seq, from = q > 16 ? q - 16 : 0;
        for (long i = from; i < q; i++) { n = wsp(b, n, cap); n = wint(b, n, cap, (long)md_ring[i & 15]); }
        b[n] = 0; return n;
    }
    if (__builtin_strcmp(key, "prof") == 0) {            /* MONITOR: counter frequency, blocks, then the 28 time sums (slots: see efs_core.c) */
        int n = wint(b, 0, cap, (long)efs_prof_freq()); n = wsp(b, n, cap); n = wint(b, n, cap, (long)efs_prof_blocks());
        for (int i = 0; i < 28; i++) { n = wsp(b, n, cap); n = wint(b, n, cap, (long)efs_prof_get(i)); }
        b[n] = 0; return n;
    }
    if (__builtin_strcmp(key, "radio") == 0) return radio_status(b, cap);
    if (__builtin_strcmp(key, "radres") == 0) {          /* the SEARCH answer: "0" still asking, "1" ready, then one name per line (rfp i tunes one) */
        int n = 0; if (cap < 4) return 0; b[n++] = rad.lst ? '1' : '0';
        if (rad.lst) for (int i = 0; i < rad.nres; i++) {
            int need = r_len(rad.rname[i]) + 2; if (n + need >= cap) break;
            b[n++] = '\n'; for (int k = 0; rad.rname[i][k]; k++) b[n++] = rad.rname[i][k]; }
        b[n] = 0; return n;
    }
    if (__builtin_strcmp(key, "radiou") == 0) { int i = 0; while (rad.url[i] && i < cap - 1) { b[i] = rad.url[i]; i++; } b[i] = 0; return i; }   /* the url of the station that plays (SAVE) */
    if (__builtin_strcmp(key, "fxcpu") == 0) {           /* MENU > VERSION: % of one core x 1000 for one slot of each effect type */
        int n = 0; static volatile float sink;
        for (int ty = 0; ty < FX_TYPES; ty++) {
            uint64_t t0 = ticks_now(); sink += efs_fx_bench(ty, (int)(SR / 10));
            double used = (double)(ticks_now() - t0) / ticks_hz();
            if (n) n = wsp(b, n, cap); n = wint(b, n, cap, (long)(used / 0.1 * 100000.0));
        }
        b[n] = 0; return n;
    }
    if (__builtin_strcmp(key, "smi") == 0) {             /* SAMPLE buffers: len div version rec, per track */
        int n = 0, o[4];
        for (int i = 0; i < EFS_TRACKS; i++) { efs_sample_info(i, o); for (int k = 0; k < 4; k++) { if (n) n = wsp(b, n, cap); n = wint(b, n, cap, o[k]); } }
        b[n] = 0; return n;
    }
    if (__builtin_strcmp(key, "smg") == 0) { int n = wint(b, 0, cap, efs_sample_glen()); b[n] = 0; return n; }   /* the Sample-button take's length (0 = none or recording) */
    if (key[0] == 's' && key[1] == 'm' && key[2] == 'x') return sm_out(key, b, cap);
    if (key[0] == 'w' && key[1] == 'a' && key[2] == 'v' && key[3] == 'e' && key[4] >= '0' && key[4] <= '7' && !key[5]) {   /* SAMPLE: the screen's waveform of track N */
        int info[5], k = 0; uint8_t pk[128];
        efs_sample_wave(key[4] - '0', info, pk);
        for (int i = 0; i < 5; i++) { k = wint(b, k, cap, info[i]); k = wsp(b, k, cap); }
        for (int i = 0; i < 128 && k < cap - 1; i++) b[k++] = (char)('0' + pk[i]);
        b[k] = 0; return k;
    }   /* RADIO: OFF / SEARCHING / CONNECTING / PLAYING name / NO STATION */
    if (__builtin_strcmp(key, "pos") == 0) {
        int n = 0;
        n = wint(b, n, cap, efs_global_pos());
        for (int i = 0; i < EFS_TRACKS; i++) { n = wsp(b, n, cap); n = wint(b, n, cap, efs_track_pos(i)); }
        for (int i = 0; i < EFS_TRACKS; i++) { n = wsp(b, n, cap); n = wint(b, n, cap, efs_track_loops(i)); }
        for (int i = 0; i < EFS_TRACKS; i++) { n = wsp(b, n, cap); n = wint(b, n, cap, efs_pitch_pos(i)); }
        n = wsp(b, n, cap); n = wint(b, n, cap, efs_hits());
        n = wsp(b, n, cap); n = wint(b, n, cap, (long)(efs_comp_gr() * 100.f));        /* dB x 100 */
        n = wsp(b, n, cap); n = wint(b, n, cap, (efs_clock_state() >> 1) & 1);
        n = wsp(b, n, cap); n = wint(b, n, cap, efs_clock_state() & 1);
        n = wsp(b, n, cap); n = wint(b, n, cap, (long)(efs_bpm_now() * 10.f + 0.5f));            /* tempo x 10 */
        n = wsp(b, n, cap); n = wint(b, n, cap, (long)(cpu_out * 1000.f));              /* CPU x 1000 */
        for (int i = 0; i < EFS_TRACKS; i++) { n = wsp(b, n, cap); n = wint(b, n, cap, efs_fx_now(i)); }   /* slot types sounding (TYPE.1 / TYPE.2) */
        n = wsp(b, n, cap); n = wint(b, n, cap, efs_sample_state());                     /* SAMPLE: tracks recording (bits) */
        n = wsp(b, n, cap); n = wint(b, n, cap, efs_sample_gstate());                    /* GENERAL buffer: take x 4, +1 recording, +2 there */
        n = wsp(b, n, cap); n = wint(b, n, cap, (long)(efs_out_peak() * 1000.f));      /* OUT peak x 1000, before the ceiling */
        for (int i = 0; i < EFS_TRACKS; i++) { n = wsp(b, n, cap); n = wint(b, n, cap, (long)(efs_track_peak(i) * 1000.f)); }   /* each track's peak x 1000 (clip warning on LEVEL) */
        for (int k = 0; k < 5; k++) { n = wsp(b, n, cap); n = wint(b, n, cap, efs_live_get(k)); }   /* the last live hit: counter, track, step, delay, velocity */
        b[n] = 0; return n;
    }
    return -1;
}

static void render_block(void *inst, int16_t *out, int frames) {
    (void)inst;
    if (!inited) { for (int i = 0; i < frames * 2; i++) out[i] = 0; return; }
    uint64_t t0 = ticks_now();
    for (int o = 0; o < frames; o += EFS_MAX_BLOCK) {
        int n = frames - o; if (n > EFS_MAX_BLOCK) n = EFS_MAX_BLOCK;
        if (stg_len) { double eta = efs_bar_eta(); if (eta < 0.0 || eta <= (double)n || ++stg_age > 4000) stage_apply(); }   /* the bar line is in this block: the staged preset goes in first */
        if (host && host->mapped_memory && host->audio_in_offset > 0)            /* the audio input (mic or line-in) for SAMPLE */
            efs_input((const int16_t *)(host->mapped_memory + host->audio_in_offset) + o * 2, n);
        rad.want = efs_radio_wanted();
        efs_radio_input(radio_block(n), n);                                     /* RADIO: the stream, when a track wants it */
        efs_render(n);
        mco_block(n);
        const float *L = efs_out_l(), *R = efs_out_r();
        for (int i = 0; i < n; i++) {
            float l = L[i] * 32767.f, r = R[i] * 32767.f;
            if (!(l == l)) l = 0.f; if (!(r == r)) r = 0.f;
            if (l > 32767.f) l = 32767.f; if (l < -32768.f) l = -32768.f;
            if (r > 32767.f) r = 32767.f; if (r < -32768.f) r = -32768.f;
            out[(o + i) * 2] = (int16_t)l; out[(o + i) * 2 + 1] = (int16_t)r;
        }
    }
    double used = (double)(ticks_now() - t0) / ticks_hz();
    cpu_busy += used; cpu_span += frames / SR;
    if (cpu_span >= 0.5) { cpu_out = (float)(cpu_busy / cpu_span); cpu_busy = cpu_span = 0.0; }
}

static efos_plugin_api_t api = {
    .api_version = 2,
    .create_instance = create_instance,
    .destroy_instance = destroy_instance,
    .on_midi = on_midi,
    .set_param = set_param,
    .get_param = get_param,
    .get_error = 0,
    .render_block = render_block,
};

__attribute__((visibility("default")))
efos_plugin_api_t *move_plugin_init_v2(const efos_host_t *h) { host = h; return &api; }

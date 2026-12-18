/* Loads the module's DSP (built for this computer), plays the commands the UI sent, renders audio,
 * and checks the MIDI clock follow. Build and run:
 *   gcc -O2 -o /tmp/dsp_test move/test/dsp_test.c -ldl && /tmp/dsp_test dsp_x86.so cmds.txt out.wav */
#include <dlfcn.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint32_t v; int sr, fpb; uint8_t *mem; int out_off, in_off; void *log, *mi, *me; } host_t;
typedef struct {
    uint32_t api_version;
    void *(*create_instance)(const char *, const char *);
    void (*destroy_instance)(void *);
    void (*on_midi)(void *, const uint8_t *, int, int);
    void (*set_param)(void *, const char *, const char *);
    int (*get_param)(void *, const char *, char *, int);
    int (*get_error)(void *, char *, int);
    void (*render_block)(void *, int16_t *, int);
} api_t;

static api_t *A; static void *I;
static int16_t buf[256];
static double rms_acc; static long rms_n; static FILE *wav;
static void block(void) { A->render_block(I, buf, 128); for (int i = 0; i < 256; i++) { rms_acc += (double)buf[i] * buf[i]; rms_n++; } if (wav) fwrite(buf, 2, 256, wav); }
static void pos(int *g, int *play, int *ext, double *bpm) { char b[512]; A->get_param(I, "pos", b, sizeof b);
    int v[32] = {0}, n = 0; char *s = b; while (*s && n < 32) { v[n++] = (int)strtol(s, &s, 10); while (*s == ' ') s++; }
    *g = v[0]; *play = v[27]; *ext = v[28]; *bpm = v[29] / 10.0; }

int main(int argc, char **argv) {
    void *h = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL); if (!h) { printf("dlopen: %s\n", dlerror()); return 1; }
    api_t *(*init)(const host_t *) = (api_t *(*)(const host_t *))dlsym(h, "move_plugin_init_v2");
    host_t host = { 1, 44100, 128, 0, 0, 0, 0, 0, 0 }; A = init(&host); I = A->create_instance(".", NULL);
    wav = argc > 3 ? fopen(argv[3], "wb") : NULL;
    if (wav) { uint8_t hd[44] = {0}; fwrite(hd, 1, 44, wav); }
    /* the UI's messages, separated by --- lines */
    FILE *f = fopen(argv[2], "rb"); fseek(f, 0, SEEK_END); long L = ftell(f); fseek(f, 0, SEEK_SET);
    char *all = malloc(L + 1); fread(all, 1, L, f); all[L] = 0; fclose(f);
    int msgs = 0; for (char *p = all; p; ) { char *q = strstr(p, "\n---\n"); if (q) *q = 0;
        if (!strstr(p, "play 0")) { A->set_param(I, "cmd", p); msgs++; } p = q ? q + 5 : NULL; }
    A->set_param(I, "cmd", "play 1");
    int g, play, ext; double bpm;
    for (int i = 0; i < 344 * 4; i++) block();
    pos(&g, &play, &ext, &bpm);
    double rms = sqrt(rms_acc / rms_n);
    printf("messages %d | 4 s internal play: g=%d play=%d bpm=%.1f rms=%.0f (%.1f dBFS)\n", msgs, g, play, bpm, rms, 20 * log10(rms / 32768 + 1e-12));
    int ok = rms > 30 && g >= 30 && g <= 34;
    /* stop, then an external clock at 132 BPM with START: EFOS must follow, from step 1 */
    A->set_param(I, "cmd", "play 0"); for (int i = 0; i < 100; i++) block();
    double spc = 44100.0 * 60.0 / (132.0 * 24.0), next = 0.0, t = 0.0; long ticks = 0;
    uint8_t fa = 0xFA, f8 = 0xF8, fc = 0xFC;
    A->on_midi(I, &fa, 1, 2);
    unsigned jitter_seed = 1;
    for (int b = 0; b < 344 * 8; b++) {
        while (next < t + 128) { A->on_midi(I, &f8, 1, 2); ticks++; jitter_seed = jitter_seed * 1103515245 + 12345;
            next = ticks * spc + ((int)((jitter_seed >> 16) % 200) - 100); }       /* +-2 ms jitter per clock */
        block(); t += 128;
        { static int lg = -9; static double maxd; int g2, p2, e2; double b2; pos(&g2, &p2, &e2, &b2);
          if (g2 != lg && g2 >= 0) { lg = g2; double d = t - g2 * 6 * spc; if (g2 > 16 && fabs(d) > maxd) maxd = fabs(d);
            if (g2 == 64) printf("step timing vs clock, 16ths 17-64: worst %.1f ms (block size 2.9 ms)\n", maxd / 44.1); } }
        static long seen; if ((ticks == 24 * 4 * 2 + 1 || ticks == 24 * 4 * 4 + 1 || ticks == 24 * 4 * 8 + 1) && seen != ticks) { seen = ticks; pos(&g, &play, &ext, &bpm);
            printf("clock tick %ld (16th %ld): EFOS 16th %d  play=%d ext=%d bpm=%.1f\n", ticks, (ticks - 1) / 6, g, play, ext, bpm);
            if (abs(g - (int)((ticks - 1) / 6)) > 1 || fabs(bpm - 132.0) > 0.5) ok = 0; }
    }
    A->on_midi(I, &fc, 1, 2); for (int i = 0; i < 4; i++) block();
    pos(&g, &play, &ext, &bpm); printf("after STOP: g=%d play=%d ext=%d\n", g, play, ext); if (play || g != -1) ok = 0;
    A->on_midi(I, &fa, 1, 2); A->on_midi(I, &f8, 1, 2); for (int i = 0; i < 2; i++) block();
    pos(&g, &play, &ext, &bpm); printf("START again: g=%d play=%d\n", g, play); if (!play || g != 0) ok = 0;
    /* the field case: a clock ticks with no START (e.g. Move's own set), then PLAY on EFOS must start at once */
    A->on_midi(I, &fc, 1, 2); for (int i = 0; i < 4; i++) block();
    { double nx = 0.0, tt = 0.0; long tk = 0; for (int b = 0; b < 344 * 2; b++) {
        while (nx < tt + 128) { A->on_midi(I, &f8, 1, 2); tk++; nx = tk * spc; }
        if (b == 344) A->set_param(I, "cmd", "play 1");
        block(); tt += 128; }
      pos(&g, &play, &ext, &bpm); printf("PLAY on a running clock (no START): g=%d play=%d ext=%d\n", g, play, ext);
      if (!play || g < 7 || g > 10) ok = 0; }   /* ~1 s at 132 BPM = 8.8 16ths */
    /* Move plays on its own clock (no MIDI sync): the UI sends "ck 0", the clock is ignored, EFOS's own tempo leads */
    A->set_param(I, "cmd", "ck 0\nB 97\nplay 0"); for (int i = 0; i < 4; i++) block();
    for (int b = 0; b < 344; b++) { A->on_midi(I, &f8, 1, 2); block(); }
    pos(&g, &play, &ext, &bpm); printf("ck 0 with clock ticking: ext=%d bpm=%.1f (want 0, 97.0)\n", ext, bpm); if (ext || fabs(bpm - 97.0) > 0.05) ok = 0;
    A->set_param(I, "cmd", "ck 1");
    if (wav) { long n = ftell(wav) - 44; uint8_t hd[44]; memcpy(hd, "RIFF", 4); uint32_t v = n + 36; memcpy(hd + 4, &v, 4);
        memcpy(hd + 8, "WAVEfmt ", 8); v = 16; memcpy(hd + 16, &v, 4); uint16_t s = 1; memcpy(hd + 20, &s, 2); s = 2; memcpy(hd + 22, &s, 2);
        v = 44100; memcpy(hd + 24, &v, 4); v = 44100 * 4; memcpy(hd + 28, &v, 4); s = 4; memcpy(hd + 32, &s, 2); s = 16; memcpy(hd + 34, &s, 2);
        memcpy(hd + 36, "data", 4); v = n; memcpy(hd + 40, &v, 4); fseek(wav, 0, SEEK_SET); fwrite(hd, 1, 44, wav); fclose(wav); }
    printf(ok ? "PASS\n" : "FAIL\n");
    return ok ? 0 : 1;
}

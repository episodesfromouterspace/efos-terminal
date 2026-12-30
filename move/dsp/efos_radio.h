/* RADIO for the SAMPLE engine (Lef 18 nov): a random internet radio station over Wi-Fi as the input of SAMPLE tracks
 * with ALGO RADIO. Built without a C library, like the rest of the DSP: the network is a few Linux system calls
 * (non-blocking sockets), polled once per audio block, so nothing ever waits.
 *
 *   1. Station: Radio Browser (radio-browser.info, a free, open directory, no key), plain http, one random MP3
 *      station that is not https: /json/stations/search?codec=MP3&is_https=false&hidebroken=true&order=random&limit=1
 *   2. Stream: http GET of its url_resolved (redirects followed), ICY or HTTP, MP3 frames decoded with minimp3
 *      (lieff, CC0), mixed to mono, resampled to 44.1 kHz, into a 3 s buffer; it plays once 0.5 s is in.
 *   3. DNS: one UDP query (type A) to the first nameserver in /etc/resolv.conf.
 * https stations are skipped for now (no TLS); a failed station tries another one, up to 5 times. */
#ifndef EFOS_RADIO_H
#define EFOS_RADIO_H

#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
#define MINIMP3_IMPLEMENTATION
#include "minimp3.h"

/* ---------- system calls (Linux): aarch64 on the Move, x86_64 for the tests on a computer ---------- */
#if defined(__aarch64__)
enum { SYS_openat = 56, SYS_close = 57, SYS_read = 63, SYS_socket = 198, SYS_connect = 203, SYS_sendto = 206, SYS_recvfrom = 207 };
static long rsys(long n, long a, long b, long c, long d, long e, long f) {
    register long x8 __asm__("x8") = n, x0 __asm__("x0") = a, x1 __asm__("x1") = b, x2 __asm__("x2") = c,
                  x3 __asm__("x3") = d, x4 __asm__("x4") = e, x5 __asm__("x5") = f;
    __asm__ volatile("svc 0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5) : "memory", "cc");
    return x0;
}
#define RADIO_OK 1
#elif defined(__x86_64__)
enum { SYS_read = 0, SYS_close = 3, SYS_socket = 41, SYS_connect = 42, SYS_sendto = 44, SYS_recvfrom = 45, SYS_openat = 257 };
static long rsys(long n, long a, long b, long c, long d, long e, long f) {
    long r; register long r10 __asm__("r10") = d, r8 __asm__("r8") = e, r9 __asm__("r9") = f;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9) : "rcx", "r11", "memory");
    return r;
}
#define RADIO_OK 1
#else
#define RADIO_OK 0
static long rsys(long n, long a, long b, long c, long d, long e, long f) { (void)n; (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; return -1; }
#endif
#define R_AF_INET 2
#define R_SOCK_STREAM 1
#define R_SOCK_DGRAM 2
#define R_SOCK_NONBLOCK 04000
#define R_EAGAIN 11
#define R_EINPROGRESS 115
#define R_EALREADY 114
#define R_EISCONN 106
typedef struct { uint16_t fam, port; uint8_t addr[4]; uint8_t zero[8]; } RSockIn;

/* ---------- state ---------- */
enum { RS_OFF, RS_DNS, RS_CONNECT, RS_SEND, RS_HEAD, RS_BODY, RS_WAIT, RS_ERR };
#define R_NET 65536                         /* bytes from the network, not yet decoded */
#define R_PCM (44100 * 3)                   /* decoded, resampled, mono: 3 s */
static struct {
    int st, phase;                          /* phase 0 = asking the directory, 1 = the stream */
    int fd, dfd, tries, redirects, wait;    /* wait: blocks to wait before the next try */
    char host[128], path[512], name[64], api[64], why[24];   /* why: the last failure, shown after NO STATION */
    int code;                               /* the last HTTP code */
    uint8_t ip[4]; int port;
    char req[768]; int rlen, rsent;
    uint8_t net[R_NET]; int nlen;           /* raw bytes in */
    int hdone;                              /* header parsed */
    long dt;                                /* blocks spent in this state (time-outs) */
    mp3dec_t dec; short pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    float buf[R_PCM]; int w, r, fill, playing;
    double rpos; float last; int srate;     /* resampler: position in the frame, the last sample */
    float out[128];
    int want;
    uint32_t rng;
    char url[512];                          /* the stream url of the station that plays (a saved station is this url) */
    char q[48]; int qmode, qoff, fixed;     /* FIND: qmode 1 = by name, 2 = by tag; qoff = the next best one after a failure; fixed = a saved station (no other one on failure) */
    int nres, lst; char rname[8][44], rurl[8][256], pvu[512], pvn[48];   /* SEARCH (qmode 3): up to 8 results (name, http url); lst = the answer is in; pv = the station that played before */
    int pend; char purl[512], pname[48], pq[48];   /* a request that came while no SAMPLE track wanted the radio: runs when it does */
} rad;
static const char *R_API = "all.api.radio-browser.info";   /* round-robin name: always the servers that run now (Lef test 22 nov) */
static const char *r_why_set;              /* a failure reason given by the step that failed */

static int r_len(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void r_cpy(char *d, const char *s, int cap) { int i = 0; while (s[i] && i < cap - 1) { d[i] = s[i]; i++; } d[i] = 0; }
static void r_cat(char *d, const char *s, int cap) { int n = r_len(d); r_cpy(d + n, s, cap - n); }
static void r_close(int *fd) { if (*fd >= 0) { rsys(SYS_close, *fd, 0, 0, 0, 0, 0); *fd = -1; } }

/* status for the UI: state and the station's name */
static int radio_status(char *b, int cap) {
    static const char *S[] = { "OFF", "SEARCHING", "CONNECTING", "CONNECTING", "CONNECTING", "PLAYING", "SEARCHING", "NO STATION" };
    int st = rad.st == RS_BODY && !rad.playing ? RS_CONNECT : rad.st;
    if (rad.phase == 0 && st != RS_OFF && st != RS_ERR) st = RS_DNS;
    r_cpy(b, S[st], cap); if (st == RS_BODY && rad.name[0]) { r_cat(b, " ", cap); r_cat(b, rad.name, cap); }
    if (st == RS_ERR && rad.why[0]) { r_cat(b, ": ", cap); r_cat(b, rad.why, cap); }
    return r_len(b);
}

/* an url "http://host[:port]/path" into host, port, path; 0 = not plain http */
/* an https address is tried on plain http: many stream servers answer both (1.0.20); the ones that do not fail with TO HTTPS */
static void r_unhttps(char *u) { if (u[0] == 'h' && u[1] == 't' && u[2] == 't' && u[3] == 'p' && u[4] == 's' && u[5] == ':' && u[6] == '/' && u[7] == '/') { for (int i = 4; ; i++) { u[i] = u[i + 1]; if (!u[i]) break; } } }
static int r_url(const char *u) {
    if (!(u[0] == 'h' && u[1] == 't' && u[2] == 't' && u[3] == 'p' && u[4] == ':' && u[5] == '/' && u[6] == '/')) return 0;
    u += 7; int i = 0; rad.port = 80;
    while (*u && *u != '/' && *u != ':' && i < 127) rad.host[i++] = *u++;
    rad.host[i] = 0;
    if (*u == ':') { u++; int p = 0; while (*u >= '0' && *u <= '9') p = p * 10 + (*u++ - '0'); rad.port = p ? p : 80; }
    if (*u != '/') r_cpy(rad.path, "/", sizeof rad.path); else r_cpy(rad.path, u, sizeof rad.path);
    return rad.host[0] != 0;
}
static int r_ip_literal(const char *h, uint8_t *ip) {
    int k = 0, v = 0, dig = 0;
    for (;; h++) {
        if (*h >= '0' && *h <= '9') { v = v * 10 + (*h - '0'); dig = 1; if (v > 255) return 0; }
        else if ((*h == '.' || !*h) && dig && k < 4) { ip[k++] = (uint8_t)v; v = 0; dig = 0; if (!*h) break; }
        else return 0;
    }
    return k == 4;
}

/* ---------- DNS: one A query over UDP ---------- */
static uint8_t r_ns[4] = { 8, 8, 8, 8 };
static int r_ns_read;
static void r_nameserver(void) {           /* the first "nameserver a.b.c.d" of /etc/resolv.conf, once */
    if (r_ns_read) return; r_ns_read = 1;
    static char f[2048];
    long fd = rsys(SYS_openat, -100, (long)"/etc/resolv.conf", 0, 0, 0, 0);
    if (fd < 0) return;
    long n = rsys(SYS_read, fd, (long)f, sizeof f - 1, 0, 0, 0); rsys(SYS_close, fd, 0, 0, 0, 0, 0);
    if (n <= 0) return; f[n] = 0;
    for (char *p = f; *p; p++) {
        if ((p == f || p[-1] == '\n') && !__builtin_strncmp(p, "nameserver", 10)) {
            p += 10; while (*p == ' ' || *p == '\t') p++;
            char a[32]; int i = 0; while (*p && *p != '\n' && *p != ' ' && i < 31) a[i++] = *p++; a[i] = 0;
            uint8_t ip[4]; if (r_ip_literal(a, ip)) { for (int k = 0; k < 4; k++) r_ns[k] = ip[k]; }
            return;
        }
    }
}
static int r_dns_send(void) {
    uint8_t q[300]; int n = 0;
    uint16_t id = (uint16_t)(rad.rng >> 8);
    q[n++] = (uint8_t)(id >> 8); q[n++] = (uint8_t)id; q[n++] = 1; q[n++] = 0;   /* recursion desired */
    q[n++] = 0; q[n++] = 1; for (int i = 0; i < 6; i++) q[n++] = 0;
    const char *h = rad.host;
    while (*h) { int l = 0; while (h[l] && h[l] != '.') l++; if (l > 63 || n + l + 2 > 280) return -1; q[n++] = (uint8_t)l; for (int i = 0; i < l; i++) q[n++] = (uint8_t)h[i]; h += l; if (*h == '.') h++; }
    q[n++] = 0; q[n++] = 0; q[n++] = 1; q[n++] = 0; q[n++] = 1;                    /* type A, class IN */
    r_nameserver();
    rad.dfd = (int)rsys(SYS_socket, R_AF_INET, R_SOCK_DGRAM | R_SOCK_NONBLOCK, 0, 0, 0, 0);
    if (rad.dfd < 0) return -1;
    RSockIn a = { R_AF_INET, (uint16_t)(53 << 8), { r_ns[0], r_ns[1], r_ns[2], r_ns[3] }, { 0 } };   /* port 53, network order */
    return rsys(SYS_sendto, rad.dfd, (long)q, n, 0, (long)&a, sizeof a) == n ? 0 : -1;
}
static int r_dns_recv(void) {              /* 1 = got an address, 0 = not yet, -1 = failed */
    uint8_t b[1024];
    long n = rsys(SYS_recvfrom, rad.dfd, (long)b, sizeof b, 0, 0, 0);
    if (n == -R_EAGAIN) return 0;
    r_close(&rad.dfd);
    if (n < 12) return -1;
    int an = b[6] << 8 | b[7], p = 12;
    while (p < n && b[p]) p += b[p] + 1; p += 5;                                     /* the question */
    for (int k = 0; k < an && p + 12 <= n; k++) {
        if ((b[p] & 0xC0) == 0xC0) p += 2; else { while (p < n && b[p]) p += b[p] + 1; p++; }
        if (p + 10 > n) break;
        int type = b[p] << 8 | b[p + 1], len = b[p + 8] << 8 | b[p + 9]; p += 10;
        if (type == 1 && len == 4 && p + 4 <= n) { for (int i = 0; i < 4; i++) rad.ip[i] = b[p + i]; return 1; }
        p += len;
    }
    return -1;
}

/* ---------- steps ---------- */
static void r_fail(void) {                 /* this station or server failed: another one, a few times */
    {   char w[24]; w[0] = 0; r_cpy(w, rad.phase ? "ST " : "DIR ", sizeof w);   /* why, for the screen: DIR = the directory, ST = the station */
        if (r_why_set) r_cat(w, r_why_set, sizeof w);
        else if (rad.st == RS_DNS) r_cat(w, "DNS", sizeof w);
        else if (rad.st == RS_CONNECT) r_cat(w, "CONNECT", sizeof w);
        else if (rad.st == RS_SEND) r_cat(w, "SEND", sizeof w);
        else if (rad.st == RS_HEAD && rad.code) { char c[8]; int v = rad.code, k = 0; c[k++] = 'H'; c[k++] = 'T'; c[k++] = 'T'; c[k++] = 'P'; c[k++] = ' ';
            c[k++] = (char)('0' + v / 100 % 10); c[k] = 0; r_cat(w, c, sizeof w); char d[3] = { (char)('0' + v / 10 % 10), (char)('0' + v % 10), 0 }; r_cat(w, d, sizeof w); }
        else if (rad.st == RS_HEAD) r_cat(w, "NO ANSWER", sizeof w);
        else r_cat(w, rad.phase ? "STREAM" : "JSON", sizeof w);
        r_cpy(rad.why, w, sizeof rad.why); r_why_set = 0; }
    r_close(&rad.fd); r_close(&rad.dfd);
    if (rad.fixed || ++rad.tries > 5) { rad.st = RS_ERR; if (rad.qmode == 3) rad.lst = 1; return; }                      /* a saved station: no other one in its place */
    if (rad.qmode && rad.phase) rad.qoff++;                                             /* FIND: the next best station */
    rad.phase = 0; rad.st = RS_WAIT; rad.wait = 100;                                     /* about 0.3 s */
}
static void r_begin(void) {                /* look up rad.host (or take it as an address), then connect */
    rad.dt = 0; rad.nlen = 0; rad.hdone = 0; rad.code = 0;
    if (r_ip_literal(rad.host, rad.ip)) { rad.st = RS_CONNECT; rad.fd = -1; return; }
    if (r_dns_send()) r_fail(); else rad.st = RS_DNS;
}
static void r_ask_directory(void) {
    rad.phase = 0; rad.redirects = 0;
    r_cpy(rad.host, R_API, sizeof rad.host); rad.port = 80; rad.code = 0;
    if (rad.qmode == 3) {                       /* SEARCH: the 8 best known stations whose name holds the words */
        r_cpy(rad.path, "/json/stations/search?name=", sizeof rad.path); r_cat(rad.path, rad.q, sizeof rad.path);
        r_cat(rad.path, "&codec=MP3&hidebroken=true&order=votes&reverse=true&limit=8", sizeof rad.path);
        r_begin(); return;
    }
    if (rad.qmode) {                           /* FIND: the best known station (most votes) whose name (or else tag) holds the words */
        r_cpy(rad.path, rad.qmode == 1 ? "/json/stations/search?name=" : "/json/stations/search?tag=", sizeof rad.path);
        r_cat(rad.path, rad.q, sizeof rad.path);
        r_cat(rad.path, "&codec=MP3&hidebroken=true&order=votes&reverse=true&limit=1&offset=", sizeof rad.path);
        char t[8]; int n = 0; unsigned o = (unsigned)rad.qoff % 100u; do { t[n++] = (char)('0' + o % 10u); o /= 10u; } while (o && n < 7);
        char q[8]; for (int i = 0; i < n; i++) q[i] = t[n - 1 - i]; q[n] = 0; r_cat(rad.path, q, sizeof rad.path);
        r_begin(); return;
    }
    r_cpy(rad.path, "/json/stations/search?codec=MP3&is_https=false&hidebroken=true&order=random&limit=1&offset=", sizeof rad.path);
    {   /* a random offset makes every ask a new address, so no cache in between hands back the same station (Lef 26 nov) */
        char q[8]; unsigned o = (rad.rng >> 11) % 200u; int n = 0; char t[8]; do { t[n++] = (char)('0' + o % 10u); o /= 10u; } while (o && n < 7);
        for (int i = 0; i < n; i++) q[i] = t[n - 1 - i]; q[n] = 0; r_cat(rad.path, q, sizeof rad.path); }
    r_begin();
}
static void radio_new(void) {               /* RND.R: a new random station */
    r_close(&rad.fd); r_close(&rad.dfd);
    rad.tries = 0; rad.rng = rad.rng * 1664525u + 1013904223u + (uint32_t)rad.dt;
    rad.name[0] = 0; rad.why[0] = 0; rad.url[0] = 0; rad.qmode = 0; rad.fixed = 0; r_ask_directory();
}
static void radio_find(const char *w) {      /* FIND: the words typed on the Move, letters, digits, space, - and . only */
    r_close(&rad.fd); r_close(&rad.dfd);
    int k = 0; for (int i = 0; w[i] && k < 40; i++) { char c = w[i];
        if (c == ' ') { rad.q[k++] = '%'; rad.q[k++] = '2'; rad.q[k++] = '0'; }
        else if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.') rad.q[k++] = c; }
    rad.q[k] = 0;
    rad.tries = 0; rad.qmode = 1; rad.qoff = 0; rad.fixed = 0; rad.name[0] = 0; rad.why[0] = 0; rad.url[0] = 0;
    if (!k) { rad.st = RS_ERR; r_cpy(rad.why, "NO WORDS", sizeof rad.why); return; }
    r_ask_directory();
}
static void radio_search(const char *w) {    /* SEARCH: a list of stations, no tuning; the one that played comes back afterwards */
    if (rad.url[0] && !rad.qmode) { r_cpy(rad.pvu, rad.url, sizeof rad.pvu); r_cpy(rad.pvn, rad.name, sizeof rad.pvn); } else if (!rad.pvu[0] || rad.qmode != 3) { rad.pvu[0] = 0; rad.pvn[0] = 0; }
    r_close(&rad.fd); r_close(&rad.dfd);
    int k = 0; for (int i = 0; w[i] && k < 40; i++) { char c = w[i];
        if (c == ' ') { rad.q[k++] = '%'; rad.q[k++] = '2'; rad.q[k++] = '0'; }
        else if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.') rad.q[k++] = c; }
    rad.q[k] = 0;
    rad.tries = 0; rad.qmode = 3; rad.qoff = 0; rad.fixed = 0; rad.nres = 0; rad.lst = 0; rad.why[0] = 0;
    if (!k) { rad.lst = 1; rad.qmode = 0; return; }
    r_ask_directory();
}
static void radio_tune(const char *u, const char *nm) {   /* a saved station: its stream url, no directory */
    r_close(&rad.fd); r_close(&rad.dfd);
    rad.tries = 0; rad.qmode = 0; rad.fixed = 1; rad.why[0] = 0; rad.redirects = 0;
    if (!r_url(u)) { rad.st = RS_ERR; r_cpy(rad.why, "BAD URL", sizeof rad.why); return; }
    r_cpy(rad.url, u, sizeof rad.url); r_cpy(rad.name, nm, sizeof rad.name);
    rad.phase = 1; mp3dec_init(&rad.dec); rad.fill = 0; rad.w = rad.r = 0; rad.playing = 0; rad.rpos = 0.0;
    r_begin();
}
static void radio_go(void) {                 /* what was asked, now that a SAMPLE track wants the radio */
    int p = rad.pend; rad.pend = 0;
    if (p == 1) radio_tune(rad.purl, rad.pname); else if (p == 2) radio_find(rad.pq); else if (p == 3) radio_search(rad.pq); else radio_new();
}
static void radio_stop(void) { r_close(&rad.fd); r_close(&rad.dfd); rad.st = RS_OFF; rad.playing = 0; rad.fill = 0; rad.w = rad.r = 0; }

/* a JSON string value "key":"value" (the first one); 0 = not there */
static int r_json(const char *s, int n, const char *key, char *out, int cap) {
    int kl = r_len(key);
    for (int i = 0; i + kl + 3 < n; i++) {
        if (s[i] != '"' || __builtin_strncmp(s + i + 1, key, kl) || s[i + kl + 1] != '"') continue;
        int j = i + kl + 2; while (j < n && (s[j] == ':' || s[j] == ' ')) j++;
        if (j >= n || s[j] != '"') return 0; j++;
        int o = 0;
        while (j < n && s[j] != '"' && o < cap - 1) {
            char c = s[j++];
            if (c == '\\' && j < n) { c = s[j++]; if (c == 'u') { j += 4; c = '?'; } else if (c == 't' || c == 'n' || c == 'r') c = ' '; }   /* \t \n \r: a space */
            out[o++] = c;
        }
        out[o] = 0; return 1;
    }
    return 0;
}
static void r_clean(const char *nm, char *out, int cap) {   /* a name in capitals, plain letters (the screen font) */
    int k = 0; for (int i = 0; nm[i] && k < cap - 1; i++) { char c = nm[i]; if (c == ' ' && k == 0) continue; if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '.' || c == '&') out[k++] = c; }
    while (k > 0 && out[k - 1] == ' ') k--; out[k] = 0;
}
static void r_station_from(const char *s, int n) {
    char u[512], nm[128];
    if (rad.qmode == 3) {                                                                 /* SEARCH: every object of the array is a station */
        rad.nres = 0;
        for (int i = 0; i < n && rad.nres < 8; i++) {
            if (s[i] != '{') continue;
            int j = i + 1, dp = 1, q = 0;   /* the end of the object, braces inside a string do not count */
            while (j < n && dp) { char c = s[j]; if (q) { if (c == '\\') j++; else if (c == '"') q = 0; } else if (c == '"') q = 1; else if (c == '{') dp++; else if (c == '}') dp--; if (dp) j++; }
            if (r_json(s + i, j - i, "url_resolved", u, sizeof u) && (r_unhttps(u), 1) && u[0] == 'h' && u[1] == 't' && u[2] == 't' && u[3] == 'p' && u[4] == ':' && r_len(u) < 255) {
                if (!r_json(s + i, j - i, "name", nm, sizeof nm)) nm[0] = 0;
                r_clean(nm, rad.rname[rad.nres], 44); if (!rad.rname[rad.nres][0]) r_cpy(rad.rname[rad.nres], "STATION", 44);
                r_cpy(rad.rurl[rad.nres], u, 256); rad.nres++;
            }
            i = j;
        }
        rad.lst = 1; rad.qmode = 0;
        if (rad.pvu[0]) radio_tune(rad.pvu, rad.pvn); else { rad.st = RS_ERR; r_cpy(rad.why, "LIST", sizeof rad.why); }
        return;
    }
    if (!r_json(s, n, "url_resolved", u, sizeof u)) {
        if (rad.qmode == 1) { rad.qmode = 2; rad.qoff = 0; r_ask_directory(); return; }             /* no name holds the words: try them as a tag (classic, jazz ...) */
        if (rad.qmode == 2) { r_why_set = "NOT FOUND"; rad.tries = 99; r_fail(); return; }
        r_why_set = "JSON"; r_fail(); return; }
    if (rad.qmode) r_unhttps(u);                                                    /* a typed search may find an https-only listing: try it on http */
    if (!r_url(u)) { r_why_set = "HTTPS ONLY"; r_fail(); return; }
    r_cpy(rad.url, u, sizeof rad.url);
    if (r_json(s, n, "name", nm, sizeof nm)) {                                       /* the name in capitals, plain letters (the screen font) */
        int k = 0; for (int i = 0; nm[i] && k < 40; i++) { char c = nm[i]; if (c == ' ' && k == 0) continue; if (c >= 'a' && c <= 'z') c = (char)(c - 32);
            if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '.' || c == '&') rad.name[k++] = c; }
        while (k > 0 && rad.name[k - 1] == ' ') k--; rad.name[k] = 0; }
    rad.phase = 1; rad.redirects = 0;
    mp3dec_init(&rad.dec); rad.fill = 0; rad.w = rad.r = 0; rad.playing = 0; rad.rpos = 0.0;
    r_begin();
}

/* decoded frames into the 3 s buffer, resampled to 44.1 kHz with a straight line between samples */
static void r_decode(void) {
    for (int f = 0; f < 3 && rad.nlen > 0 && rad.fill < R_PCM - 2 * MINIMP3_MAX_SAMPLES_PER_FRAME; f++) {
        mp3dec_frame_info_t fi;
        int ns = mp3dec_decode_frame(&rad.dec, rad.net, rad.nlen, rad.pcm, &fi);
        if (fi.frame_bytes <= 0) { if (rad.nlen > R_NET / 2) rad.nlen = 0; return; }   /* not a whole frame yet (or junk: drop it) */
        int used = fi.frame_bytes; __builtin_memmove(rad.net, rad.net + used, (unsigned long)(rad.nlen - used)); rad.nlen -= used;
        if (ns <= 0 || fi.hz <= 0) continue;
        double step = (double)fi.hz / 44100.0; int ch = fi.channels;
        for (;;) {
            int i = (int)rad.rpos; if (i >= ns) break;
            float fr = (float)(rad.rpos - i);
            float a = i == 0 ? rad.last : (ch == 2 ? (rad.pcm[2 * (i - 1)] + rad.pcm[2 * (i - 1) + 1]) * 0.5f : rad.pcm[i - 1]);
            float b = ch == 2 ? (rad.pcm[2 * i] + rad.pcm[2 * i + 1]) * 0.5f : rad.pcm[i];
            rad.buf[rad.w] = (a + (b - a) * fr) * (1.f / 32768.f); rad.w = (rad.w + 1) % R_PCM; rad.fill++;
            rad.rpos += step;
        }
        rad.rpos -= ns;
        rad.last = ch == 2 ? (rad.pcm[2 * (ns - 1)] + rad.pcm[2 * (ns - 1) + 1]) * 0.5f : rad.pcm[ns - 1];
    }
}

/* the header of an answer: 200 (HTTP or ICY) goes on, a redirect follows Location, anything else fails */
static void r_header(void) {
    int e = -1;
    for (int i = 0; i + 3 < rad.nlen; i++) if (rad.net[i] == '\r' && rad.net[i + 1] == '\n' && rad.net[i + 2] == '\r' && rad.net[i + 3] == '\n') { e = i + 4; break; }
    if (e < 0) { if (rad.nlen >= R_NET - 1) r_fail(); return; }
    const char *h = (const char *)rad.net; int code = 0, sp = 0;
    while (sp < e && h[sp] != ' ') sp++;
    for (int i = sp + 1; i < sp + 4 && i < e; i++) code = code * 10 + (h[i] - '0');
    rad.code = code;
    if ((code == 301 || code == 302 || code == 303 || code == 307 || code == 308) && rad.redirects < 3) {
        for (int i = 0; i + 9 < e; i++) {
            if ((h[i] == 'L' || h[i] == 'l') && !__builtin_strncmp(h + i + 1, "ocation:", 8)) {
                char u[512]; int j = i + 9, o = 0; while (h[j] == ' ') j++;
                while (j < e && h[j] != '\r' && o < 511) u[o++] = h[j++]; u[o] = 0;
                r_close(&rad.fd); rad.redirects++;
                if (!r_url(u)) { r_why_set = "TO HTTPS"; r_fail(); return; }
                r_begin(); return;
            }
        }
        r_fail(); return;
    }
    if (code != 200) { r_fail(); return; }
    __builtin_memmove(rad.net, rad.net + e, (unsigned long)(rad.nlen - e)); rad.nlen -= e;
    rad.hdone = 1; rad.st = RS_BODY; rad.dt = 0;
}

/* once per audio block: move the connection on, decode, hand the core n samples */
static const float *radio_block(int n) {
    for (int i = 0; i < n; i++) rad.out[i] = 0.f;
    if (!RADIO_OK) return rad.out;
    if (!rad.want) { if (rad.st != RS_OFF) radio_stop(); return rad.out; }
    if (rad.st == RS_OFF) { rad.rng ^= 0x9E3779B9u + (uint32_t)(efs_global_pos() * 2654435761u); radio_go(); }
    rad.dt++;
    switch (rad.st) {
    case RS_WAIT: if (--rad.wait <= 0) r_ask_directory(); break;
    case RS_DNS: { int k = r_dns_recv(); if (k > 0) { rad.st = RS_CONNECT; rad.fd = -1; rad.dt = 0; } else if (k < 0 || rad.dt > 1500) r_fail(); break; }   /* 4 s */
    case RS_CONNECT: {
        RSockIn a = { R_AF_INET, (uint16_t)(((rad.port & 0xFF) << 8) | ((rad.port >> 8) & 0xFF)), { rad.ip[0], rad.ip[1], rad.ip[2], rad.ip[3] }, { 0 } };
        if (rad.fd < 0) { rad.fd = (int)rsys(SYS_socket, R_AF_INET, R_SOCK_STREAM | R_SOCK_NONBLOCK, 0, 0, 0, 0); if (rad.fd < 0) { r_fail(); break; } }
        long k = rsys(SYS_connect, rad.fd, (long)&a, sizeof a, 0, 0, 0);
        if (k == 0 || k == -R_EISCONN) {
            rad.req[0] = 0; r_cat(rad.req, "GET ", sizeof rad.req); r_cat(rad.req, rad.path, sizeof rad.req);
            r_cat(rad.req, " HTTP/1.0\r\nHost: ", sizeof rad.req); r_cat(rad.req, rad.host, sizeof rad.req);
            r_cat(rad.req, "\r\nUser-Agent: EFOSTerminal/1.0\r\nAccept: */*\r\nConnection: close\r\n\r\n", sizeof rad.req);
            rad.rlen = r_len(rad.req); rad.rsent = 0; rad.st = RS_SEND; rad.dt = 0;
        } else if (k != -R_EINPROGRESS && k != -R_EALREADY) r_fail();
        else if (rad.dt > 2000) r_fail();                                                  /* about 6 s */
        break; }
    case RS_SEND: {
        long k = rsys(SYS_sendto, rad.fd, (long)(rad.req + rad.rsent), rad.rlen - rad.rsent, 0x4000 /* MSG_NOSIGNAL */, 0, 0);
        if (k > 0) { rad.rsent += (int)k; if (rad.rsent >= rad.rlen) { rad.st = RS_HEAD; rad.nlen = 0; rad.dt = 0; } }
        else if (k != -R_EAGAIN) r_fail();
        break; }
    case RS_HEAD: case RS_BODY: {
        for (int g = 0; g < 4 && rad.nlen < R_NET; g++) {
            long k = rsys(SYS_recvfrom, rad.fd, (long)(rad.net + rad.nlen), R_NET - rad.nlen, 0, 0, 0);
            if (k > 0) { rad.nlen += (int)k; rad.dt = 0; continue; }
            if (k == -R_EAGAIN) break;
            if (rad.st == RS_HEAD) r_header();
            if (rad.st != RS_HEAD && rad.st != RS_BODY) return rad.out;                     /* a redirect or a failure took over */
            if (rad.phase == 0 && rad.hdone) { r_close(&rad.fd); r_station_from((const char *)rad.net, rad.nlen); return rad.out; }   /* the directory's answer is complete */
            r_fail(); return rad.out;                                                      /* the stream ended */
        }
        if (rad.st == RS_HEAD) r_header();
        if (rad.st == RS_BODY && rad.phase == 1) r_decode();
        if (rad.dt > 3000) r_fail();                                                       /* nothing for about 9 s */
        break; }
    default: break;
    }
    if (rad.phase == 1 && rad.st == RS_BODY) {
        if (!rad.playing && rad.fill > 22050) { rad.playing = 1; rad.tries = 0; }
        if (rad.playing) {
            if (rad.fill < n) { rad.playing = 0; return rad.out; }                         /* ran dry: wait for 0.5 s again */
            for (int i = 0; i < n; i++) { rad.out[i] = rad.buf[rad.r]; rad.r = (rad.r + 1) % R_PCM; }
            rad.fill -= n;
        }
    }
    return rad.out;
}
#endif

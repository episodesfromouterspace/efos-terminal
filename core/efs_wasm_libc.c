/* Minimal libc pieces the compiler may call when building for wasm32 without a libc. */
#include <stddef.h>
void *memset(void *d, int c, size_t n) { unsigned char *p = d; while (n--) *p++ = (unsigned char)c; return d; }
void *memcpy(void *d, const void *s, size_t n) { unsigned char *p = d; const unsigned char *q = s; while (n--) *p++ = *q++; return d; }
void *memmove(void *d, const void *s, size_t n) {
    unsigned char *p = d; const unsigned char *q = s;
    if (p < q) while (n--) *p++ = *q++; else { p += n; q += n; while (n--) *--p = *--q; }
    return d;
}

/* The float maths and string compares Omega's kick models (THUMP) call, accurate to float precision.
 * Worked in double, which wasm32 has natively. */
static double lib_exp(double x) {
    if (x > 88.0) x = 88.0;
    if (x < -104.0) return 0.0;
    double k = __builtin_floor(x * 1.4426950408889634 + 0.5), r = x - k * 0.6931471805599453;
    double s = 1.0, t = 1.0;
    for (int i = 1; i < 14; i++) { t *= r / i; s += t; }
    long n = (long)k;
    union { double d; unsigned long long u; } e = { .u = (unsigned long long)(n + 1023) << 52 };
    return s * e.d;
}
static double lib_log(double x) {
    if (!(x > 0.0)) return x == 0.0 ? -1e30 : 0.0 / 0.0;
    union { double d; unsigned long long u; } v = { .d = x };
    int e = (int)((v.u >> 52) & 0x7ff) - 1023;
    v.u = (v.u & 0x000fffffffffffffull) | 0x3ff0000000000000ull;        /* mantissa in [1, 2) */
    double m = v.d;
    if (m > 1.4142135623730951) { m *= 0.5; e++; }
    double z = (m - 1.0) / (m + 1.0), z2 = z * z, s = 0.0, p = z;
    for (int i = 1; i < 24; i += 2) { s += p / i; p *= z2; }
    return 2.0 * s + e * 0.6931471805599453;
}
static double lib_sin(double x) {                                      /* reduced to [-pi/2, pi/2] */
    double k = __builtin_floor(x * 0.3183098861837907 + 0.5), r = x - k * 3.141592653589793;
    double r2 = r * r, s = r, t = r;
    for (int i = 1; i < 10; i++) { t *= -r2 / ((2 * i) * (2 * i + 1)); s += t; }
    return ((long long)k & 1) ? -s : s;
}
float expf(float x) { return (float)lib_exp(x); }
float logf(float x) { return (float)lib_log(x); }
float powf(float x, float y) {
    if (y == 0.f) return 1.f;
    if (x == 0.f) return y > 0.f ? 0.f : 1e30f;
    if (x < 0.f) {                                                     /* only whole powers of a negative */
        float r = (float)lib_exp(y * lib_log(-x));
        return ((long long)y & 1) ? -r : r;
    }
    return (float)lib_exp(y * lib_log(x));
}
float sinf(float x) { return (float)lib_sin(x); }
float cosf(float x) { return (float)lib_sin((double)x + 1.5707963267948966); }
float tanf(float x) { double c = lib_sin((double)x + 1.5707963267948966); return (float)(lib_sin(x) / (c == 0.0 ? 1e-300 : c)); }
float roundf(float x) { return x < 0.f ? -__builtin_floorf(-x + 0.5f) : __builtin_floorf(x + 0.5f); }
long lrintf(float x) { return (long)__builtin_rintf(x); }
int memcmp(const void *a, const void *b, size_t n) { const unsigned char *p = a, *q = b; for (; n; n--, p++, q++) if (*p != *q) return *p - *q; return 0; }
int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
int strncmp(const char *a, const char *b, size_t n) {
    for (; n; n--, a++, b++) { if (*a != *b || !*a) return (unsigned char)*a - (unsigned char)*b; }
    return 0;
}

/* EFS — small math helpers without libc (works for wasm32 and ARM). */
#ifndef EFS_MATH_H
#define EFS_MATH_H
#include <stdint.h>

static inline float efs_clamp(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }

/* 2^x, max error ~1e-5 over the useful range */
static inline float efs_exp2(float x) {
    x = efs_clamp(x, -126.f, 126.f);
    int32_t i = (int32_t)x; if ((float)i > x) i--;
    float f = x - (float)i;
    float p = 1.f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * (0.0096181f + f * 0.0013334f))));
    union { float f; int32_t i; } u; u.i = (i + 127) << 23;
    return p * u.f;
}

static inline float efs_exp(float x) { return efs_exp2(x * 1.4426950f); }

/* sin(2*pi*x) for any x; phase in cycles. Max error ~4e-6. */
static inline float efs_sin2pi(float x) {
    x -= (float)(int32_t)x;                                 /* -1..1 */
    if (x > 0.5f) x -= 1.f; else if (x < -0.5f) x += 1.f;   /* -0.5..0.5 */
    if (x > 0.25f) x = 0.5f - x; else if (x < -0.25f) x = -0.5f - x;
    float z = x * 6.2831853f, z2 = z * z;
    return z * (1.f + z2 * (-1.6666667e-1f + z2 * (8.3333333e-3f + z2 * (-1.9841270e-4f + z2 * 2.7557319e-6f))));
}

static inline float efs_tanh(float x) {
    x = efs_clamp(x, -3.f, 3.f);
    float x2 = x * x;
    return x * (27.f + x2) / (27.f + 9.f * x2);
}

/* tan(pi * f) for f in 0..0.49 (for filter coefficients) */
static inline float efs_tanpi(float f) {
    f = efs_clamp(f, 0.f, 0.49f);
    return efs_sin2pi(f * 0.5f) / efs_sin2pi(f * 0.5f + 0.25f);
}

/* log2(x) for x > 0, error ~0.005 */
static inline float efs_log2(float x) {
    union { float f; int32_t i; } u; u.f = x;
    float e = (float)(((u.i >> 23) & 255) - 128);
    u.i = (u.i & 0x007FFFFF) | 0x3F800000;
    float m = u.f;
    return e + (-0.34484843f * m + 2.02466578f) * m - 0.67487759f;
}

static inline float efs_sqrt(float x) { return __builtin_sqrtf(x); }

#endif

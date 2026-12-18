/* The C library calls Omega's models make: the real headers natively, our own versions for wasm32
 * (efs_wasm_libc.c), which builds without a libc. */
#ifndef THUMP_LIBC_H
#define THUMP_LIBC_H
#if defined(__wasm__) || defined(EFS_FREESTANDING)
#include <stddef.h>
float powf(float x, float y);
float expf(float x);
float logf(float x);
float sinf(float x);
float cosf(float x);
float tanf(float x);
float roundf(float x);
long  lrintf(float x);
#define fabsf(x)       __builtin_fabsf(x)
#define floorf(x)      __builtin_floorf(x)
#define copysignf(x,y) __builtin_copysignf(x, y)
#define sqrtf(x)       __builtin_sqrtf(x)
#define isfinite(x)    __builtin_isfinite(x)
#define isnan(x)       __builtin_isnan(x)
int   strcmp(const char *a, const char *b);
int   strncmp(const char *a, const char *b, size_t n);
void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#else
#include <math.h>
#include <string.h>
#endif
#endif

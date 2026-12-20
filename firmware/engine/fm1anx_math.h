/* fm1anx: maths for the engine. The FM-1 firmware links no libm, so the engine uses the platform's
 * float-only fastmath (fm1-base include/fastmath.h, MPL-2.0) on the device AND on the host: host renders
 * and tests then compute what the FM-1 computes. Only the names the engine uses are mapped.
 * plieuwski */
#ifndef FM1ANX_MATH_H
#define FM1ANX_MATH_H
#include "fastmath.h"

static inline float fm1anx_atanf(float x)          /* init-time only (edge tables) */
{
    int inv = fm_fabsf(x) > 1.f;
    float t = inv ? 1.f / x : x, t2 = t * t;
    /* odd minimax on [-1, 1], abs err ~1e-5 */
    float r = t * (0.99997726f + t2 * (-0.33262347f + t2 * (0.19354346f + t2 * (-0.11643287f
            + t2 * (0.05265332f + t2 * -0.01172120f)))));
    if (inv) r = (x > 0.f ? 1.5707963f : -1.5707963f) - r;
    return r;
}

#define expf(x)    fm_expf(x)
#define exp2f(x)   fm_exp2f(x)
#define log2f(x)   fm_log2f(x)
#define log10f(x)  (fm_log2f(x) * 0.30102999566f)
#define powf(x, y) fm_powf(x, y)
#define sinf(x)    fm_sinf(x)
#define cosf(x)    fm_cosf(x)
#define tanf(x)    fm_tanf(x)
#define sqrtf(x)   fm_sqrtf(x)
#define fabsf(x)   fm_fabsf(x)
#define floorf(x)  fm_floorf(x)
#define atanf(x)   fm1anx_atanf(x)
#define fmaxf(a, b) fm_maxf(a, b)
#define fminf(a, b) fm_minf(a, b)
static inline long fm1anx_lrintf(float x) { return (long)(x >= 0.f ? x + 0.5f : x - 0.5f); }
#define lrintf(x)  fm1anx_lrintf(x)
/* hot loops in RAM (device: the o2 units get -DFM1ANX_RAM=1): out of the XIP cache, which both cores share.
 * flatten inlines everything they call, so they call nothing in the flash; the flash code reaches them through a
 * pointer (a direct call does not reach that far). Host and tests: plain functions. */
#if defined(FM1ANX_RAM) && FM1ANX_RAM
#define FM1ANX_HOT __attribute__((section(".c1_text"), noinline, flatten))
static inline void *fm1anx_far(void *f) { void *volatile h = f; return h; }
#define FM1ANX_FAR(fn) ((__typeof__(&(fn)))fm1anx_far((void *)&(fn)))
#else
#define FM1ANX_HOT
#define FM1ANX_FAR(fn) (&(fn))
#endif
#endif

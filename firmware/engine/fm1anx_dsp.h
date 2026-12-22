/* Small original DSP primitives: linear accumulators with bounded overload,
 * as on late-1990s instruments. No lookup RAM, oversampling or dynamic limiter.
 * Float computation, explicit saturation at the hardware boundaries. */
#ifndef FM1ANX_DSP_H
#define FM1ANX_DSP_H
#include <stdint.h>

/* Signed 24-bit internal transfer with three guard bits. This is a
 * model of the digital bus, independent of the final PCM conversion. */
static inline float fm1anx_bus24(float x)
{
    float y = x * 1048576.f;
    if (y >= 8388607.f) return 8388607.f / 1048576.f;
    if (y <= -8388608.f) return -8.f;
    return (float)(int)(y + (y < 0.f ? -0.5f : 0.5f)) / 1048576.f;
}

static inline __attribute__((always_inline)) float fm1anx_dsp_sat(float x)
{
    return x < -1.f ? -1.f : x > 1.f ? 1.f : x;
}

/* Linear to k, then gradually approaches c; unit slope at the knee.
 * Keep the established mixer/filter/FX curve, including its rounding. */
static inline __attribute__((always_inline)) float fm1anx_dsp_knee(float x, float k, float c)
{
    float a = x < 0.f ? -x : x;
    if (a <= k) return x;
    float t = (a - k) / (c - k), y = k + (c - k) * t / (1.f + t);
    return x < 0.f ? -y : y;
}

static inline __attribute__((always_inline)) float fm1anx_dsp_soft(float x)
{
    x = x < -3.f ? -3.f : x > 3.f ? 3.f : x;
    return x * (27.f + x * x) / (27.f + 9.f * x * x);
}

/* FM-1 output, AFTER the master's gain. Nominal levels unchanged;
 * only the last 0.9 dB of headroom bends, no attack/release or pumping.
 * Bound pathological inputs before the rational knee to keep it finite. */
static inline float fm1anx_output_sample(float x)
{
    if (x != x) return 0.f;
    x = x < -16.f ? -16.f : x > 16.f ? 16.f : x;
    return fm1anx_dsp_knee(x, 0.9f, 1.f);
}

/* Signed 24-bit PCM, stored in the platform's int32_t container.
 * Saturate AFTER all gain, before float-to-integer conversion. */
static inline int32_t fm1anx_pcm24(float x)
{
    if (x != x) return 0;
    if (x >= 1.f) return 8388607;
    if (x <= -1.f) return -8388608;
    return (int32_t)(x * 8388607.f);
}
#endif

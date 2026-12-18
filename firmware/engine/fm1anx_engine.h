/* fm1anx_engine.h - AN1x-style virtual analog engine, written from scratch.
 * Reads an1x_voice_t (raw AN1x parameters) and plays it. Platform-free:
 * no hardware, no malloc, float DSP. The FM-1 platform layer calls
 * fm1anx_render() from its audio callback.
 * plieuwski
 */
#ifndef FM1ANX_ENGINE_H
#define FM1ANX_ENGINE_H

#include <stdint.h>
#include "an1x_voice.h"

#ifndef FM1ANX_MAX_VOICES
#define FM1ANX_MAX_VOICES 8
#endif
#define FM1ANX_BLOCK 32          /* control-rate block (samples) */

#define FM1ANX_BL_TAPS 16        /* BLIT-SWS impulse length (samples) */

typedef struct {
    uint32_t phase, phase_m;     /* 32-bit DSP-style phase accumulators (VCO, sync master) */
    float acc;                   /* leaky integrator (BLIT -> waveform) */
    float buf[FM1ANX_BL_TAPS];   /* future impulse samples */
    uint8_t idx;
    float lp;                    /* edge filter state */
    float last;                  /* last output (FM / ring source) */
    uint8_t fresh;               /* set integrator start value on next sample */
} fm1anx_osc_t;

typedef struct {
    float y[4], x[4];            /* ladder: 4 one-pole sections (Stilson/Smith pole-zero form) */
    float low, band;             /* Chamberlin SVF state (12 dB modes) */
} fm1anx_vcf_t;

typedef struct {
    float level;
    uint8_t stage;               /* 0 idle 1 attack 2 decay 3 sustain 4 release */
} fm1anx_env_t;

typedef struct {
    int8_t   note;               /* -1 = free */
    uint8_t  gate, velocity;
    uint32_t age;
    float    freq, glide_freq;
    float    peg;                /* pitch EG level (1 -> 0) */
    fm1anx_osc_t o1, o2;
    fm1anx_vcf_t vcf;
    float    hpf, fb;            /* HPF state, VCA feedback sample */
    float    dc_x, dc_y;         /* DC cut after the mixer (AC coupling) */
    fm1anx_env_t aeg, feg;
} fm1anx_voice_t;

/* Engine-side scene: AN1x 7-bit values blended by morph, kept as floats */
typedef struct { float v[AN1X_SCENE_SIZE]; } fm1anx_scene_t;

typedef struct {
    float sr, inv_sr;
    const an1x_voice_t *patch;
    float morph;                 /* 0 = scene 1, 1 = scene 2 */
    fm1anx_scene_t s;            /* blended scene, updated per block */
    float lfo1_phase, lfo2_phase, lfo1_sh, lfo1_delay_t;
    uint32_t noise;
    uint32_t age;
    int nvoices;
    fm1anx_voice_t voice[FM1ANX_MAX_VOICES];
    int8_t held[16]; int nheld;  /* key stack for mono/legato */
    float out_gain;
} fm1anx_engine_t;

void fm1anx_init(fm1anx_engine_t *e, float sample_rate, int voices);
void fm1anx_set_patch(fm1anx_engine_t *e, const an1x_voice_t *patch);
void fm1anx_set_morph(fm1anx_engine_t *e, float morph);      /* 0..1 (mod wheel) */
void fm1anx_note_on(fm1anx_engine_t *e, int note, int velocity);
void fm1anx_note_off(fm1anx_engine_t *e, int note);
void fm1anx_all_off(fm1anx_engine_t *e);
/* Render n samples (any n) into mono float out[-1..1]. */
void fm1anx_render(fm1anx_engine_t *e, float *out, int n);

#endif

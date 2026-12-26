/* fm1anx_engine.h - AN1x-style virtual analog engine, written from scratch.
 * Reads an1x_voice_t (raw AN1x parameters) and plays it. Platform-free:
 * no hardware, no malloc, float DSP. The FM-1 platform layer calls
 * fm1anx_render() from its audio callback.
 * plieuwski
 */
#ifndef FM1ANX_ENGINE_H
#define FM1ANX_ENGINE_H
/* cutoff 0..127 -> Hz: the span (octaves over the range) and the pivot (ROM CADB0) */
#define FM1ANX_CUT_RANGE 9.f
#define FM1ANX_CUT_PIVOT 75.f

#include <stdint.h>
#include "an1x_voice.h"

#ifndef FM1ANX_MAX_VOICES
#define FM1ANX_MAX_VOICES 10           /* as the AN1x: 10 voices */
#endif
#define FM1ANX_BLOCK 32          /* control-rate block (samples) */

/* Event splits must end on the same clock grid as uninterrupted audio. */
static inline int fm1anx_control_span(uint32_t frame, int available)
{
    int left = FM1ANX_BLOCK - (int)(frame % FM1ANX_BLOCK);
    return available < left ? available : left;
}

typedef struct { float l1, l2, l2p, l2f; } fm1anx_lfo_values_t;

typedef struct {
    uint32_t phase, phase_m;     /* 32-bit DSP-style phase accumulators (VCO, sync master) */
    uint32_t previous_phase;     /* align EDGE sine with held polyBLEP output */
    float prev, p2, nxt;         /* polyBLEP (4 point, cubic B-spline): the two samples before (two samples delay),
                                    the correction waiting for the next one */
    float lp, lp2;               /* edge filter state (2 one-poles) */
    float prior;                 /* previous VCO1 sample for self-FM */
    float last;                  /* last output (FM / ring source) */
    uint8_t fresh;               /* start: prev from the wave at the phase */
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
    float    freq, glide_freq;   /* target pitch, current (portamento) pitch */
    int8_t   layer;              /* -1 follows the morph, 0 = scene 1, 1 = scene 2 (dual / split) */
    float    stack_trim, stack_target;  /* post-feedback gain for reduced Dual Unison */
    float    vco1_ratio, pan;    /* cached VCO1 multiplier, normalized stereo position */
    float    detune_pos;         /* fraction of total VCO1 spread (-0.5..0.5) */
    float    rnd;                /* per-note random value -1..1 (matrix "key random") */
    float    lfo_t;              /* seconds since note-on (LFO1 delay) */
    uint32_t end_frame, coast1, coast2, last_inc1, last_inc2;
    uint32_t subph;              /* VCO1 sub-octave phase (FM source "VCO1-sub") */
    float    peg;                /* pitch EG level (1 -> 0) */
    fm1anx_osc_t o1, o2;
    fm1anx_vcf_t vcf;
    float    hpf, fb;            /* HPF state, VCA feedback sample */
    float    dc_x, dc_y;         /* DC cut after the mixer (AC coupling) */
    float    cz1, cz2;           /* oscillator top lift (polyBLEP-4 droop), two samples back */
    float    fe_in, fe_mix, fbc;  /* VCA feedback level hold: mixer energy without / with it, the output trim */
    uint8_t  vb_age;
    int8_t   vb_idx;      /* the set its own coefficients came from */
    uint32_t vb_ver;      /* that set's version + the routes' version */
    uint8_t  kill;               /* fade out over this block, then free (overload, no click) */             /* blocks until its own parameter set is derived again */
    fm1anx_env_t aeg, feg;
    uint32_t noise;              /* own noise generator: the voices may render on two cores */
} fm1anx_voice_t;

/* Engine-side scene: AN1x 7-bit values blended by morph, kept as floats */
typedef struct { float v[AN1X_SCENE_SIZE]; } fm1anx_scene_t;

/* per-voice modulation (matrix slots with key track / velocity / key random as source) */
enum { FM1ANX_VSRC_KEY, FM1ANX_VSRC_VEL, FM1ANX_VSRC_RND };
typedef struct { uint8_t dest, src, layer_mask; float amount; } fm1anx_vmod_t;   /* dest = scene byte, amount in 7-bit units */

/* layer modes (common 0x0C) */
enum { FM1ANX_LAYER_SINGLE, FM1ANX_LAYER_UNISON, FM1ANX_LAYER_DUAL, FM1ANX_LAYER_DUAL_UNISON, FM1ANX_LAYER_SPLIT,
       FM1ANX_LAYER_SPLIT_UNISON };

typedef struct {
    float sr, inv_sr;
    const an1x_voice_t *patch;
    float morph;                 /* 0 = scene 1, 1 = scene 2 */
    fm1anx_scene_t s;            /* blended scene, updated per block */
    struct { uint32_t p1, p2; float hold, smooth; fm1anx_lfo_values_t sample; int valid; } lfo[3]; /* morph, layer 1, layer 2 */
    uint32_t noise;
    uint32_t age, frame;
    int worker_fallback;
    float fx_load;          /* what the effects cost this block, in voices (set by the performance layer) */
    int nvoices;
    int cap;                     /* voices new notes may take (an overload lowers it; the rest fade out) */
    fm1anx_voice_t voice[FM1ANX_MAX_VOICES];
    int8_t held[16]; int nheld;  /* key stack for mono/legato */
    float out_gain;
    /* performance layer inputs (set by fm1anx_perf or by hand) */
    float mod[AN1X_SCENE_SIZE];  /* global offsets in 7-bit units (matrix + Free EG), added after the morph */
    int16_t over[AN1X_SCENE_SIZE]; /* absolute overrides (CC edits, seq CC lane), -1 = none */
    float layer_mod[2][AN1X_S_MATRIX]; /* Dual/Split use each scene's own controller routes */
    int16_t layer_over[2][AN1X_S_MATRIX];
    int layered_mod;
    fm1anx_vmod_t vmod[32]; int nvmod;
    int   layer_mode, split_note, pan_mode, pan_flip;  /* pan_mode: 0 off, 1 alternate, 2 random */
    float layer_pan, separation; /* layer separation (stereo spread 0..1), unison detune (semitones) */
    int   porta_on; float porta_s, last_hz;   /* porta_on = common switch; time and mode come from the scene */
    float tune_semis;            /* pitch bend + scene tune */
    float vol, pan;              /* common volume (0..1), pan (-1..1) */
    uint32_t rng;
    /* for the screen: what the newest sounding voice really uses, in the parameter's own 0..127 units, after its
     * envelopes, LFOs and key tracking (Serum-like live knobs); live_age 0 = nothing sounding */
    float live_cutoff, live_pw[2], live_sync;
    /* dual / split with the AN1x's two receive channels: notes of one channel play one layer only (-1 = both) */
    int8_t layer_only;
    float part_gain[2]; /* volume and expression per receiving part */
    /* control smoothing: continuous scene settings slew over a few ms (the global set and the 2 layer sets),
     * pan too: stepped CCs and knob moves do not zipper */
    float sm[3][AN1X_SCENE_SIZE];
    uint8_t sm_on[3];
    float pan_s;
    uint32_t live_age;
    /* a second core (optional): run2(fn, arg) hands it fn(arg), 1 = taken; wait2() 0 = done, else do it here */
    int (*run2)(void (*fn)(uint32_t), uint32_t arg);
    int (*wait2)(void);
    void (*post)(void *ctx);     /* extra work for the second core this block (the effects), else done here */
    void *post_ctx;
} fm1anx_engine_t;

void fm1anx_init(fm1anx_engine_t *e, float sample_rate, int voices);
void fm1anx_set_patch(fm1anx_engine_t *e, const an1x_voice_t *patch);
void fm1anx_set_spread(fm1anx_engine_t *e, float semitones, float width);
void fm1anx_set_morph(fm1anx_engine_t *e, float morph);      /* 0..1 (mod wheel) */
void fm1anx_note_on(fm1anx_engine_t *e, int note, int velocity);
void fm1anx_note_off(fm1anx_engine_t *e, int note);
void fm1anx_all_off(fm1anx_engine_t *e);
void fm1anx_set_worker(fm1anx_engine_t *e, int (*run)(void (*fn)(uint32_t), uint32_t arg), int (*wait)(void));
/* Called once per control span. May overlap scene setup and voices.
 * Only access independent state and the previous block until join. */
void fm1anx_set_post(fm1anx_engine_t *e, void (*post)(void *ctx), void *ctx);
/* Render n samples (any n) into mono float out[-1..1]. */
void fm1anx_render(fm1anx_engine_t *e, float *out, int n);
/* Render stereo (layer pan / unison spread). */
void fm1anx_render_stereo(fm1anx_engine_t *e, float *outl, float *outr, int n);

/* an overload: the quietest voice fades out in one block, new notes get one voice less (down to `floor`) */
void fm1anx_shed(fm1anx_engine_t *e, int floor);

#endif

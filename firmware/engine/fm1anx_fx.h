/* fm1anx_fx.h - AN1x / XG-era Yamaha effect chain, written from scratch:
 *   VCO engine (mono) -> Variation (insertion) -> 3-band EQ -> Delay + Reverb (send/return)
 * 1997 Yamaha effect-DSP style: delay memory is 16-bit (saturating), chorus taps
 * use linear interpolation, reverb after Dattorro (JAES 1997) with per-type sizes.
 * No malloc: the whole state is one struct (~270 KB at 48 kHz with the defaults
 * below); place it in PSRAM on the FM-1 or lower the lengths.
 * plieuwski
 */
#ifndef FM1ANX_FX_H
#define FM1ANX_FX_H

#include <stdint.h>
#include "an1x_voice.h"

#ifndef FM1ANX_FX_DLY_LEN
#define FM1ANX_FX_DLY_LEN 33100      /* per channel, 0.75 s at 44.1 kHz (the FM-1 rate; room for the second core) */
#endif
#ifndef FM1ANX_FX_VAR_LEN
#define FM1ANX_FX_VAR_LEN 4096       /* chorus/flanger/pitch, ~85 ms */
#endif
#ifndef FM1ANX_FX_REV_LEN
#define FM1ANX_FX_REV_LEN 30000      /* all reverb delay lines together (the reverb runs at half rate) */
#endif

typedef struct { int16_t *buf; uint32_t len, w; } fx_line_t;

/* VOP-style effect microcode (the AN1x loads its effects as 12-byte steps into the tone chip's DSP): one delay RAM
 * that a pointer walks down one address a sample, an accumulator, the last memory read (lr) and a few registers. */
enum { VOP_CLR, VOP_LDR, VOP_ADDR, VOP_WRR, VOP_MUL, VOP_RD, VOP_RDRAW, VOP_RDI, VOP_WR, VOP_WRAP, VOP_LP, VOP_HP,
       VOP_AP, VOP_DLY, VOP_TAPS };
typedef struct { uint8_t op, r, flag, pad; uint16_t a, b; float c; } vop_step_t;   /* 12 bytes, as on the chip */
#define VOP_MAX_STEPS 96
#define VOP_B 16          /* steps a pass (the shortest feedback lag through the RAM is longer) */
typedef struct { float b0, b1, b2, a1, a2, z1, z2; } fx_biquad_t;

enum { FX_VAR_CHORUS1, FX_VAR_CHORUS2, FX_VAR_FLANGER, FX_VAR_SYMPHONIC, FX_VAR_PHASER,
       FX_VAR_AUTOPAN, FX_VAR_ROTARY, FX_VAR_PITCH, FX_VAR_EXCITER, FX_VAR_COMP, FX_VAR_WAH,
       FX_VAR_DIST, FX_VAR_OVERDRIVE, FX_VAR_AMPSIM, FX_VAR_DIST_ROT, FX_VAR_COMP_DIST,
       FX_VAR_WAH_DIST, FX_VAR_COUNT };
enum { FX_DLY_LCR, FX_DLY_LR, FX_DLY_ECHO, FX_DLY_CROSS, FX_DLY_TEMPO,
       FX_DLY_ER1, FX_DLY_ER2, FX_DLY_GATE, FX_DLY_REVERSE, FX_DLY_COUNT };
enum { FX_REV_HALL1, FX_REV_HALL2, FX_REV_HALL3, FX_REV_ROOM1, FX_REV_ROOM2, FX_REV_STAGE1,
       FX_REV_STAGE2, FX_REV_PLATE, FX_REV_WHITEROOM, FX_REV_TUNNEL, FX_REV_CANYON,
       FX_REV_BASEMENT, FX_REV_COUNT };

/* decoded settings in real units (filled from the AN1x common block, or by hand) */
typedef struct {
    int   var_type; float var_wet;
    uint8_t var_p[16];               /* variation parameters P1.. as stored by the AN1x (2-byte values, up to 255) */
    int   eq_on; float eq_f[3], eq_g[3], eq_q;
    int   dly_type; float dly_return, dly_ms[4], dly_fb, dly_fb2, dly_clevel, dly_damp; int dly_note;
    int   rev_type; float rev_return, rev_time, rev_damp, rev_diffusion, rev_predelay_ms,
          rev_er, rev_hpf_hz, rev_lpf_hz;
    int   serial;                    /* delay feeds reverb */
} fm1anx_fx_settings_t;

typedef struct {
    float sr;
    fm1anx_fx_settings_t s;
    /* variation */
    int16_t var_mem[2][FM1ANX_FX_VAR_LEN];
    fx_line_t var_l, var_r;
    float env, ap[2][16], ap_fb[2], wah_low, wah_band, pitch_ph, ex_lp, pre_hp[2], dist_lp[2], comp_gain;
    uint32_t lfo_ph;                 /* 32-bit LFO phase, read through a 256-entry sine ROM table */
    /* derived from var_p by fm1anx_fx_apply (XG tables) */
    float v_rate, v_depth, v_fb, v_dly, v_drive, v_edge, v_out, v_lpf_k, v_hpf_k, v_thr, v_ratio,
          v_att, v_rel, v_mix, v_semis, v_pratio, v_q, v_cut, v_offset;
    int   v_dir, v_amp, v_stages, v_eq_on;
    fx_biquad_t v_eq[2][2], v_deq[2][2], ex_hp;
    float bpm;                             /* the voice tempo (tempo delay) */
    float v_ex_drv, v_ex_norm;             /* exciter: harmonics drive, its level trim */
    float v_makeup, wet_dc[2][2];    /* compressor make-up, DC cut (AC coupling) after nonlinear types */
    /* eq */
    fx_biquad_t eq[2][3];
    /* delay */
    int16_t dly_mem[2][FM1ANX_FX_DLY_LEN];
    fx_line_t dly_l, dly_r;
    uint32_t dly_tap[12];  /* up to 12 early reflections */
    float dly_lp[2], dly_hp[2], dly_hp_k, dly_lp_k;
    /* reverb (Dattorro-style tank, run as a VOP program: rl[] are its ranges of rev_mem) */
    int16_t rev_mem[FM1ANX_FX_REV_LEN];
    fx_line_t rl[14];
    float rev_lfo;
    float rsr, rev_in, rev_out[2], rev_mid[2];        /* the reverb at half rate: its rate, input sum, outputs */
    int   rev_ph;
    float rev_pre, rev_mod_span;
    uint16_t rev_early[8];
    uint16_t rev_tap[14];                             /* reverb output taps (samples)*/
    uint8_t eq_on[3];                                 /* EQ bands with gain (the flat ones skipped) */
    float rev_size, rev_decay, rev_damp_k, rev_er_gain, rev_diff_in, rev_diff_tank;
    /* precomputed coefficients (fm1anx_fx_apply) */
    float k_rev_hg, k_rev_lg;
    /* block LFO values (start, end of block), linearly interpolated per sample */
    float bl_s0[2], bl_c0[2], bl_saw[2], bl_rev[2], bl_phc[2], bl_wah_f;
    int   rev_built_type; float rev_built_sr;
    /* the reverb as a VOP program (compiled by fm1anx_fx_apply) */
    vop_step_t vop[VOP_MAX_STEPS]; int vop_n, vop_chunk; uint32_t vop_ptr; float vstate[8];
    uint16_t vop_tap[16];                             /* TAPS: addresses (+ sign in bit 15) */
} fm1anx_fx_t;

void fm1anx_fx_init(fm1anx_fx_t *fx, float sample_rate);
/* decode the AN1x common block (variation, EQ, delay, reverb) into settings */
void fm1anx_fx_from_patch(fm1anx_fx_t *fx, const an1x_voice_t *patch);
void fm1anx_fx_apply(fm1anx_fx_t *fx);                 /* after editing fx->s by hand */
/* variation dry/wet from scene byte 0x42 (1 dry, 64 D=W, 127 wet); call per block */
void fm1anx_fx_variation_control(fm1anx_fx_t *fx, float raw);
void fm1anx_fx_set_var_drywet(fm1anx_fx_t *fx, float raw);
/* mono in -> stereo out (in may alias outl) */
void fm1anx_fx_process(fm1anx_fx_t *fx, const float *in, float *outl, float *outr, int n);
/* stereo in -> stereo out (inputs may alias outputs) */
void fm1anx_fx_process_stereo(fm1anx_fx_t *fx, const float *inl, const float *inr, float *outl, float *outr, int n);

int fm1anx_fx_rev_tenths(int index);     /* AN1x Table 3, tenths of a second */
float fm1anx_fx_xg_freq(int idx);        /* XG EQ / filter frequency index -> Hz */
float fm1anx_fx_lfo_hz(int idx);         /* XG LFO table#1 -> Hz */

void fm1anx_fx_set_tempo(fm1anx_fx_t *fx, float bpm);   /* the voice tempo (tempo delay) */

#endif

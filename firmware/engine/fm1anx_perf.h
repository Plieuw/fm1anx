/* fm1anx_perf.h - performance layer around the engine and the effects:
 * arpeggiator (30 types), step sequencer (16 steps, note/vel/gate/CC lane),
 * Free EG (4 tracks x 192 steps), control matrix (16 slots per scene + 2 common),
 * layer modes (single / unison / dual / dual-unison / split), portamento,
 * tempo with MIDI clock, and MIDI note/CC routing. Reads everything from the
 * AN1x patch (see docs/PERFORMANCE.md for the byte map and what is estimated).
 * plieuwski
 */
#ifndef FM1ANX_PERF_H
#define FM1ANX_PERF_H

#include <stdint.h>
#include "an1x_voice.h"
#include "fm1anx_engine.h"
#include "fm1anx_fx.h"

/* matrix sources, as coded in the patch (96..115) */
enum { FM1ANX_SRC_AT = 96, FM1ANX_SRC_PB, FM1ANX_SRC_KEY, FM1ANX_SRC_VEL, FM1ANX_SRC_RND,
       FM1ANX_SRC_MW, FM1ANX_SRC_FV, FM1ANX_SRC_FC, FM1ANX_SRC_FS, FM1ANX_SRC_RBNX, FM1ANX_SRC_RBNZ,
       FM1ANX_SRC_KNOB1, FM1ANX_SRC_KNOB8 = FM1ANX_SRC_KNOB1 + 7, FM1ANX_SRC_SCENE, FM1ANX_SRC_END };

#define FM1ANX_MAX_ACTIVE 16

typedef struct {
    fm1anx_engine_t *e;
    fm1anx_fx_t *fx;
    const an1x_voice_t *p;
    float sr;

    /* decoded patch settings (AN1x Data List) */
    int   arp_on, arp_seq, arp_type, kbd_mode, hold, arp_scene, subdiv;
    float swing, vel_pct, gate_pct, bpm;                 /* vel_pct 0 = real time velocity */
    int   seq_base, seq_len, seq_loop, seq_cc, split_note;
    int   fe_trig, fe_loop, fe_dest[4], fe_sw[4]; float fe_len_s, fe_kt; int fe_bars;
    float fe_len_bars;
    struct { uint8_t src, dest; float depth; } mx[2][16], cmx[2];
    uint8_t cc_val[128];
    int independent_rx; /* configured receive channels differ */
    int8_t layer_cc[2][96]; /* -1 until received, raw matrix sources */
    int16_t layer_knob[2][8]; /* -1 until moved on this receive channel */
    uint8_t moved[128];                                  /* source touched since patch load (direct control pickup) */
    uint8_t direct_over[AN1X_SCENE_SIZE];                /* scene bytes currently set by direct control */
    int   scene_cc;                                      /* CC that drives the scene morph (default 1) */
    int   seq_pos, seq_dir;
    /* sources (index = code - 96) */
    float src[FM1ANX_SRC_END - FM1ANX_SRC_AT];
    float morph;
    int   transpose;

    /* keys */
    int8_t held[32]; uint8_t held_vel[32]; int nheld;   /* physically held (sorted for arp) */
    int   last_key;
    int   shift_key, hold_mode2;                                     /* key that sets the pattern shift (sel/shift modes) */
    const uint8_t *user_pat;                             /* 128 user patterns x 0x46 bytes (NULL = none) */
    const uint8_t *cur_pat, *pend_pat;                   /* playing pattern, pattern waiting for the loop end */
    int   seq_first_usr;                                 /* common 0x52 in step-SEQ mode: pattern on C#1 */
    int8_t chord[32]; uint8_t chord_vel[32]; int nchord; /* what the arp/seq plays (with hold) */
    int   sustain; int8_t sus_notes[32], sus_layer[32]; int nsus;
    int   keys_down;

    /* clock */
    uint8_t step_note, step_flash;       /* actual generated pitch and trigger flag for the LED snapshot */
    double step_left, beat_units;       /* one quarter = sample rate * 60, advance BPM per frame */
    int   step, running, paused;
    struct { int8_t note, layer; double left; } act[FM1ANX_MAX_ACTIVE]; int nact;
    double clk_last, t_now;
    float clk_bpm;
    uint32_t clk_stamp[6];  /* six MIDI intervals, modulo 24 MHz timer */
    uint8_t clk_count, clk_next, clk_source;
    uint32_t rng;

    /* free EG */
    double fe_pos, fe_read, fe_time, fe_span; int fe_dir, fe_pass, fe_done, fe_wait;   /* fe_wait: no trigger received yet */
    float fx_base_dly, fx_base_rev;    /* effect returns from the patch (matrix adds to these) */
    /* the effects run one render block behind the voices (on the second core beside its voices, when there is one):
     * the dry signal waits in a ring, the effects take the block FM1ANX_BLOCK samples back */
    float fx_in_peak, fx_out_peak;
    float dry_l[2 * FM1ANX_BLOCK], dry_r[2 * FM1ANX_BLOCK];
    float wet_l[FM1ANX_BLOCK], wet_r[FM1ANX_BLOCK];
    uint32_t dry_w;
    int fx_m;
    int   seq_cur; double seq_at;                 /* the step played last (the key lights), and when */
    float beat_ph;                              /* 0..1 within the beat (the tempo light)*/
    struct { float k, b0, a1, a2, hp, lp[2], z[2][4], dc[2][2]; uint32_t rng; } dac;   /* the AN1x's DAC + output stage */
    uint32_t fx_quiet;                          /* samples of silence in and out of the effects (they rest after 1 s) */
} fm1anx_perf_t;

void fm1anx_perf_init(fm1anx_perf_t *pf, fm1anx_engine_t *e, fm1anx_fx_t *fx, float sample_rate);
void fm1anx_perf_set_patch(fm1anx_perf_t *pf, const an1x_voice_t *patch);
/* Re-read common/seq/matrix/FX settings after a live edit, without stopping notes or the arp/seq. */
void fm1anx_perf_refresh(fm1anx_perf_t *pf);
/* User pattern bank for the step-SEQ select modes: 128 patterns of 0x46 bytes (AN1x SysEx 01 nn 00 layout).
 * The memory stays owned by the caller. */
void fm1anx_perf_set_user_patterns(fm1anx_perf_t *pf, const uint8_t *pats);

/* MIDI-style input */
void fm1anx_perf_note_on(fm1anx_perf_t *pf, int note, int vel);
void fm1anx_perf_note_off(fm1anx_perf_t *pf, int note);
void fm1anx_perf_cc(fm1anx_perf_t *pf, int cc, int value);
void fm1anx_perf_pitchbend(fm1anx_perf_t *pf, int value14);      /* 0..16383, 8192 = centre */
void fm1anx_perf_aftertouch(fm1anx_perf_t *pf, int value);
/* source is a stable nonzero ID. Zero is reserved for the audio-time API. */
void fm1anx_perf_realtime(fm1anx_perf_t *pf, unsigned source, unsigned status, uint32_t stamp24);
float fm1anx_perf_external_bpm(const fm1anx_perf_t *pf);
void fm1anx_perf_clock(fm1anx_perf_t *pf);                       /* MIDI clock tick (24 ppqn) */
void fm1anx_perf_start(fm1anx_perf_t *pf);
void fm1anx_perf_continue(fm1anx_perf_t *pf);
void fm1anx_perf_stop(fm1anx_perf_t *pf);

/* controls */
void fm1anx_perf_set_morph(fm1anx_perf_t *pf, float morph);      /* scene control 0..1 */
void fm1anx_perf_set_source(fm1anx_perf_t *pf, int src, float v); /* e.g. FM1ANX_SRC_KNOB1, 0..1 */
void fm1anx_perf_set_tempo(fm1anx_perf_t *pf, float bpm);

/* What an assign knob (1..8) does in the current scene: matrix param number (0 = none),
 * depth (-64..+63, 0 = direct control) and a display name. For the QUICK page. */
const char *fm1anx_perf_mx_name(int param);      /* matrix param 0..51 (46..51 = common list) */
/* the AN1x CC that sets the scene byte at off (as fm1anx_perf_cc receives it), -1 none: for sending knob moves */
int fm1anx_perf_cc_of(int off);
int fm1anx_perf_fe_offset(int d);                 /* Free EG track param 1..56 -> scene offset, -1 = off */
int fm1anx_perf_quick_edit(const fm1anx_perf_t *pf, an1x_voice_t *voice, int sc, int knob, int value);
const char *fm1anx_perf_quick_name(const fm1anx_perf_t *pf, int knob);
int fm1anx_perf_quick_pickup(const fm1anx_perf_t *pf, int knob, int edit_scene);
int fm1anx_perf_knob_start(const fm1anx_perf_t *pf, int knob);
int fm1anx_perf_knob_info(const fm1anx_perf_t *pf, int knob, int *param, int *depth, const char **name);

/* render: arp/seq timing, Free EG, matrix, engine, effects */
/* Consume peaks only between render calls on the audio thread. */
typedef struct {
    float peak[5];
    int voices, cap, fallback;
} fm1anx_meters_t;
fm1anx_meters_t fm1anx_read_meters(fm1anx_perf_t *pf);

void fm1anx_perf_mix(fm1anx_perf_t *pf, float *outl, float *outr, int n);
void fm1anx_perf_dac(fm1anx_perf_t *pf, float *outl, float *outr, int n);
/* Unity master convenience wrapper. */
void fm1anx_perf_process(fm1anx_perf_t *pf, float *outl, float *outr, int n);

#endif

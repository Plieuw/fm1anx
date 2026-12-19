/* fm1anx_perf.c - see fm1anx_perf.h. Written from scratch.
 * plieuwski
 */
#include <math.h>
#include <string.h>
#include "fm1anx_perf.h"

static inline float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

/* --- parameter maps ------------------------------------------------------------
 * Matrix destinations: the firmware list starting "Param Off, Scene Tune, PEG Decay ..." (0..49).
 * Values >= 0 are scene bytes; negative values are special targets. */
enum { T_OFF = -1, T_TUNE = -2, T_PORT = -3, T_CVOL = -4, T_CPAN = -5, T_VARP = -6, T_DLY = -7, T_REV = -8 };
static const int8_t k_mx_dest[50] = {
    T_OFF, T_TUNE, 0x03, 0x04, T_PORT, 0x07, 0x09, 0x0B, 0x10, 0x11, 0x14,
    0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1F,             /* VCO1 pitch, fine, edge, PW, PWM depth, pmod */
    0x21, 0x22, 0x23, 0x24, 0x25, 0x28,             /* VCO2 */
    0x29, 0x2A, 0x2B, 0x2C,                         /* levels, ring, noise */
    0x2D, 0x2E, 0x2F, 0x30,                         /* FEG ADSR */
    0x31, 0x33, 0x34, 0x36, 0x39,                   /* HPF, cutoff, resonance, FEG depth, VCF mod */
    0x3A, 0x3B, 0x3C, 0x3D,                         /* AEG ADSR */
    0x3E, 0x3F, 0x41, 0x42,                         /* feedback, VCA volume, VCA mod, variation D:W */
    T_OFF, T_CVOL, T_CPAN, T_VARP, T_DLY, T_REV };

/* Free EG destinations: the long firmware list "Param Off, PEG Decay, PEG Depth, PEG Sw ..."
 * (scene order), read with an offset of one: track dest d -> list entry d-1. */
static const int8_t k_fe_list[56] = {
    T_OFF, 0x03, 0x04, 0x05, T_OFF /* LFO1 wave */, 0x07, 0x09, 0x0B, 0x0F, 0x10, 0x11, 0x12, 0x13,
    0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1F,
    0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x28, 0x29, 0x2A, 0x2B, 0x2C,
    0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x32, 0x33, 0x34, 0x36, 0x37, 0x38, 0x39,
    0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x40, 0x41 };

/* Assignable parameter list (firmware: "off, Mod Dpt, Breath, ScneSel ..."), used for the
 * seq CC lane number and for incoming CCs that are not handled directly. */
static const int8_t k_cc_list[76] = {
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,   /* 0..13: handled elsewhere / not scene */
    0x07, 0x0B, 0x1F, 0x39, 0x09, 0x18, 0x10, 0x11, 0x12, 0x04, 0x05, 0x03, 0x2F, 0x30, 0x38, 0x3C,
    0x0F, 0x13, 0x14, 0x15, 0x16, -1, 0x2C, 0x17, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x28, 0x31,
    0x32, 0x37, 0x40, 0x3F, 0x3E, -1, -1, 0x29, 0x2A, 0x2B, 0x34, 0x3D, 0x3A, 0x33, 0x3B, 0x1A,
    0x19, 0x1B, 0x1C, 0x41, 0x36, 0x2D, 0x2E, -1, 0x1D, 0x26, -1, -1, -1, -1 };

/* arp subdivision (common 0x5D): 1/4, 1/6, 1/8, 1/12, 1/16, in quarter notes */
static const float k_subdiv[5] = { 1.f, 2.f / 3.f, 0.5f, 1.f / 3.f, 0.25f };
/* Free EG length (common 0x56), bars of 4/4 */
static const float k_fe_bars[9] = { 0.25f, 0.5f, 1.f, 1.5f, 2.f, 3.f, 4.f, 6.f, 8.f };

/* Arp pattern types 15..29 (Techno-A .. BassLineD). The AN1x's own patterns are not in
 * the firmware text, so these are original patterns written for fm1anx, in the spirit
 * of the names. notes: '0'-'3' chord index, 'a'-'d' +1 oct, 'A'-'D' +2 oct, '.' rest;
 * acc: X 127, x 100, - 70; gate: s 35%, n 70%, l 95%, t 120% (tie). */
static const struct { const char *n, *a, *g; } k_pat[15] = {
    { "0a1a0a2a0a1a0a3a", "X-x-X-x-X-x-X-x-", "snsnsnsnsnsnsnsn" },   /* Techno-A */
    { "0.0a.0a.0.0a.0a1", "X.x-.x-.X.x-.x-x", "s.ss.ss.s.ss.ssn" },   /* Techno-B */
    { "0123abcd0123ABCD", "X--xX--xX--xX--x", "nnnnnnnnnnnnnnnn" },   /* Techno-C */
    { "00.000.000.000.0", "X-.x-x.X-.x-x.x-", "ss.sss.sss.sss.s" },   /* Techno-D */
    { ".a.a.a.a.a.a.a.a", ".x.X.x.X.x.X.x.X", ".s.s.s.s.s.s.s.s" },   /* DAHouse */
    { "0..0..0.0..0..0.", "X..x..X.x..X..x.", "n..n..n.n..n..n." },   /* SyncopaA */
    { "0.a..0.a0..a.0a.", "X.x..X.xX..x.Xx.", "s.n..s.ns..n.sn." },   /* SyncopaB */
    { "0..0..0.1..1..1.", "X..x..-.X..x..-.", "n..n..n.n..n..n." },   /* SyncoEcho */
    { "0000111122223333", "Xx--Xx--Xx--Xx--", "ssssssssssssssss" },   /* TekkEchoA */
    { "0a0.1b1.2c2.3d3.", "Xx-.Xx-.Xx-.Xx-.", "sss.sss.sss.sss." },   /* TekkEchoB */
    { "0000000000000000", "X-x-x-x-X-x-x-x-", "ssssssssssssssss" },   /* PulseLine */
    { "0.0a.0.10.0a.0.2", "X.xX.x.xX.xX.x.x", "n.st.n.nn.st.n.n" },   /* BassLineA */
    { "00a.0.a01.0a.0b.", "Xxx.X.xXx.Xx.Xx.", "nst.n.snt.ns.nt." },   /* BassLineB */
    { "0.a.0.a.1.b.0.a.", "X.x.X.x.X.x.X.x.", "t.s.t.s.t.s.t.s." },   /* BassLineC */
    { "0a00a0010a00a002", "XxxXxxXxXxxXxxXx", "ssnssnsnssnssnsn" },   /* BassLineD */
};

/* --- helpers ----------------------------------------------------------------- */
static uint32_t rnd(fm1anx_perf_t *pf) { pf->rng = pf->rng * 1664525u + 1013904223u; return pf->rng >> 8; }

static void add_sorted(int8_t *list, uint8_t *vel, int *n, int note, int v)
{
    for (int i = 0; i < *n; i++) if (list[i] == note) { vel[i] = (uint8_t)v; return; }
    if (*n >= 32) return;
    int i = *n;
    while (i > 0 && list[i - 1] > note) { list[i] = list[i - 1]; vel[i] = vel[i - 1]; i--; }
    list[i] = (int8_t)note; vel[i] = (uint8_t)v; (*n)++;
}
static void remove_note(int8_t *list, uint8_t *vel, int *n, int note)
{
    int j = 0;
    for (int i = 0; i < *n; i++) if (list[i] != note) { list[j] = list[i]; if (vel) vel[j] = vel[i]; j++; }
    *n = j;
}

static int seq_mode_active(const fm1anx_perf_t *pf)
{
    if (!pf->arp_on) return 0;
    int scene = pf->morph < 0.5f ? 1 : 2;
    return (pf->arp_scene & scene) != 0;
}

static double step_samples(const fm1anx_perf_t *pf, int step)
{
    float bpm = pf->bpm;
    if (pf->clk_period > 0.0 && pf->t_now - pf->clk_last < 0.5) bpm = (float)(60.0 / (pf->clk_period * 24.0));
    double q = 60.0 / bpm * pf->sr * k_subdiv[pf->subdiv];
    double s = pf->swing;                                        /* swing on pairs of steps */
    return (step & 1) ? q * 2.0 * (1.0 - s) : q * 2.0 * s;
}

static void play(fm1anx_perf_t *pf, int note, int vel, double len)
{
    note = note < 0 ? 0 : note > 127 ? 127 : note;
    for (int i = 0; i < pf->nact; i++)                           /* same note still sounding: end it */
        if (pf->act[i].note == note) { fm1anx_note_off(pf->e, note); pf->act[i] = pf->act[--pf->nact]; break; }
    if (pf->nact >= FM1ANX_MAX_ACTIVE) { fm1anx_note_off(pf->e, pf->act[0].note); pf->act[0] = pf->act[--pf->nact]; }
    fm1anx_note_on(pf->e, note, vel < 1 ? 1 : vel > 127 ? 127 : vel);
    pf->act[pf->nact].note = (int8_t)note; pf->act[pf->nact].left = len; pf->nact++;
}

static void stop_all_steps(fm1anx_perf_t *pf)
{
    for (int i = 0; i < pf->nact; i++) fm1anx_note_off(pf->e, pf->act[i].note);
    pf->nact = 0;
    if (pf->seq_cc >= 0 && pf->seq_cc < 76 && k_cc_list[pf->seq_cc] >= 0) pf->e->over[k_cc_list[pf->seq_cc]] = -1;
}

/* --- one arp / seq step ----------------------------------------------------------- */
static void do_step(fm1anx_perf_t *pf, double len)
{
    if (pf->nchord == 0) return;
    if (pf->arp_seq) {                                           /* step sequencer */
        const uint8_t *q = pf->p->seq;
        int i = pf->step % pf->seq_len;
        int vel = q[22 + i];
        if (pf->seq_cc >= 0 && pf->seq_cc < 76 && k_cc_list[pf->seq_cc] >= 0)
            pf->e->over[k_cc_list[pf->seq_cc]] = q[54 + i];     /* CC lane sets its parameter per step */
        if (vel > 0) {
            int key = pf->chord[pf->nchord - 1];                 /* transposed by the last key held */
            int note = q[6 + i] + (key - 60) + pf->transpose;
            float gate = q[38 + i] / 64.f * pf->seq_gate;
            play(pf, note, vel, len * clampf(gate, 0.05f, 4.f));
        }
        return;
    }
    int t = pf->arp_type;
    if (t >= 15) {                                               /* pattern types */
        int k = pf->step & 15;
        char c = k_pat[t - 15].n[k];
        if (c == '.') return;
        int idx = 0, oct = 0;
        if (c >= '0' && c <= '3') idx = c - '0';
        else if (c >= 'a' && c <= 'd') { idx = c - 'a'; oct = 1; }
        else if (c >= 'A' && c <= 'D') { idx = c - 'A'; oct = 2; }
        oct += idx / pf->nchord; idx %= pf->nchord;
        char a = k_pat[t - 15].a[k], g = k_pat[t - 15].g[k];
        int vel = a == 'X' ? 127 : a == 'x' ? 100 : 70;
        float gate = g == 's' ? 0.35f : g == 'n' ? 0.7f : g == 'l' ? 0.95f : 1.2f;
        play(pf, pf->chord[idx] + 12 * oct + pf->transpose, vel * pf->chord_vel[idx] / 127, len * gate * pf->arp_gate);
        return;
    }
    static const int octs[3] = { 1, 2, 4 };
    int dir = t / 3, noct = octs[t % 3], n = pf->nchord * noct;
    int pos;
    switch (dir) {
    case 0: pos = pf->step % n; break;                                       /* up */
    case 1: pos = n - 1 - pf->step % n; break;                               /* down */
    case 2: { int per = 2 * n; int k = pf->step % per; pos = k < n ? k : per - 1 - k; break; }        /* up/down A */
    case 3: { int per = n > 1 ? 2 * n - 2 : 1; int k = pf->step % per; pos = k < n ? k : per - k; break; } /* up/down B */
    default: pos = (int)(rnd(pf) % (uint32_t)n); break;                       /* random */
    }
    int idx = pos % pf->nchord, oct = pos / pf->nchord;
    play(pf, pf->chord[idx] + 12 * oct + pf->transpose, pf->chord_vel[idx], len * pf->arp_gate);
}

/* --- patch ---------------------------------------------------------------------------- */
void fm1anx_perf_init(fm1anx_perf_t *pf, fm1anx_engine_t *e, fm1anx_fx_t *fx, float sample_rate)
{
    memset(pf, 0, sizeof *pf);
    pf->e = e; pf->fx = fx; pf->sr = sample_rate;
    pf->bpm = 120.f; pf->bend_range = 2.f; pf->rng = 0x2545F491u;
    for (int k = 0; k < 8; k++) pf->src[FM1ANX_SRC_KNOB1 + k - FM1ANX_SRC_AT] = 0.5f;   /* knobs centred */
    pf->src[FM1ANX_SRC_RBNX - FM1ANX_SRC_AT] = 0.5f;
}

void fm1anx_perf_set_patch(fm1anx_perf_t *pf, const an1x_voice_t *patch)
{
    const uint8_t *c = patch->common;
    fm1anx_engine_t *e = pf->e;
    stop_all_steps(pf);
    fm1anx_all_off(e);
    pf->p = patch;
    fm1anx_set_patch(e, patch);
    if (pf->fx) { fm1anx_fx_from_patch(pf->fx, patch); pf->fx_base_dly = pf->fx->s.dly_return; pf->fx_base_rev = pf->fx->s.rev_return; }

    /* layer, portamento */
    e->layer_mode = c[0x0C] <= 4 ? c[0x0C] : 0;
    e->layer_pan = clampf(c[0x0E] / 32.f, 0.f, 1.f);
    e->separation = c[0x0F] * 0.02f;
    e->split_note = c[0x12];
    e->porta_on = c[0x10] & 1;
    e->porta_s = 0.001f * exp2f(c[0x11] * (12.f / 127.f));
    pf->morph = c[0x0B] == 2 ? 1.f : 0.f;                       /* scene select: 1 scene 1, 2 scene 2, 3 both */
    fm1anx_set_morph(e, pf->morph);

    /* arp / seq */
    pf->arp_on = c[0x50] & 1;
    pf->arp_seq = c[0x51] & 1;
    pf->arp_type = c[0x52] < 30 ? c[0x52] : 0;
    pf->arp_hold = c[0x53] & 1;
    pf->seq_hold = c[0x54] & 1;
    pf->arp_scene = c[0x55] >= 1 && c[0x55] <= 3 ? c[0x55] : 3;
    pf->swing = clampf(c[0x57] / 100.f, 0.5f, 0.75f);
    pf->arp_gate = clampf(c[0x59] / 100.f, 0.05f, 1.27f);
    pf->seq_gate = clampf(c[0x5B] / 100.f, 0.05f, 1.27f);
    pf->subdiv = c[0x5D] <= 4 ? c[0x5D] : 4;
    pf->bpm = (float)c[0x5E] + 80.f;
    pf->transpose = (int)c[0x5F] - 64;
    pf->seq_len = patch->seq[1] >= 1 && patch->seq[1] <= 16 ? patch->seq[1] : 16;
    pf->seq_cc = patch->seq[3] ? patch->seq[3] : -1;

    /* free EG */
    pf->fe_trig = c[0x0D] <= 2 ? c[0x0D] : 0;
    pf->fe_pingpong = c[0x13] & 1;
    pf->fe_bars = k_fe_bars[c[0x56] <= 8 ? c[0x56] : 8];
    for (int t = 0; t < 4; t++) {
        int d = c[0x60 + 2 * t], on = c[0x61 + 2 * t];
        pf->fe_dest[t] = (on && d >= 2 && d <= 56) ? k_fe_list[d - 1] : T_OFF;
    }
    pf->fe_pos = 0.0; pf->fe_dir = 1;

    /* control matrix: 16 slots per scene (src, dest, depth 64 = 0) + 2 common slots */
    for (int sc = 0; sc < 2; sc++)
        for (int k = 0; k < 16; k++) {
            const uint8_t *m = patch->scene[sc] + AN1X_S_MATRIX + 3 * k;
            pf->mx[sc][k].src = m[0]; pf->mx[sc][k].dest = m[1]; pf->mx[sc][k].depth = (float)((int)m[2] - 64);
        }
    for (int k = 0; k < 2; k++) {
        pf->cmx[k].src = c[0x14 + 3 * k]; pf->cmx[k].dest = c[0x15 + 3 * k]; pf->cmx[k].depth = (float)((int)c[0x16 + 3 * k] - 64);
    }
    for (int i = 0; i < AN1X_SCENE_SIZE; i++) e->over[i] = -1;
    pf->nchord = pf->nheld = pf->nsus = 0; pf->keys_down = 0; pf->step = 0; pf->running = 0;
}

/* --- input --------------------------------------------------------------------------- */
void fm1anx_perf_note_on(fm1anx_perf_t *pf, int note, int vel)
{
    if (vel == 0) { fm1anx_perf_note_off(pf, note); return; }
    if (!pf->p) return;
    int first = pf->nheld == 0;
    add_sorted(pf->held, pf->held_vel, &pf->nheld, note, vel);
    if (pf->fe_trig == 2 || (pf->fe_trig == 1 && first)) { pf->fe_pos = 0.0; pf->fe_dir = 1; }
    if (seq_mode_active(pf)) {
        int hold = pf->arp_seq ? pf->seq_hold : pf->arp_hold;
        if (first && hold) pf->nchord = 0;                       /* new chord replaces the latched one */
        add_sorted(pf->chord, pf->chord_vel, &pf->nchord, note, vel);
        if (!pf->running) { pf->running = 1; pf->step = 0; pf->step_left = 0.0; }
        return;
    }
    fm1anx_note_on(pf->e, note, vel);
}

void fm1anx_perf_note_off(fm1anx_perf_t *pf, int note)
{
    remove_note(pf->held, pf->held_vel, &pf->nheld, note);
    if (pf->running || seq_mode_active(pf)) {
        int hold = pf->arp_seq ? pf->seq_hold : pf->arp_hold;
        if (!hold) remove_note(pf->chord, pf->chord_vel, &pf->nchord, note);
        if (pf->nchord == 0) { pf->running = 0; stop_all_steps(pf); }
        return;
    }
    if (pf->sustain) { if (pf->nsus < 32) pf->sus_notes[pf->nsus++] = (int8_t)note; return; }
    fm1anx_note_off(pf->e, note);
}

void fm1anx_perf_cc(fm1anx_perf_t *pf, int cc, int value)
{
    float v = value / 127.f;
    switch (cc) {
    case 1:  pf->src[FM1ANX_SRC_MW - FM1ANX_SRC_AT] = v; return;
    case 4:  pf->src[FM1ANX_SRC_FC - FM1ANX_SRC_AT] = v; return;
    case 5:  pf->e->porta_s = 0.001f * exp2f(value * (12.f / 127.f)); return;
    case 7:  pf->src[FM1ANX_SRC_FV - FM1ANX_SRC_AT] = v; pf->e->vol = v; return;
    case 10: pf->e->pan = (value - 64) / 64.f; return;
    case 11: pf->e->vol = v; return;
    case 64:
        pf->sustain = value >= 64; pf->src[FM1ANX_SRC_FS - FM1ANX_SRC_AT] = pf->sustain ? 1.f : 0.f;
        if (!pf->sustain) { for (int i = 0; i < pf->nsus; i++) fm1anx_note_off(pf->e, pf->sus_notes[i]); pf->nsus = 0; }
        return;
    case 65: pf->e->porta_on = value >= 64; return;
    case 120: case 123: stop_all_steps(pf); fm1anx_all_off(pf->e); pf->nheld = pf->nchord = 0; pf->running = 0; return;
    default: break;
    }
    if (cc >= 16 && cc <= 19) {                                 /* general purpose 1-4: knobs 1-4 */
        pf->src[FM1ANX_SRC_KNOB1 + cc - 16 - FM1ANX_SRC_AT] = v; return;
    }
    if (cc >= 80 && cc <= 83) {                                 /* general purpose 5-8: knobs 5-8 */
        pf->src[FM1ANX_SRC_KNOB1 + 4 + cc - 80 - FM1ANX_SRC_AT] = v; return;
    }
    if (cc < 76 && k_cc_list[cc] >= 0) pf->e->over[k_cc_list[cc]] = (int16_t)value;   /* parameter edit */
}

void fm1anx_perf_pitchbend(fm1anx_perf_t *pf, int value14)
{
    float b = clampf((value14 - 8192) / 8192.f, -1.f, 1.f);
    pf->src[FM1ANX_SRC_PB - FM1ANX_SRC_AT] = b;
}
void fm1anx_perf_aftertouch(fm1anx_perf_t *pf, int value) { pf->src[0] = value / 127.f; }
void fm1anx_perf_set_morph(fm1anx_perf_t *pf, float m) { pf->morph = clampf(m, 0.f, 1.f); fm1anx_set_morph(pf->e, pf->morph); }
void fm1anx_perf_set_source(fm1anx_perf_t *pf, int src, float v) { if (src >= FM1ANX_SRC_AT && src < FM1ANX_SRC_END) pf->src[src - FM1ANX_SRC_AT] = v; }
void fm1anx_perf_set_tempo(fm1anx_perf_t *pf, float bpm) { pf->bpm = clampf(bpm, 20.f, 300.f); }

void fm1anx_perf_clock(fm1anx_perf_t *pf)
{
    if (pf->clk_count > 0) {
        double d = pf->t_now - pf->clk_last;
        if (d > 0.0 && d < 0.25) pf->clk_period = pf->clk_period > 0.0 ? pf->clk_period * 0.9 + d * 0.1 : d;
    }
    pf->clk_last = pf->t_now; pf->clk_count++;
}
void fm1anx_perf_start(fm1anx_perf_t *pf) { pf->step = 0; pf->step_left = 0.0; pf->clk_count = 0; }
void fm1anx_perf_stop(fm1anx_perf_t *pf) { stop_all_steps(pf); }

/* --- modulation: Free EG + matrix -> engine offsets ------------------------------------ */
static float src_value(const fm1anx_perf_t *pf, int s)
{
    if (s < FM1ANX_SRC_AT || s >= FM1ANX_SRC_END) return 0.f;
    float v = pf->src[s - FM1ANX_SRC_AT];
    if (s == FM1ANX_SRC_RBNX || (s >= FM1ANX_SRC_KNOB1 && s <= FM1ANX_SRC_KNOB8)) return (v - 0.5f) * 2.f;  /* centred */
    if (s == FM1ANX_SRC_SCENE) return pf->morph;
    return v;
}

static void apply_target(fm1anx_perf_t *pf, int t, float amount, float *tune, float *vol, float *pan, float *dly, float *rev)
{
    fm1anx_engine_t *e = pf->e;
    if (t >= 0) { e->mod[t] += amount; return; }
    switch (t) {
    case T_TUNE: *tune += amount / 64.f; break;                 /* +-1 semitone at full depth */
    case T_PORT: e->porta_s = clampf(e->porta_s * exp2f(amount / 32.f), 0.0005f, 8.f); break;
    case T_CVOL: *vol += amount / 127.f; break;
    case T_CPAN: *pan += amount / 64.f; break;
    case T_DLY:  *dly += amount / 127.f; break;
    case T_REV:  *rev += amount / 127.f; break;
    default: break;
    }
}

static void modulate(fm1anx_perf_t *pf, int n)
{
    fm1anx_engine_t *e = pf->e;
    memset(e->mod, 0, sizeof e->mod);
    e->nvmod = 0;
    float tune = pf->src[FM1ANX_SRC_PB - FM1ANX_SRC_AT] * pf->bend_range, vol = 0.f, pan = 0.f, dly = 0.f, rev = 0.f;

    /* Free EG: 4 tracks x 192 steps, 128 = centre, played over the length in bars */
    double len = pf->fe_bars * 4.0 * 60.0 / pf->bpm * pf->sr;
    pf->fe_pos += pf->fe_dir * (double)n / len;
    if (pf->fe_pos >= 1.0) { if (pf->fe_pingpong) { pf->fe_pos = 2.0 - pf->fe_pos; pf->fe_dir = -1; } else pf->fe_pos -= 1.0; }
    if (pf->fe_pos < 0.0) { pf->fe_pos = -pf->fe_pos; pf->fe_dir = 1; }
    float fp = (float)pf->fe_pos * 191.f; int i0 = (int)fp; float fr = fp - (float)i0; int i1 = i0 < 191 ? i0 + 1 : 0;
    for (int t = 0; t < 4; t++) {
        if (pf->fe_dest[t] == T_OFF) continue;
        const uint8_t *tr = pf->p->free_eg + 192 * t;
        float val = tr[i0] + (tr[i1] - tr[i0]) * fr;
        apply_target(pf, pf->fe_dest[t], (val - 128.f) * 0.5f, &tune, &vol, &pan, &dly, &rev);
    }

    /* matrix: scene slots weighted by the morph, plus the two common slots */
    float w[2] = { 1.f - pf->morph, pf->morph };
    for (int sc = 0; sc < 3; sc++) {
        int nslot = sc < 2 ? 16 : 2;
        for (int k = 0; k < nslot; k++) {
            int s = sc < 2 ? pf->mx[sc][k].src : pf->cmx[k].src;
            int d = sc < 2 ? pf->mx[sc][k].dest : pf->cmx[k].dest;
            float depth = (sc < 2 ? pf->mx[sc][k].depth : pf->cmx[k].depth) * (sc < 2 ? w[sc] : 1.f);
            if (depth == 0.f || d >= 50) continue;
            int t = k_mx_dest[d];
            if (t == T_OFF) continue;
            float amount = depth * 2.f;                          /* full source = +-126 units */
            if (s == FM1ANX_SRC_KEY || s == FM1ANX_SRC_VEL || s == FM1ANX_SRC_RND) {
                if (t >= 0 && e->nvmod < 16) {
                    e->vmod[e->nvmod].dest = (uint8_t)t; e->vmod[e->nvmod].amount = amount;
                    e->vmod[e->nvmod].src = s == FM1ANX_SRC_KEY ? FM1ANX_VSRC_KEY : s == FM1ANX_SRC_VEL ? FM1ANX_VSRC_VEL : FM1ANX_VSRC_RND;
                    e->nvmod++;
                }
                continue;
            }
            float v = src_value(pf, s);
            if (v != 0.f) apply_target(pf, t, v * amount, &tune, &vol, &pan, &dly, &rev);
        }
    }
    e->tune_semis = tune;
    e->vol = clampf(1.f + vol, 0.f, 1.5f);
    e->pan = clampf(pan, -1.f, 1.f);
    if (pf->fx) {
        pf->fx->s.dly_return = clampf(pf->fx_base_dly + dly, 0.f, 1.f);
        pf->fx->s.rev_return = clampf(pf->fx_base_rev + rev, 0.f, 1.f);
    }
}

/* --- process ------------------------------------------------------------------------------ */
void fm1anx_perf_process(fm1anx_perf_t *pf, float *outl, float *outr, int n)
{
    while (n > 0) {
        int m = n < FM1ANX_BLOCK ? n : FM1ANX_BLOCK;
        if (pf->p) {
            /* step clock */
            for (int i = 0; i < pf->nact; ) {
                pf->act[i].left -= m;
                if (pf->act[i].left <= 0.0) { fm1anx_note_off(pf->e, pf->act[i].note); pf->act[i] = pf->act[--pf->nact]; }
                else i++;
            }
            if (pf->running) {
                pf->step_left -= m;
                while (pf->step_left <= 0.0) {
                    double len = step_samples(pf, pf->step);
                    do_step(pf, len);
                    pf->step++;
                    pf->step_left += len;
                }
            }
            modulate(pf, m);
            fm1anx_render_stereo(pf->e, outl, outr, m);
            if (pf->fx) {
                fm1anx_fx_set_var_drywet(pf->fx, pf->e->s.v[0x42]);
                fm1anx_fx_process_stereo(pf->fx, outl, outr, outl, outr, m);
            }
        } else { memset(outl, 0, sizeof(float) * (size_t)m); memset(outr, 0, sizeof(float) * (size_t)m); }
        pf->t_now += (double)m / pf->sr;
        outl += m; outr += m; n -= m;
    }
}

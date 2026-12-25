/* fm1anx_perf.c - see fm1anx_perf.h. Written from scratch.
 * plieuwski
 */
#include "fm1anx_math.h"
#include "fm1anx_trace.h"
#include "fm1anx_mem.h"
#include "fm1anx_perf.h"

static inline float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

/* --- parameter maps (AN1x Data List) -------------------------------------------------
 * Targets >= 0 are scene bytes; T2(x) marks the low byte of a 2-byte value (amount x2);
 * negative values are special targets. */
enum { T_OFF = -1, T_TUNE = -2, T_CVOL = -4, T_CPAN = -5, T_VARP = -6, T_DLY = -7, T_REV = -8 };
#define T2(x) ((x) | 0x80)
static inline int tgt_off(int t) { return t & 0x7F; }
static inline float tgt_scale(int t) { return (t & 0x80) ? 2.f : 1.f; }

/* Control matrix parameters 0..51: off, Scene Tune, Pitch Up, Pitch Down, PEG Decay, PEG Depth, Port Time,
 * LFO1 Speed, LFO1 Delay, LFO2 Speed, Sync Pitch, SyncPit Dp, FM Depth, VCO1 Pitch/Fine/Edge/PW/PWM Dp/Pmod Dp,
 * VCO2 (same), VCO1/VCO2 Level, Ring, Noise, FEG ADSR, HPF, Cutoff, Resonance, FEG Depth, VCF Mod Dp,
 * AEG ADSR, VCA Feedback, VCA Volume, VCA Mod Dp, Var D:W, then the common targets. */
static const int16_t k_mx_dest[52] = {
    T_OFF, T_TUNE, AN1X_S_PB_UP, AN1X_S_PB_DOWN, 0x03, 0x04, 0x07,
    T2(0x0B), 0x0C, T2(0x0E), 0x10, 0x11, 0x14,
    0x18, 0x19, 0x1A, 0x1B, 0x1C, T2(0x1F),
    0x21, 0x22, 0x23, 0x24, 0x25, T2(0x28),
    0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x33, 0x34, T2(0x36), 0x39,
    0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x41, 0x42,
    T_OFF, T_CVOL, T_CPAN, T_VARP, T_DLY, T_REV };

/* Common matrix params: off, Common Volume, Common Pan, Vari Param, Dly Return, Rev Return */
static const int16_t k_cmx_dest[6] = { T_OFF, T_CVOL, T_CPAN, T_VARP, T_DLY, T_REV };

static const char *const k_mx_name[52] = {
    "Off", "Scene Tune", "Pitch Up", "Pitch Down", "PEG Decay", "PEG Depth", "Port Time", "LFO1 Speed",
    "LFO1 Delay", "LFO2 Speed", "Sync Pitch", "SyncPit Dp", "FM Depth", "VCO1 Pitch", "VCO1 Fine", "VCO1 Edge",
    "VCO1 PW", "VCO1PWM Dp", "VCO1PmodDp", "VCO2 Pitch", "VCO2 Fine", "VCO2 Edge", "VCO2 PW", "VCO2PWM Dp",
    "VCO2PmodDp", "VCO1 Level", "VCO2 Level", "Ring Mod", "NoiseLevel", "FEG Attack", "FEG Decay", "FEG Sustin",
    "FEG Releas", "HPF Cutoff", "VCF Cutoff", "Resonance", "FEG Depth", "VCF Mod Dp", "AEG Attack", "AEG Decay",
    "AEG Sustin", "AEG Releas", "VCA Feedbk", "VCA Volume", "VCA Mod Dp", "VarEF D:W", "Off", "ComnVolume",
    "Comn Pan", "Vari Param", "Dly Return", "Rev Return" };

/* Free EG track parameters 1..56 (0 = off): "PEG Decay ... VCA Mod Dp" in scene order */
static const int16_t k_fe_list[57] = {
    T_OFF, T_OFF, 0x03, 0x04, 0x05, 0x09, T2(0x0B), 0x0C, T2(0x0E), 0x0F, 0x10, 0x11, 0x12, 0x13,
    0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, T2(0x1F),
    0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, T2(0x28), 0x29, 0x2A, 0x2B, 0x2C,
    0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x32, 0x33, 0x34, T2(0x36), 0x37, 0x38, 0x39,
    0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x40, 0x41 };

/* MIDI CC -> scene parameter (Data List: control change mode 1 + AN1x mode 2). -1 = not a scene parameter. */
static int16_t k_cc[128];
static void cc_map_init(void)
{
    static int done; if (done) return; done = 1;
    for (int i = 0; i < 128; i++) k_cc[i] = T_OFF;
    k_cc[93] = AN1X_S_VAR_DRYWET;
    k_cc[5] = 0x07;                                        /* portamento time */
    k_cc[71] = 0x34; k_cc[72] = 0x3D; k_cc[73] = 0x3A; k_cc[74] = 0x33; k_cc[75] = 0x3B;
    k_cc[9] = 0x00; k_cc[14] = 0x08; k_cc[15] = 0x09; k_cc[16] = T2(0x0B); k_cc[17] = T2(0x0E);
    k_cc[18] = T2(0x1F); k_cc[19] = 0x39; k_cc[20] = 0x0C; k_cc[21] = 0x18; k_cc[22] = 0x10; k_cc[23] = 0x11;
    k_cc[24] = 0x12; k_cc[25] = 0x04; k_cc[26] = 0x05; k_cc[27] = 0x03; k_cc[29] = 0x30; k_cc[30] = 0x38;
    k_cc[31] = 0x3C; k_cc[33] = 0x0F; k_cc[34] = 0x13; k_cc[35] = 0x14; k_cc[36] = 0x15; k_cc[37] = 0x16;
    k_cc[39] = 0x2C; k_cc[50] = 0x17; k_cc[51] = 0x20; k_cc[52] = 0x21; k_cc[53] = 0x22; k_cc[54] = 0x23;
    k_cc[55] = 0x24; k_cc[56] = 0x25; k_cc[57] = T2(0x28); k_cc[58] = 0x31; k_cc[59] = 0x32; k_cc[60] = 0x37;
    k_cc[61] = 0x40; k_cc[62] = 0x3F; k_cc[63] = 0x3E; k_cc[68] = 0x29; k_cc[69] = 0x2A; k_cc[70] = 0x2B;
    k_cc[76] = 0x1A; k_cc[77] = 0x19; k_cc[78] = 0x1B; k_cc[79] = 0x1C; k_cc[80] = 0x41; k_cc[81] = T2(0x36);
    k_cc[82] = 0x2D; k_cc[83] = 0x2E; k_cc[85] = 0x06; k_cc[86] = 0x1D; k_cc[87] = 0x26;
}

/* Subdivide / SEQ base unit 0..9: 3/8, 1/4, 3/16, 1/6, 1/8, 3/32, 1/12, 1/16, 1/24, 1/32 (in MIDI clocks) */
static const uint8_t k_subdiv[10] = { 36, 24, 18, 16, 12, 9, 8, 6, 4, 3 };
/* Free EG length bars (values 2..9) */
static const float k_fe_bars[8] = { 0.5f, 1.f, 1.5f, 2.f, 3.f, 4.f, 6.f, 8.f };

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

/* Dual polyphony can run the pattern on one layer while keys play the
 * other. Keep mono stacks and single-scene morph routing together. */
static int pattern_layer(const fm1anx_perf_t *pf)
{
    if (!pf->p || pf->arp_scene == 3 || (pf->e->layer_mode != FM1ANX_LAYER_DUAL &&
        pf->e->layer_mode != FM1ANX_LAYER_DUAL_UNISON) ||
        pf->p->scene[pf->morph >= 0.5f][AN1X_S_VOICE_MODE]) return -1;
    return pf->arp_scene - 1;
}

static void layer_note(fm1anx_engine_t *e, int layer, int note, int vel)
{
    int saved = e->layer_only;
    e->layer_only = (int8_t)layer;
    if (vel) fm1anx_note_on(e, note, vel);
    else fm1anx_note_off(e, note);
    e->layer_only = (int8_t)saved;
}

static int playmode_active(const fm1anx_perf_t *pf)
{
    if (!pf->arp_on) return 0;
    if (pf->e->layer_only < 0) return 1; /* local and omni input always control the pattern */
    int layer = pattern_layer(pf);
    if (layer >= 0) return pf->e->layer_only < 0 || pf->e->layer_only == layer;
    int scene = pf->morph < 0.5f ? 1 : 2;
    return (pf->arp_scene & scene) != 0;
}

/* FM1 performance override. Keep the pattern selector keys and the
 * C2 shift reference of Shift&Norm. All other keys shift around C3. */
static int selects_pattern(const fm1anx_perf_t *pf, int note)
{
    return pf->kbd_mode >= 2 && note < pf->split_note;
}
static int shift_base(const fm1anx_perf_t *pf) { return pf->kbd_mode == 1 ? 48 : 60; }

static void apply_pattern(fm1anx_perf_t *pf, const uint8_t *q)
{
    pf->cur_pat = q;
    pf->seq_base = q[0] <= 9 ? q[0] : 7;
    pf->seq_len = q[1] >= 1 && q[1] <= 16 ? q[1] : 16;
    pf->seq_loop = q[2] & 3;
    pf->seq_cc = q[3] <= 96 ? q[3] : 0;
}

static const uint8_t *select_pattern(const fm1anx_perf_t *pf, int key)
{
    if (key <= 36 || !pf->user_pat) return pf->p->seq;           /* C1 (and below): the voice pattern */
    int n = pf->seq_first_usr + (key - 37);
    return pf->user_pat + 0x46 * (n > 127 ? 127 : n);
}

float fm1anx_perf_external_bpm(const fm1anx_perf_t *pf)
{
    return pf->clk_bpm > 0.f && pf->t_now - pf->clk_last < 0.5 ? pf->clk_bpm : 0.f;
}

static float cur_bpm(const fm1anx_perf_t *pf)
{
    float external = fm1anx_perf_external_bpm(pf);
    return external > 0.f ? external : pf->bpm;
}

static double step_units(const fm1anx_perf_t *pf, int step)
{
    double q = 2.5 * pf->sr * k_subdiv[pf->arp_seq ? pf->seq_base : pf->subdiv];
    if (!pf->arp_seq) return q;                                  /* swing is a step-SEQ play effect */
    double s = pf->swing;
    return (step & 1) ? q * 2.0 * (1.0 - s) : q * 2.0 * s;
}

static int scale_vel(const fm1anx_perf_t *pf, int v, int played)
{
    if (pf->vel_pct <= 0.f) v = played;                          /* "real": velocity from the keyboard */
    else v = (int)((float)v * pf->vel_pct + 0.5f);
    return v < 1 ? 1 : v > 127 ? 127 : v;
}

static void fe_restart(fm1anx_perf_t *pf)
{
    pf->fe_read = pf->fe_time = pf->fe_pos = 0.0;
    pf->fe_dir = 1; pf->fe_pass = pf->fe_done = pf->fe_wait = 0;
}

static void play(fm1anx_perf_t *pf, int note, int vel, double len)
{
    note = note < 0 ? 0 : note > 127 ? 127 : note;
    for (int i = 0; i < pf->nact; i++)                           /* same note still sounding: end it */
        if (pf->act[i].note == note) { layer_note(pf->e, pf->act[i].layer, note, 0); pf->act[i] = pf->act[--pf->nact]; break; }
    if (pf->nact >= FM1ANX_MAX_ACTIVE) { layer_note(pf->e, pf->act[0].layer, pf->act[0].note, 0); pf->act[0] = pf->act[--pf->nact]; }
    int layer = pattern_layer(pf);
    if (layer < 0) layer = pf->e->layer_only;
    pf->act[pf->nact].layer = (int8_t)layer;
    layer_note(pf->e, layer, note, vel);
    pf->step_note = (uint8_t)note;
    pf->step_flash = 1;
    if (pf->fe_trig == 2) fe_restart(pf);
    pf->act[pf->nact].note = (int8_t)note; pf->act[pf->nact].left = len; pf->nact++;
}

static void cc_input(fm1anx_perf_t *pf, int cc, int value);

static void stop_all_steps(fm1anx_perf_t *pf)
{
    for (int i = 0; i < pf->nact; i++) layer_note(pf->e, pf->act[i].layer, pf->act[i].note, 0);
    pf->nact = 0; pf->step_flash = 0;
}

/* --- one arp / seq step ----------------------------------------------------------- */
static int seq_index(fm1anx_perf_t *pf)
{
    int n = pf->seq_len, i;
    switch (pf->seq_loop) {
    case 1: i = n - 1 - pf->seq_pos % n; break;                                   /* backward */
    case 2: { int per = n > 1 ? 2 * n - 2 : 1; int k = pf->seq_pos % per; i = k < n ? k : per - k; break; }   /* alternate A */
    case 3: { int per = 2 * n; int k = pf->seq_pos % per; i = k < n ? k : per - 1 - k; break; }              /* alternate B */
    default: i = pf->seq_pos % n; break;                                          /* forward */
    }
    pf->seq_pos++;
    return i;
}

static void do_step(fm1anx_perf_t *pf, double len)
{
    if (pf->nchord == 0) return;
    if (pf->arp_seq) {                                           /* step sequencer */
        const uint8_t *q = pf->cur_pat ? pf->cur_pat : pf->p->seq;
        int i = seq_index(pf);
        pf->seq_cur = i; pf->seq_at = pf->t_now;
        int vel = q[22 + i];
        if (pf->seq_cc > 0) {                                     /* CC lane: as if that CC was received */
            if (pf->seq_cc == 96) fm1anx_perf_aftertouch(pf, q[54 + i]);
            else cc_input(pf, pf->seq_cc, q[54 + i]);
        }
        if (vel > 0) {
            int shift = pf->shift_key - shift_base(pf);
            int note = q[6 + i] + shift + pf->transpose;
            float gate = (q[38 + i] / 64.f) * pf->gate_pct;       /* step gate (64 ~ one step) x play gate */
            play(pf, note, scale_vel(pf, vel, pf->chord_vel[pf->nchord - 1]), len * clampf(gate, 0.02f, 4.f));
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
        play(pf, pf->chord[idx] + 12 * oct + pf->transpose, scale_vel(pf, vel * pf->chord_vel[idx] / 127, pf->chord_vel[idx]), len * gate);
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
    play(pf, pf->chord[idx] + 12 * oct + pf->transpose, scale_vel(pf, pf->chord_vel[idx], pf->chord_vel[idx]), len * 0.8);
}

/* --- patch ---------------------------------------------------------------------------- */
void fm1anx_perf_init(fm1anx_perf_t *pf, fm1anx_engine_t *e, fm1anx_fx_t *fx, float sample_rate)
{
    cc_map_init();
    memset(pf, 0, sizeof *pf);
    pf->e = e; pf->fx = fx; pf->sr = sample_rate;
    {   /* the AN1x's output as measured (its noise generator into a recorder, AN1x 1.04): flat to ~8 kHz, -1.2 dB
         * at 12, -2.4 at 15, -4.3 at 18, -7.4 at 20, -10 at 21 kHz: a gentle pole and the reconstruction filter's
         * knee near Nyquist (fitted within 0.7 dB); the output's coupling capacitor (~6 Hz); the converter's own
         * hiss, ~-98 dBFS */
        float fc = 21220.f, q = 0.3f, w = 2.f * 3.14159265f * fminf(fc, sample_rate * 0.48f) / sample_rate;
        float cw = cosf(w), al = sinf(w) / (2.f * q), a0 = 1.f + al;
        pf->dac.k = 0.8436f;                         /* the pole (as fitted at 44.1 kHz) */
        pf->dac.b0 = (1.f - cw) * 0.5f / a0; pf->dac.a1 = -2.f * cw / a0; pf->dac.a2 = (1.f - al) / a0;
        pf->dac.hp = 1.f - 2.f * 3.14159265f * 6.f / sample_rate;
        pf->dac.rng = 0x1234567u;
    }
    pf->bpm = 120.f; pf->rng = 0x2545F491u; pf->scene_cc = 1; pf->last_key = 60;
    for (int k = 0; k < 8; k++) pf->src[FM1ANX_SRC_KNOB1 + k - FM1ANX_SRC_AT] = 0.f;    /* knobs: unipolar like CC sources (demo songs) */
    pf->src[FM1ANX_SRC_RBNX - FM1ANX_SRC_AT] = 0.5f;
}

/* Decode everything the performance layer reads from the voice. keep_play = 1: live edit from the menu
 * (notes, arp/seq position, morph and direct-control state stay). */
static void decode_patch(fm1anx_perf_t *pf, const an1x_voice_t *patch, int keep_play)
{
    const uint8_t *c = patch->common;
    fm1anx_engine_t *e = pf->e;
    if (pf->fx) { fm1anx_fx_from_patch(pf->fx, patch); pf->fx_base_dly = pf->fx->s.dly_return; pf->fx_base_rev = pf->fx->s.rev_return; }

    /* layer (0x0B-0x0F), tempo (0x10-0x11), split (0x12), portamento switch (0x13) */
    if (!keep_play) {
        /* Fixed scenes recall an endpoint. Scene Control retains the live position.
         * Recall must not trigger Dirct assignments. */
        if (c[0x0B] == 1 || c[0x0B] == 2) pf->morph = c[0x0B] == 2 ? 1.f : 0.f;
        if (pf->scene_cc == 1) {
            pf->cc_val[1] = (uint8_t)(pf->morph * 127.f + 0.5f);
            pf->src[FM1ANX_SRC_MW - FM1ANX_SRC_AT] = pf->morph;
        }
        fm1anx_set_morph(e, pf->morph);
    }
    e->layer_mode = c[0x0C] <= 5 ? c[0x0C] : 0;
    e->pan_mode = c[0x0D] <= 2 ? c[0x0D] : 0;
    if (!keep_play) e->pan_flip = 0;
    fm1anx_set_spread(e, clampf(c[0x0F], 0.f, 32.f) * 0.015f,
                      clampf(c[0x0E] / 32.f, 0.f, 1.f)); /* 1.5 cents/step estimated */
    int tempo = (c[0x10] << 7) | c[0x11];
    pf->bpm = tempo >= 40 && tempo <= 240 ? (float)tempo : 120.f; /* 39 = MIDI clock */
    pf->split_note = e->split_note = c[0x12];
    e->porta_on = c[0x13] & 1;

    /* arp / step seq (0x50-0x5B) */
    pf->arp_on = c[0x50] & 1;
    pf->arp_seq = c[0x51] & 1;
    pf->arp_type = c[0x52] < 30 ? c[0x52] : 0;
    pf->kbd_mode = c[0x53] & 3;
    pf->hold = c[0x54] ? 1 : 0;
    pf->hold_mode2 = pf->arp_seq && pf->kbd_mode >= 2 && c[0x54] == 2;   /* sel modes: switch after the loop */
    pf->arp_scene = c[0x55] >= 1 && c[0x55] <= 3 ? c[0x55] : 3;
    pf->subdiv = c[0x56] <= 9 ? c[0x56] : 7;
    pf->swing = clampf(c[0x57] / 100.f, 0.5f, 0.83f);
    int vel = (c[0x58] << 7) | c[0x59], gate = (c[0x5A] << 7) | c[0x5B];
    pf->vel_pct = vel <= 200 ? vel / 100.f : 1.f;
    pf->gate_pct = gate >= 1 && gate <= 200 ? gate / 100.f : 1.f;
    if (!keep_play) pf->transpose = 0;
    pf->seq_first_usr = c[0x52] & 127;                          /* step SEQ: user pattern on C#1 */
    if (!keep_play || !pf->cur_pat || pf->cur_pat == patch->seq) apply_pattern(pf, patch->seq);

    /* free EG (0x5C-0x67) */
    pf->fe_trig = c[0x5C] <= 2 ? c[0x5C] : 1;
    pf->fe_loop = c[0x5D] <= 4 ? c[0x5D] : 1;
    int len = c[0x5E];
    pf->fe_bars = len >= 2 && len <= 9;
    pf->fe_len_bars = pf->fe_bars ? k_fe_bars[len - 2] : 0.f;
    pf->fe_len_s = len <= 80 ? (len < 10 ? 1.f : len / 10.f) : 8.f + (len - 80) * 0.5f;
    pf->fe_kt = ((int)c[0x5F] - 64) / 64.f;
    for (int t = 0; t < 4; t++) {
        int d = c[0x60 + 2 * t];
        pf->fe_sw[t] = c[0x61 + 2 * t] & 3;                       /* 0 off, 1 scene 1, 2 scene 2, 3 both */
        pf->fe_dest[t] = (pf->fe_sw[t] && d >= 1 && d <= 56) ? k_fe_list[d] : T_OFF;
    }
    /* Bar mode uses the pattern clock. Timed tracks count audio frames. */
    pf->fe_span = pf->fe_bars ? pf->sr * 240.0 * pf->fe_len_bars
                            : (double)(int)(pf->sr * pf->fe_len_s + 0.5f);
    if (!keep_play) { fe_restart(pf); pf->fe_wait = 1; pf->paused = 0; }
    else pf->fe_time = pf->fe_pos * pf->fe_span;

    /* control matrix: 16 slots per scene (source, param, depth 64 = 0) + 2 common slots */
    for (int sc = 0; sc < 2; sc++)
        for (int k = 0; k < 16; k++) {
            const uint8_t *m = patch->scene[sc] + AN1X_S_MATRIX + 3 * k;
            pf->mx[sc][k].src = m[0]; pf->mx[sc][k].dest = m[1]; pf->mx[sc][k].depth = (float)((int)m[2] - 64);
        }
    for (int k = 0; k < 2; k++) {
        pf->cmx[k].src = c[0x14 + 3 * k]; pf->cmx[k].dest = c[0x15 + 3 * k]; pf->cmx[k].depth = (float)((int)c[0x16 + 3 * k] - 64);
    }
}

void fm1anx_perf_set_patch(fm1anx_perf_t *pf, const an1x_voice_t *patch)
{
    fm1anx_engine_t *e = pf->e;
    stop_all_steps(pf);
    fm1anx_all_off(e);
    /* Recall ends the old allocation. Normal note-off still uses the
     * musical release. A slot reused before rendering cancels its fade. */
    for (int i = 0; i < e->nvoices; ++i)
        if (e->voice[i].aeg.stage) e->voice[i].kill = 1;
    pf->p = patch;
    fm1anx_set_patch(e, patch);
    decode_patch(pf, patch, 0);
    for (int i = 0; i < AN1X_SCENE_SIZE; i++) e->over[i] = -1;
    for (int q = 0; q < 8; ++q) {
        pf->cc_val[41 + q] = 0;
        pf->src[FM1ANX_SRC_KNOB1 + q - FM1ANX_SRC_AT] = 0.f;
    }
    memset(pf->layer_cc, 0xff, sizeof pf->layer_cc);
    memset(pf->layer_knob, 0xff, sizeof pf->layer_knob);
    memset(pf->moved, 0, sizeof pf->moved); memset(pf->direct_over, 0, sizeof pf->direct_over);
    pf->nchord = pf->nheld = pf->nsus = 0; pf->keys_down = 0; pf->step = 0; pf->running = 0; pf->seq_pos = 0;
    pf->pend_pat = 0;
    pf->shift_key = shift_base(pf);
}

void fm1anx_perf_set_user_patterns(fm1anx_perf_t *pf, const uint8_t *pats) { pf->user_pat = pats; }

void fm1anx_perf_refresh(fm1anx_perf_t *pf)
{
    if (pf->p) {
        int was_on = pf->arp_on;
        decode_patch(pf, pf->p, 1);
        if (!was_on && pf->arp_on) { fm1anx_all_off(pf->e); pf->nheld = pf->nsus = 0; }
        if (!pf->arp_on && pf->running) {
            stop_all_steps(pf);
            pf->running = 0; pf->nchord = 0;
        }
    }
}

/* --- input --------------------------------------------------------------------------- */
void fm1anx_perf_note_on(fm1anx_perf_t *pf, int note, int vel)
{
    if (vel == 0) { fm1anx_perf_note_off(pf, note); return; }
    if (!pf->p) return;
    int first = pf->nheld == 0;
    add_sorted(pf->held, pf->held_vel, &pf->nheld, note, vel);
    /* Free EG trigger (AN1x): free = the first key after the voice was selected starts it, then it runs on;
     * kbd = every note on (keyboard / MIDI) restarts it; all = also every arp / step SEQ note (play()) */

    if (pf->fe_wait || (pf->fe_trig != 0 && !pf->running)) fe_restart(pf);
    if (playmode_active(pf)) {
        if (first && pf->hold) pf->nchord = 0;
        if (pf->arp_seq) {
            if (selects_pattern(pf, note)) {
                const uint8_t *q = select_pattern(pf, note);
                if (pf->running && pf->hold_mode2) pf->pend_pat = q;
                else apply_pattern(pf, q);
                if (!pf->running) pf->shift_key = shift_base(pf);
            } else pf->shift_key = note;
        }
        add_sorted(pf->chord, pf->chord_vel, &pf->nchord, note, vel);
        pf->last_key = note;
        if (!pf->running) {
            pf->running = 1; pf->step = 0; pf->seq_pos = 0;
            pf->step_left = pf->beat_units = 0.0; pf->beat_ph = 0.f; pf->paused = 0;
        }
        return;
    }
    fm1anx_note_on(pf->e, note, vel);
}

void fm1anx_perf_note_off(fm1anx_perf_t *pf, int note)
{
    remove_note(pf->held, pf->held_vel, &pf->nheld, note);
    int layer = pf->e->layer_only;
    int route = pattern_layer(pf);
    if (playmode_active(pf) || (pf->running && (layer < 0 || route < 0 || route == layer))) {
        if (!pf->hold) {
            remove_note(pf->chord, pf->chord_vel, &pf->nchord, note);
            if (!pf->nchord) { pf->running = 0; stop_all_steps(pf); }
            else if (pf->arp_seq && pf->shift_key == note) {
                int key = pf->chord[pf->nchord - 1];
                pf->shift_key = selects_pattern(pf, key) ? shift_base(pf) : key;
            }
        }
        return;
    }
    if (pf->sustain) { if (pf->nsus < 32) { pf->sus_layer[pf->nsus] = (int8_t)layer; pf->sus_notes[pf->nsus++] = (int8_t)note; } return; }
    layer_note(pf->e, layer, note, 0);
}

static void set_target_abs(fm1anx_perf_t *pf, int t, int value)
{
    if (t == T_OFF) return;
    int o = tgt_off(t);
    if (t & 0x80) { int v = value * 2; pf->e->over[o - 1] = (int16_t)(v >> 7); pf->e->over[o] = (int16_t)(v & 127); }
    else pf->e->over[o] = (int16_t)value;
}

static void cc_input(fm1anx_perf_t *pf, int cc, int value)
{
    if (cc < 0 || cc > 127 || value < 0 || value > 127) return;
    if (cc < 96) {
        for (int j = 0; j < 2; ++j)
            if (pf->e->layer_only < 0 || pf->e->layer_only == j) pf->layer_cc[j][cc] = (int8_t)value;
    }
    pf->cc_val[cc] = (uint8_t)value; pf->moved[cc] = 1;
    if (cc == 1) pf->moved[FM1ANX_SRC_MW] = 1;
    if (cc == 4) pf->moved[FM1ANX_SRC_FC] = 1;
    if (cc == 7) pf->moved[FM1ANX_SRC_FV] = 1;
    if (cc == 12) pf->moved[FM1ANX_SRC_RBNZ] = 1;
    if (cc == 13) pf->moved[FM1ANX_SRC_RBNX] = 1;
    if (cc == 64) pf->moved[FM1ANX_SRC_FS] = 1;
    float v = value / 127.f;
    if (cc == pf->scene_cc) {
        pf->morph = v;
        pf->moved[FM1ANX_SRC_SCENE] = 1;
        fm1anx_set_morph(pf->e, v);
    }
    if (cc >= 41 && cc <= 48) {          /* the 8 assignable knobs (system defaults: CC 41-48, Data List) */
        for (int j = 0; j < 2; j++) if (pf->e->layer_only < 0 || j == pf->e->layer_only)
            pf->layer_knob[j][cc - 41] = (int16_t)value;
        int s = FM1ANX_SRC_KNOB1 + (cc - 41);
        pf->src[s - FM1ANX_SRC_AT] = v; pf->moved[s] = 1;
        return;
    }
    switch (cc) {
    case 1:  pf->src[FM1ANX_SRC_MW - FM1ANX_SRC_AT] = v; return;
    case 3:  fm1anx_perf_set_morph(pf, v); return;
    case 8:  pf->e->layer_mode = value * 6 / 128; return;
    case 71: case 72: case 73: case 74: return;  /* offsets in modulate */
    case 4:  pf->src[FM1ANX_SRC_FC - FM1ANX_SRC_AT] = v; return;
    case 7:  pf->src[FM1ANX_SRC_FV - FM1ANX_SRC_AT] = v; return;
    case 10: return; /* combine CC10 with the matrix in each block */
    case 11: return; /* expression applied each block */
    case 12: pf->src[FM1ANX_SRC_RBNZ - FM1ANX_SRC_AT] = v; return;
    case 13: pf->src[FM1ANX_SRC_RBNX - FM1ANX_SRC_AT] = v; return;
    case 64:
        pf->sustain = value >= 64; pf->src[FM1ANX_SRC_FS - FM1ANX_SRC_AT] = pf->sustain ? 1.f : 0.f;
        if (!pf->sustain) { for (int i = 0; i < pf->nsus; i++) layer_note(pf->e, pf->sus_layer[i], pf->sus_notes[i], 0); pf->nsus = 0; }
        return;
    case 65: pf->e->porta_on = value >= 64; return;
    case 90:
        if (!pf->arp_on && value >= 64) { fm1anx_all_off(pf->e); pf->nsus = pf->nheld = 0; }
        pf->arp_on = value >= 64;
        if (!pf->arp_on) { stop_all_steps(pf); pf->running = pf->nchord = 0; pf->pend_pat = 0; }
        return;
    case 91: if (pf->fx) pf->fx_base_rev = v; return;
    case 94: if (pf->fx) pf->fx_base_dly = v; return;
    case 120: case 123: stop_all_steps(pf); fm1anx_all_off(pf->e); pf->nheld = pf->nchord = 0; pf->running = 0; return;
    default: break;
    }
    set_target_abs(pf, k_cc[cc], value);                         /* AN1x parameter CCs (mode 1 + 2) */
}

void fm1anx_perf_cc(fm1anx_perf_t *pf, int cc, int value) { cc_input(pf, cc, value); }

void fm1anx_perf_pitchbend(fm1anx_perf_t *pf, int value14)
{
    pf->src[FM1ANX_SRC_PB - FM1ANX_SRC_AT] = clampf((value14 - 8192) / 8192.f, -1.f, 1.f);
    pf->moved[FM1ANX_SRC_PB] = 1;
}
void fm1anx_perf_aftertouch(fm1anx_perf_t *pf, int value) { pf->src[0] = value / 127.f; pf->moved[FM1ANX_SRC_AT] = 1; }
void fm1anx_perf_set_morph(fm1anx_perf_t *pf, float m)
{
    m = clampf(m, 0.f, 1.f);
    if (pf->scene_cc == 1) { cc_input(pf, 1, (int)(m * 127.f + 0.5f)); return; }
    pf->morph = m;
    pf->moved[FM1ANX_SRC_SCENE] = 1;
    fm1anx_set_morph(pf->e, m);
}
void fm1anx_perf_set_source(fm1anx_perf_t *pf, int src, float v)
{
    if (src == FM1ANX_SRC_MW) { cc_input(pf, 1, (int)(clampf(v, 0.f, 1.f) * 127.f + 0.5f)); return; }
    if (src >= FM1ANX_SRC_KNOB1 && src <= FM1ANX_SRC_KNOB8) {
        cc_input(pf, 41 + src - FM1ANX_SRC_KNOB1, (int)(clampf(v, 0.f, 1.f) * 127.f + 0.5f));
        return;
    }
    if (src >= FM1ANX_SRC_AT && src < FM1ANX_SRC_END) { pf->src[src - FM1ANX_SRC_AT] = v; pf->moved[src] = 1; }
}

int fm1anx_perf_cc_of(int off)
{
    cc_map_init();
    for (int cc = 1; cc < 128; cc++)
        if (k_cc[cc] == off) return cc;       /* one-byte scene settings only (2-byte ones have no plain CC value) */
    return -1;
}

const char *fm1anx_perf_mx_name(int param) { return param >= 0 && param < 52 ? k_mx_name[param] : "?"; }

int fm1anx_perf_fe_offset(int d)
{
    if (d < 1 || d > 56 || k_fe_list[d] < 0) return -1;
    int t = k_fe_list[d];
    return (t & 0x80) ? tgt_off(t) - 1 : t;
}

static int knob_at(const fm1anx_perf_t *pf, int sc, int knob, int *param, int *depth, const char **name)
{
    int src = FM1ANX_SRC_KNOB1 + knob - 1;
    *param = 0; *depth = 0; *name = "--";
    if (!pf->p || knob < 1 || knob > 8) return 0;
    for (int k = 0; k < 16; k++)
        if ((pf->mx[sc][k].src == src || pf->mx[sc][k].src == 40 + knob) &&
            pf->mx[sc][k].dest < 52 && k_mx_dest[pf->mx[sc][k].dest] != T_OFF) {
            *param = pf->mx[sc][k].dest; *depth = (int)pf->mx[sc][k].depth; *name = k_mx_name[*param]; return 1;
        }
    for (int k = 0; k < 2; k++)
        if ((pf->cmx[k].src == src || pf->cmx[k].src == 40 + knob) && pf->cmx[k].dest > 0 && pf->cmx[k].dest < 6) {
            *param = 46 + pf->cmx[k].dest; *depth = (int)pf->cmx[k].depth; *name = k_mx_name[*param]; return 1;
        }
    return 0;
}
int fm1anx_perf_knob_info(const fm1anx_perf_t *pf, int knob, int *param, int *depth, const char **name)
{
    int sc = pf->morph >= 0.5f;
    if (knob_at(pf, sc, knob, param, depth, name)) return 1;
    /* In a stack or during morph the other scene can also be audible. */
    if (pf->p && (pf->e->layer_mode >= FM1ANX_LAYER_DUAL || (pf->morph > 0.f && pf->morph < 1.f)))
        return knob_at(pf, 1 - sc, knob, param, depth, name);
    return 0;
}
/* FM1 defaults only occupy gaps. A slot never writes the patch. */
static const int16_t quick_default[8] = {
    AN1X_S_VCF_CUTOFF, AN1X_S_RESONANCE, T2(AN1X_S_FEG_DEPTH + 1), AN1X_S_FEG_D,
    AN1X_S_ALGORITHM, AN1X_S_SYNC_PITCH, AN1X_S_SYNC_DEPTH, AN1X_S_FM_DEPTH
};
static const char *const quick_names[8] = {
    "VCF Cutoff", "Resonance", "FEG Depth", "FEG Decay",
    "Algorithm", "Sync Pitch", "SyncPitDep", "FM Depth"
};
const char *fm1anx_perf_quick_name(const fm1anx_perf_t *pf, int knob)
{
    int param, depth;
    const char *name;
    if (fm1anx_perf_knob_info(pf, knob, &param, &depth, &name)) return name;
    return knob >= 1 && knob <= 8 ? quick_names[knob - 1] : "--";
}
/* Empty slots retain the FM1 editor behaviour, including SAVE. Keep
 * scene differences and never edit a scene with its own assignment. */
int fm1anx_perf_quick_edit(const fm1anx_perf_t *pf, an1x_voice_t *voice, int sc, int knob, int value)
{
    int param, depth;
    const char *name;
    if (!voice || voice != pf->p || knob < 1 || knob > 8 || sc < 0 || sc > 1 ||
        fm1anx_perf_knob_info(pf, knob, &param, &depth, &name)) return 0;
    int t = quick_default[knob - 1], o = tgt_off(t);
    if (knob_at(pf, sc, knob, &param, &depth, &name)) sc ^= 1;
    int wide = (t & 128) != 0;
    const uint8_t *base = voice->scene[sc];
    int delta = wide ? value * 2 - ((base[o-1] << 7) | base[o]) : value - base[o];
    for (int j = 0; j < 2; ++j) {
        if (knob_at(pf, j, knob, &param, &depth, &name)) continue;
        uint8_t *v = voice->scene[j];
        if (wide) {
            int x = (int)clampf(((v[o-1] << 7) | v[o]) + delta, 0.f, 255.f);
            v[o-1] = (uint8_t)(x >> 7); v[o] = (uint8_t)(x & 127);
        } else v[o] = t == AN1X_S_ALGORITHM ? (uint8_t)(value / 32) :
                      (uint8_t)clampf(v[o] + delta, 0.f, 127.f);
    }
    return 1;
}
int fm1anx_perf_knob_start(const fm1anx_perf_t *pf, int knob)
{
    return fm1anx_perf_quick_pickup(pf, knob, pf->morph >= 0.5f);
}
int fm1anx_perf_quick_pickup(const fm1anx_perf_t *pf, int knob, int edit_scene)
{
    int sc = pf->morph >= 0.5f, d, depth;
    const char *name;
    if (!pf->p || knob < 1 || knob > 8) return 0;
    int assigned = fm1anx_perf_knob_info(pf, knob, &d, &depth, &name);
    if (pf->moved[40 + knob]) return pf->cc_val[40 + knob];
    if (assigned && !knob_at(pf, sc, knob, &d, &depth, &name)) {
        sc ^= 1;
        if (!knob_at(pf, sc, knob, &d, &depth, &name)) return 0;
    }
    if (!assigned && !knob_at(pf, !!edit_scene, knob, &d, &depth, &name)) sc = !!edit_scene;
    if (depth) return 0; /* untouched CC is unipolar zero */
    int t = assigned ? k_mx_dest[d] : quick_default[knob - 1];
    if (t == AN1X_S_ALGORITHM) return pf->p->scene[sc][t] * 127 / 3;
    if (t == T_DLY) return pf->p->common[0x31];
    if (t == T_REV) return pf->p->common[0x41];
    if (t == T_VARP) return pf->p->common[0x1d];
    if (t == T_CVOL) return 127;
    if (t < 0) return 64;
    const uint8_t *scn = pf->p->scene[sc];
    int o = tgt_off(t);
    return t & 128 ? ((scn[o - 1] << 7) | scn[o]) >> 1 : scn[o];
}
void fm1anx_perf_set_tempo(fm1anx_perf_t *pf, float bpm) { pf->bpm = clampf(bpm, 20.f, 300.f); }

/* The first clock owns transport until it expires. Keep the preset
 * BPM intact. A rolling six-tick window attenuates packet jitter; the
 * subtraction also works across the platform timer wrap. */
void fm1anx_perf_realtime(fm1anx_perf_t *pf, unsigned source, unsigned status, uint32_t stamp24)
{
    double age = pf->t_now - pf->clk_last;
    if (pf->clk_count && age >= (pf->clk_bpm > 0.f ? 0.5 : 0.16)) {
        pf->clk_count = pf->clk_next = 0;
        pf->clk_bpm = 0.f;
    }
    if (pf->clk_count && pf->clk_source != source) return;
    if (status == 0xfa) { fm1anx_perf_start(pf); return; }
    if (status == 0xfb) { fm1anx_perf_continue(pf); return; }
    if (status == 0xfc) { fm1anx_perf_stop(pf); return; }
    if (status != 0xf8) return;
    unsigned n = pf->clk_count;
    if (n) {
        uint32_t span = stamp24 - pf->clk_stamp[n == 6 ? pf->clk_next : 0];
        /* 24 MHz * 60 / 24 PPQN. Ignore outliers, including BLE batches.
         * Never renew an old tempo indefinitely on invalid input. */
        if (span >= n * 180000u && span <= n * 3200000u) {
            pf->clk_bpm = 60000000.f * n / (float)span;
            pf->clk_last = pf->t_now;
        }
    } else {
        pf->clk_source = (uint8_t)source;
        pf->clk_last = pf->t_now;
    }
    pf->clk_stamp[pf->clk_next] = stamp24;
    if (++pf->clk_next == 6) pf->clk_next = 0;
    if (n < 6) ++pf->clk_count;
}

/* Offline and legacy callers timestamp clocks from the audio cursor. */
void fm1anx_perf_clock(fm1anx_perf_t *pf)
{
    double seconds = pf->t_now - (double)(uint32_t)(pf->t_now / 128.0) * 128.0;
    uint32_t stamp = (uint32_t)(seconds * 24000000.0 + 0.5);
    stamp += (uint32_t)(pf->t_now / 128.0) * 3072000000u;
    fm1anx_perf_realtime(pf, 0, 0xf8, stamp);
}

void fm1anx_perf_start(fm1anx_perf_t *pf)
{
    stop_all_steps(pf);
    pf->step = pf->seq_pos = pf->paused = 0;
    pf->beat_units = pf->step_left = 0.0; pf->beat_ph = 0.f;
    if (pf->running && pf->fe_bars && !pf->fe_wait) fe_restart(pf);
}
void fm1anx_perf_continue(fm1anx_perf_t *pf) { pf->paused = 0; }
void fm1anx_perf_stop(fm1anx_perf_t *pf)
{
    stop_all_steps(pf);
    pf->paused = pf->running;
}

/* --- modulation: Free EG + matrix -> engine offsets ------------------------------------ */
static float src_value(const fm1anx_perf_t *pf, int s)
{
    /* CC13 is the horizontal ribbon. Keep absolute Dirct in src_raw. */
    if (s == 13) return pf->moved[13] ? (pf->cc_val[13] - 64.f) / 64.f : 0.f;
    if (s >= 1 && s <= 95) return pf->cc_val[s] / 127.f;         /* MIDI CC sources */
    if (s < FM1ANX_SRC_AT || s >= FM1ANX_SRC_END) return 0.f;
    float v = pf->src[s - FM1ANX_SRC_AT];
    if (s == FM1ANX_SRC_RBNX) return (v - 0.5f) * 2.f;  /* centred */
    if (s == FM1ANX_SRC_SCENE) return pf->morph;
    return v;
}

static float src_raw(const fm1anx_perf_t *pf, int s)        /* 0..1, for direct control */
{
    if (s >= 1 && s <= 95) return pf->cc_val[s] / 127.f;
    if (s == FM1ANX_SRC_PB) return 0.5f + 0.5f * pf->src[FM1ANX_SRC_PB - FM1ANX_SRC_AT];
    if (s == FM1ANX_SRC_SCENE) return pf->morph;
    if (s >= FM1ANX_SRC_AT && s < FM1ANX_SRC_END) return pf->src[s - FM1ANX_SRC_AT];
    return 0.f;
}

static void apply_target(fm1anx_perf_t *pf, int t, float amount, float *tune, float *vol, float *pan, float *dly, float *rev)
{
    fm1anx_engine_t *e = pf->e;
    if (t >= 0) { e->mod[tgt_off(t)] += amount * tgt_scale(t); return; }
    switch (t) {
    case T_TUNE: *tune += amount / 64.f; break;                 /* +-1 semitone at full depth */
    case T_CVOL: *vol += amount / 127.f; break;
    case T_CPAN: *pan += amount / 64.f; break;
    case T_DLY:  *dly += amount / 127.f; break;
    case T_REV:  *rev += amount / 127.f; break;
    default: break;
    }
}

static float fe_value(const fm1anx_perf_t *pf, int t)
{
    float fp = (float)pf->fe_read * 191.f; int i0 = (int)fp; float fr = fp - (float)i0; int i1 = i0 < 191 ? i0 + 1 : 191;
    const uint8_t *tr = pf->p->free_eg + 192 * t;
    return tr[i0] + (tr[i1] - tr[i0]) * fr;
}

/* Read at the beginning of a slice, advance afterwards. Keep overshoot
 * on fractional boundaries. Half loops revisit only the second half. */
static double fe_rate(const fm1anx_perf_t *pf, double bpm)
{
    if (pf->fe_wait || (pf->fe_done && !pf->fe_loop) || (pf->fe_bars && pf->paused)) return 0.0;
    double rate = pf->fe_bars ? bpm : 1.0;
    if (pf->fe_kt != 0.f && pf->nheld)
        rate *= exp2f(pf->fe_kt * (pf->held[pf->nheld - 1] - 60.f) / 12.f);
    return rate;
}

static double fe_limit(const fm1anx_perf_t *pf)
{
    if (pf->fe_dir > 0) return pf->fe_span;
    return pf->fe_loop == 4 && pf->fe_pass ? pf->fe_span * 0.5 : 0.0;
}

static void free_eg_advance(fm1anx_perf_t *pf, double delta)
{
    if (delta <= 0.0) return;
    double span = pf->fe_span;
    pf->fe_time += pf->fe_dir * delta;
    int edge = pf->fe_time >= span || (pf->fe_dir < 0 && pf->fe_time <= fe_limit(pf));
    if (pf->fe_time >= span) {
        pf->fe_pass = 1;
        switch (pf->fe_loop) {
        case 0: pf->fe_time = span; pf->fe_done = 1; break;
        case 3: case 4: pf->fe_time = 2.0 * span - pf->fe_time; pf->fe_dir = -1; break;
        default: pf->fe_time -= pf->fe_loop == 2 ? 0.5 * span : span; break;
        }
    } else if (pf->fe_dir < 0 && pf->fe_time <= fe_limit(pf)) {
        pf->fe_time = 2.0 * fe_limit(pf) - pf->fe_time; pf->fe_dir = 1;
    }
    pf->fe_pos = pf->fe_time / span;
    if (edge) pf->fe_read = pf->fe_pos;
}

static void modulate(fm1anx_perf_t *pf)
{
    fm1anx_engine_t *e = pf->e;
    memset(e->mod, 0, sizeof e->mod);
    e->nvmod = 0;
    e->layered_mod = e->layer_mode >= FM1ANX_LAYER_DUAL;
    for (int i = 0; i < AN1X_SCENE_SIZE; i++) if (pf->direct_over[i]) { e->over[i] = -1; pf->direct_over[i] = 0; }
    for (int q = 0; q < 8; ++q) if (pf->moved[41 + q]) {
        int d, depth;
        const char *name;
        if (fm1anx_perf_knob_info(pf, q + 1, &d, &depth, &name)) continue;
        int t = quick_default[q], o = tgt_off(t), value = pf->cc_val[41 + q];
        if (o <= 0 || o >= AN1X_SCENE_SIZE) continue;
        set_target_abs(pf, t, t == AN1X_S_ALGORITHM ? value / 32 : value);
        pf->direct_over[o] = 1;
        if (t & 128) pf->direct_over[o - 1] = 1;
    }
    if (e->layered_mod) {
        memset(e->layer_mod, 0, sizeof e->layer_mod);
        for (int j = 0; j < 2; j++) memcpy(e->layer_over[j], e->over, sizeof e->layer_over[j]);
    }
    const uint8_t *sc = pf->p->scene[pf->morph < 0.5f ? 0 : 1];
    float pb = pf->src[FM1ANX_SRC_PB - FM1ANX_SRC_AT];
    float tune = pb * (pb >= 0.f ? (float)(sc[AN1X_S_PB_UP] - 64) : -(float)(sc[AN1X_S_PB_DOWN] - 64));
    float vol = 0.f, pan = 0.f, dly = 0.f, rev = 0.f;
    float variation = (float)pf->p->common[0x1d] + 128.f * pf->p->common[0x1c];
    float w[2] = { 1.f - pf->morph, pf->morph };

    /* Free EG: 4 tracks x 192 steps, 128 = centre: each step the knob's move from its base (the scene's value),
     * in the parameter's own steps (1..255 = -127..+127), added to the scene value and clipped to its range */

    for (int t = 0; t < 4; t++) {
        if (pf->fe_wait || pf->fe_dest[t] == T_OFF) continue;
        float sw = pf->fe_sw[t] == 3 ? 1.f : pf->fe_sw[t] == 1 ? w[0] : w[1];
        float amount = fe_value(pf, t) - 128.f;
        int target = pf->fe_dest[t];
        if (e->layered_mod && target >= 0)
            for (int j = 0; j < 2; j++) if (pf->fe_sw[t] & (1 << j))
                e->layer_mod[j][tgt_off(target)] += amount * tgt_scale(target);
        apply_target(pf, target, amount * sw, &tune, &vol, &pan, &dly, &rev);
    }

    /* matrix: scene slots weighted by the morph, plus the two common slots.
     * Depth 0 ("Dirct") = direct control: once its source is moved, the source sets the parameter absolutely. */
    for (int sl = 0; sl < 3; sl++) {
        int nslot = sl < 2 ? 16 : 2;
        if (!e->layered_mod && sl < 2 && w[sl] <= 0.f && pf->morph != (float)sl) continue;
        for (int k = 0; k < nslot; k++) {
            int s = sl < 2 ? pf->mx[sl][k].src : pf->cmx[k].src;
            int d = sl < 2 ? pf->mx[sl][k].dest : pf->cmx[k].dest;
            float depth = sl < 2 ? pf->mx[sl][k].depth : pf->cmx[k].depth;
            if (s == 0 || d == 0) continue;
            int t = sl < 2 ? (d < 52 ? k_mx_dest[d] : T_OFF) : (d < 6 ? k_cmx_dest[d] : T_OFF);
            if (t == T_OFF) continue;
            int local = e->layered_mod && sl < 2 && t >= 0;
            int knob = s >= 41 && s <= 48 ? s - 41 :
                s >= FM1ANX_SRC_KNOB1 && s <= FM1ANX_SRC_KNOB8 ? s - FM1ANX_SRC_KNOB1 : -1;
            int by_layer = local && knob >= 0;
            /* Named and numeric knob routes share the same per-part pickup.
             * Other numeric sources follow their receive channel as well. */
            int raw = local && knob < 0 && s > 1 && s < 96;
            if (raw && pf->layer_cc[sl][s] < 0) continue;
            if (by_layer && pf->layer_knob[sl][knob] < 0) continue;
            if (local && depth == 0.f && pf->moved[s]) {
                int o = tgt_off(t);
                float v = by_layer ? pf->layer_knob[sl][knob] / 127.f : raw ? pf->layer_cc[sl][s] / 127.f : src_raw(pf, s);
                int x = (int)(v * 254.f);
                if (t & 0x80) e->layer_over[sl][o - 1] = (int16_t)(x >> 7);
                e->layer_over[sl][o] = (int16_t)((t & 0x80) ? x & 127 : (int)(v * 127.f + 0.5f));
            }
            if (depth == 0.f) {                                  /* direct control */
                if (!pf->moved[s] || (sl < 2 && (pf->morph < 0.5f) != (sl == 0))) continue;
                float v = by_layer ? pf->layer_knob[sl][knob] / 127.f : raw ? pf->layer_cc[sl][s] / 127.f : src_raw(pf, s);
                if (t >= 0) {
                    int o = tgt_off(t);
                    if (t & 0x80) { int x = (int)(v * 254.f); e->over[o - 1] = (int16_t)(x >> 7); e->over[o] = (int16_t)(x & 127);
                                    pf->direct_over[o - 1] = pf->direct_over[o] = 1; }
                    else { e->over[o] = (int16_t)(v * 127.f + 0.5f); pf->direct_over[o] = 1; }
                } else if (t == T_VARP) variation = v * 127.f;
                else if (t == T_TUNE) tune += 2.f * v - 1.f;
                else if (t == T_CVOL) vol += v - 1.f;
                else if (t == T_CPAN) pan += v * 2.f - 1.f;
                else if (t == T_DLY) dly += v - pf->fx_base_dly;
                else if (t == T_REV) rev += v - pf->fx_base_rev;
                continue;
            }
            float weight = sl < 2 ? w[sl] : 1.f;
            float amount = depth * 2.f;                          /* full source = +-126 units */
            if (s == FM1ANX_SRC_KEY || s == FM1ANX_SRC_VEL || s == FM1ANX_SRC_RND) {
                if (t >= 0 && e->nvmod < 32) {
                    e->vmod[e->nvmod].dest = (uint8_t)tgt_off(t); e->vmod[e->nvmod].amount = amount * tgt_scale(t) * (local ? 1.f : weight);
                    e->vmod[e->nvmod].layer_mask = local ? (uint8_t)(1 << sl) : 0;
                    e->vmod[e->nvmod].src = s == FM1ANX_SRC_KEY ? FM1ANX_VSRC_KEY : s == FM1ANX_SRC_VEL ? FM1ANX_VSRC_VEL : FM1ANX_VSRC_RND;
                    e->nvmod++;
                }
                continue;
            }
            float v = by_layer ? pf->layer_knob[sl][knob] / 127.f : raw ?
                      (s == 13 ? (pf->layer_cc[sl][s] - 64.f) / 64.f : pf->layer_cc[sl][s] / 127.f)
                      : src_value(pf, s);
            if (t == T_VARP) variation += v * amount * weight;
            if (local) e->layer_mod[sl][tgt_off(t)] += v * amount * tgt_scale(t);
            if (v != 0.f) apply_target(pf, t, v * amount * weight, &tune, &vol, &pan, &dly, &rev);
        }
    }
    e->tune_semis = tune;
    for (int cc = 71; cc <= 74; ++cc) if (pf->moved[cc]) {
        int o = k_cc[cc];
        float offset = (int)pf->cc_val[cc] - 64;
        e->mod[o] += offset;
        if (e->layered_mod) for (int j = 0; j < 2; ++j)
            if (pf->layer_cc[j][cc] >= 0) e->layer_mod[j][o] += pf->layer_cc[j][cc] - 64;
    }
    e->vol = clampf(1.f + vol, 0.f, 1.5f);
    if (e->layered_mod) {
        for (int j = 0; j < 2; ++j) {
            int volume = pf->layer_cc[j][7], expression = pf->layer_cc[j][11];
            /* CC7 / CC11 as on the AN1x: gain (v/127)^2 (40 log10), measured on the Splinklr demo's fade */
            float gv = volume < 0 ? 1.f : volume / 127.f, ge = expression < 0 ? 1.f : expression / 127.f;
            e->part_gain[j] = gv * gv * ge * ge;
        }
    } else {
        if (pf->moved[7]) { float g = pf->cc_val[7] / 127.f; e->vol *= g * g; }     /* (v/127)^2, as above */
        if (pf->moved[11]) { float g = pf->cc_val[11] / 127.f; e->vol *= g * g; }
    }
    if (pf->moved[10]) {
        int offset = (int)pf->cc_val[10] - 64;
        pan += offset / (offset > 0 ? 63.f : 64.f);
    }
    e->pan = clampf(pan, -1.f, 1.f);
    if (pf->fx) {
        fm1anx_fx_variation_control(pf->fx, variation);
        pf->fx->s.dly_return = clampf(pf->fx_base_dly + dly, 0.f, 1.f);
        pf->fx->s.rev_return = clampf(pf->fx_base_rev + rev, 0.f, 1.f);
    }
}

float fm1anx_rev_load = 1.6f;
/* --- process ------------------------------------------------------------------------------ */
/* the effects' share of a block (runs on the second core when there is one): the dry block FM1ANX_BLOCK samples back */
#define DRY_MASK (2u * FM1ANX_BLOCK - 1u)
static void fx_post(void *ctx)
{
    fm1anx_perf_t *pf = ctx;
    int m = pf->fx_m;
    uint32_t r = (pf->dry_w - (uint32_t)FM1ANX_BLOCK) & DRY_MASK;
    /* The previous block stays read-only until worker join. Normally
     * contiguous, including short gate splits. Handle a realigned grid. */
    const float *il = pf->dry_l + r, *ir = pf->dry_r + r;
    float wrap_l[FM1ANX_BLOCK], wrap_r[FM1ANX_BLOCK];
    if (r + (uint32_t)m > DRY_MASK + 1u) {
        for (int i = 0; i < m; ++i) {
            wrap_l[i] = pf->dry_l[(r + (uint32_t)i) & DRY_MASK];
            wrap_r[i] = pf->dry_r[(r + (uint32_t)i) & DRY_MASK];
        }
        il = wrap_l; ir = wrap_r;
    }
    float pk = 0.f;
    for (int i = 0; i < m; i++) {
        float l = fabsf(il[i]), rpk = fabsf(ir[i]);
        if (l > pf->fx_in_peak) pf->fx_in_peak = l;
        if (rpk > pf->fx_in_peak) pf->fx_in_peak = rpk;
        float a = l + rpk;
        if (a > pk) pk = a;
    }
    /* nothing in, nothing left in the effects for a second (longer than the longest delay): they rest. The first
     * sound wakes them; their lines keep the faded tail */
    if (pk < 1e-6f && pf->fx_quiet >= (uint32_t)pf->sr) {
        memset(pf->wet_l, 0, sizeof(float) * (size_t)m); memset(pf->wet_r, 0, sizeof(float) * (size_t)m);
        return;
    }
    fm1anx_fx_process_stereo(pf->fx, il, ir, pf->wet_l, pf->wet_r, m);
    float po = 0.f;
    for (int i = 0; i < m; i++) {
        float l = fabsf(pf->wet_l[i]), rp = fabsf(pf->wet_r[i]);
        if (l > pf->fx_out_peak) pf->fx_out_peak = l;
        if (rp > pf->fx_out_peak) pf->fx_out_peak = rp;
        if (l + rp > po) po = l + rp;
    }
    if (pk < 1e-6f && po < 3e-5f) pf->fx_quiet += (uint32_t)m; else pf->fx_quiet = 0;
}

#ifndef FM1ANX_DAC
#define FM1ANX_DAC 1
#endif
#if FM1ANX_DAC
/* The AN1x output stage on the final mix, in signal order:
 *  1. DAC, 18 bits (as the CS1x and MU-series of the time): each sample rounded to 2^17 steps a side and held at
 *     digital full scale. The quantisation sits ~108 dB down; it is heard only in the last bits of fades and tails.
 *  2. Two uPC4570 dual op-amps, two stages a channel: the reconstruction pole (fitted at 44.1 kHz) and the
 *     second-order low-pass (21.2 kHz, Q 0.3) behind it.
 *  3. NJM4556 line / headphone driver: a unity buffer with the AC coupling (6 Hz high-pass) and the analogue hiss
 *     floor (~ -93 dB). With the DAC holding full scale it never nears its rails, so it adds no shaping. */
#define DAC18 131072.f                                 /* 2^17: steps a side */
static inline float dac18(float x)
{
    float v = x * DAC18;
    v = v > DAC18 - 1.f ? DAC18 - 1.f : v < -DAC18 ? -DAC18 : v;
    return (float)(int32_t)(v + (v >= 0.f ? 0.5f : -0.5f)) * (1.f / DAC18);
}
static void dac_out(fm1anx_perf_t *pf, float *outl, float *outr, int m)
{
    /* both channels in one pass, the state in registers; one random step gives both channels' hiss (16 bits each) */
    const float k = pf->dac.k, b0 = pf->dac.b0, a1 = pf->dac.a1, a2 = pf->dac.a2, hp = pf->dac.hp;
    uint32_t r = pf->dac.rng;
    float lpl = pf->dac.lp[0], lpr = pf->dac.lp[1];
    float l0 = pf->dac.z[0][0], l1 = pf->dac.z[0][1], l2 = pf->dac.z[0][2], l3 = pf->dac.z[0][3];
    float r0 = pf->dac.z[1][0], r1 = pf->dac.z[1][1], r2 = pf->dac.z[1][2], r3 = pf->dac.z[1][3];
    float dl0 = pf->dac.dc[0][0], dl1 = pf->dac.dc[0][1], dr0 = pf->dac.dc[1][0], dr1 = pf->dac.dc[1][1];
    for (int i = 0; i < m; i++) {
        r = r * 1664525u + 1013904223u;
        float hl = (float)(int16_t)(r >> 16) * (2.2e-5f / 32768.f), hr = (float)(int16_t)(r >> 8) * (2.2e-5f / 32768.f);
        lpl += (dac18(outl[i]) - lpl) * k; lpr += (dac18(outr[i]) - lpr) * k;
        float yl = b0 * (lpl + 2.f * l0 + l1) - a1 * l2 - a2 * l3;
        float yr = b0 * (lpr + 2.f * r0 + r1) - a1 * r2 - a2 * r3;
        l1 = l0; l0 = lpl; l3 = l2; l2 = yl;
        r1 = r0; r0 = lpr; r3 = r2; r2 = yr;
        float hpl = yl - dl0 + hp * dl1, hpr = yr - dr0 + hp * dr1;
        dl0 = yl; dl1 = hpl; dr0 = yr; dr1 = hpr;
        outl[i] = hpl + hl; outr[i] = hpr + hr;
    }
#define DN(x) ((x) > -1e-20f && (x) < 1e-20f ? 0.f : (x))
    pf->dac.lp[0] = lpl; pf->dac.lp[1] = lpr;
    pf->dac.z[0][0] = DN(l0); pf->dac.z[0][1] = DN(l1); pf->dac.z[0][2] = DN(l2); pf->dac.z[0][3] = DN(l3);
    pf->dac.z[1][0] = DN(r0); pf->dac.z[1][1] = DN(r1); pf->dac.z[1][2] = DN(r2); pf->dac.z[1][3] = DN(r3);
    pf->dac.dc[0][0] = dl0; pf->dac.dc[0][1] = DN(dl1); pf->dac.dc[1][0] = dr0; pf->dac.dc[1][1] = DN(dr1);
#undef DN
    pf->dac.rng = r;
}
#endif

fm1anx_meters_t fm1anx_read_meters(fm1anx_perf_t *pf)
{
    fm1anx_engine_t *e = pf->e;
    fm1anx_meters_t m = {0};
    for (int i = 0; i < e->nvoices; i++) {
        fm1anx_voice_t *v = &e->voice[i];
        if (v->aeg.stage) m.voices++;
        for (int j = 0; j < 3; j++) {
            if (v->probe[j] > m.peak[j]) m.peak[j] = v->probe[j];
            v->probe[j] = 0.f;
        }
    }
    m.peak[3] = pf->fx_in_peak; m.peak[4] = pf->fx_out_peak;
    pf->fx_in_peak = pf->fx_out_peak = 0.f;
    m.cap = e->cap; m.fallback = e->worker_fallback;
    e->worker_fallback = 0;
    return m;
}

/* measured demo fit for the two independently addressed Dual parts (the VCA loop and MASTER unchanged): one level for
 * the dry bus, with or without the effects */
static float dual_trim(const fm1anx_perf_t *pf)
{
    int mode = pf->e->layer_mode;
    return pf->independent_rx && (mode == FM1ANX_LAYER_DUAL || mode == FM1ANX_LAYER_DUAL_UNISON) ? 0.5f : 1.f;
}

void fm1anx_perf_mix(fm1anx_perf_t *pf, float *outl, float *outr, int n)
{
    while (n > 0) {
        int m = fm1anx_control_span(pf->e->frame, n);
        if (pf->e->frame % FM1ANX_BLOCK == 0) pf->fe_read = pf->fe_pos;
        if (pf->p) {
            /* Dispatch at the current sample. Split only at an event,
             * carrying fractional samples forward across steps. */
            for (int i = 0; i < pf->nact; ) {
                if (pf->act[i].left <= 0.0) {
                    layer_note(pf->e, pf->act[i].layer, pf->act[i].note, 0);
                    pf->act[i] = pf->act[--pf->nact];
                } else i++;
            }
            int playing = pf->running && !pf->paused;
            double bpm = cur_bpm(pf);
            if (playing && pf->step_left <= 0.0) {
                /* A queued pattern may change the subdivision on its first step. */
                if (pf->arp_seq && pf->pend_pat && pf->seq_pos > 0 && pf->seq_pos % pf->seq_len == 0) {
                    apply_pattern(pf, pf->pend_pat); pf->pend_pat = 0; pf->seq_pos = 0;
                }
                double len = step_units(pf, pf->step);
                do_step(pf, len);
                pf->step++;
                pf->step_left += len;
            }
            double next = playing ? pf->step_left : m * bpm;
            for (int i = 0; i < pf->nact; i++)
                if (pf->act[i].left < next) next = pf->act[i].left;
            /* Split at the first audio frame of the next event or EG turn. */
            double rate = fe_rate(pf, bpm);
            if (rate > 0.0 && pf->fe_dir * (fe_limit(pf) - pf->fe_time) < m * rate) {
                double edge = pf->fe_dir * (fe_limit(pf) - pf->fe_time) / rate;
                if (edge * bpm < next) next = edge * bpm;
            }
            if (next < m * bpm) {
                next /= bpm;
                int whole = (int)next;
                m = whole + (next > whole);
                if (m < 1) m = 1;
            }
            double elapsed = m * bpm;
            if (playing) pf->step_left -= elapsed;
            for (int i = 0; i < pf->nact; i++) pf->act[i].left -= elapsed;
            modulate(pf);
            free_eg_advance(pf, m * rate);
            if (!pf->paused) {
                pf->beat_units += elapsed;
                double beat = 60.0 * pf->sr;
                while (pf->beat_units >= beat) pf->beat_units -= beat;
                pf->beat_ph = (float)(pf->beat_units / beat);
            }
            if (pf->fx) {                                /* the effects, a block behind, beside the voices */
                fm1anx_fx_set_var_drywet(pf->fx, pf->e->s.v[AN1X_S_VAR_DRYWET]);
                {   /* their cost in voices (measured on TekkLine): chain 0.3, variation 0.5, delay 0.3, reverb 1.6 */
                    const fm1anx_fx_settings_t *fs = &pf->fx->s;
                    pf->e->fx_load = 0.3f + (fs->var_wet > 0.f ? 0.5f : 0.f) + (fs->dly_return > 0.f ? 0.3f : 0.f)
                                   + (fs->rev_return > 0.f ? (pf->fx->rev_div == 4 ? fm1anx_rev_load * 0.5f : fm1anx_rev_load) : 0.f);
                }
                fm1anx_fx_set_tempo(pf->fx, (float)bpm);
                pf->fx_m = m;
                fm1anx_set_post(pf->e, fx_post, pf);
                fm1anx_render_stereo(pf->e, outl, outr, m);
                fm1anx_set_post(pf->e, 0, 0);
                float trim = dual_trim(pf);
                for (int i = 0; i < m; i++) {
                    trace_pair(PRE_TRIM, outl[i], outr[i]);
                    pf->dry_l[(pf->dry_w + (uint32_t)i) & DRY_MASK] = outl[i] * trim;
                    pf->dry_r[(pf->dry_w + (uint32_t)i) & DRY_MASK] = outr[i] * trim;
                    outl[i] = pf->wet_l[i]; outr[i] = pf->wet_r[i];
                }
                pf->dry_w += (uint32_t)m;
            } else {                                     /* no effects: the same level as the dry bus into them */
                fm1anx_render_stereo(pf->e, outl, outr, m);
                float trim = dual_trim(pf);
                if (trim != 1.f) for (int i = 0; i < m; i++) { outl[i] *= trim; outr[i] *= trim; }
            }
        } else { memset(outl, 0, sizeof(float) * (size_t)m); memset(outr, 0, sizeof(float) * (size_t)m); }
        pf->t_now += (double)m / pf->sr;
        outl += m; outr += m; n -= m;
    }
}

void fm1anx_perf_dac(fm1anx_perf_t *pf, float *l, float *r, int n)
{
#if FM1ANX_DAC
    dac_out(pf, l, r, n);
#else
    (void)pf; (void)l; (void)r; (void)n;
#endif
}

/* Standalone renders have unity master. The device applies its own gain
 * between the digital mix and this same final output stage. */
void fm1anx_perf_process(fm1anx_perf_t *pf, float *l, float *r, int n)
{
    fm1anx_perf_mix(pf, l, r, n);
    fm1anx_perf_dac(pf, l, r, n);
}

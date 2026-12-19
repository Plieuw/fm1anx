/* fm1anx: menu model, 8 settings per page (AN1x knob layout), two halves on the FM-1's 4 pots.
 * Offsets and ranges from the AN1x Data List (docs/VOICE_FORMAT.md, docs/PERFORMANCE.md, docs/FX.md).
 * plieuwski */
#include "fm1anx_ui.h"
#include "fm1anx_perf.h"
#include <stdio.h>
#include <string.h>

enum { AR_NONE, AR_SCENE, AR_COMMON, AR_SEQ };
enum { FM_NUM, FM_LIST, FM_NOTE, FM_MXSRC, FM_MXPAR, FM_CMXPAR, FM_FEPAR, FM_TEMPO, FM_VELPCT, FM_FELEN, FM_FESW };

typedef struct {
    const char *name;
    uint8_t area, off, fmt, w2;     /* w2: 2-byte value (MSB, LSB 7 bits each) */
    int16_t lo, hi, disp;           /* stored range, display = stored + disp */
    const char *const *list;        /* FM_LIST: names, indexed by stored - lo */
} prm_t;

typedef struct { uint8_t btn; const char *name; prm_t p[8]; } page_t;

/* --- value lists ---------------------------------------------------------------------- */
static const char *const L_ONOFF[]   = { "off", "on" };
static const char *const L_POLY[]    = { "poly", "mono", "legato" };
static const char *const L_PEGSW[]   = { "VCO1", "VCO2", "both" };
static const char *const L_PORTM[]   = { "full/norm", "fingr/sus" };
static const char *const L_LRST[]    = { "off", "key-on" };
static const char *const L_LFO1[]    = { "sine", "sine up", "sine up2", "sin180up", "sin180up2",
                                         "tri", "tri up", "tri up2", "tri180up", "tri180up2",
                                         "squ", "squ up", "squ180up", "saw down", "saw dn up",
                                         "saw up", "saw up up", "s/h", "s/h up", "s/h2", "s/h2 up" };
static const char *const L_ALG[]     = { "only FM", "Sync+FMbth", "Sync+FMmst", "Sync+FMslv" };
static const char *const L_SRC5[]    = { "fixed", "PEG", "FEG", "LFO1", "LFO2" };
static const char *const L_MODSW[]   = { "master", "slave", "both" };
static const char *const L_FMSRC2[]  = { "VCO2", "VCO1", "VCO1-sub", "PEG", "FEG", "LFO1", "LFO2" };
static const char *const L_WAVE[]    = { "saw", "pulse", "saw2", "mix", "innr1", "innr2", "innr3" };
static const char *const L_PWMSRC[]  = { "fixed", "PEG", "FEG", "LFO1", "LFO2", "LFO2p", "LFO2f", "VCO1s" };
static const char *const L_VCF[]     = { "LPF24", "LPF18", "LPF12", "BPF", "HPF12", "BEF" };
static const char *const L_VAR[]     = { "Chorus1", "Chorus2", "Flanger", "Symphonic", "Phaser", "AutoPan",
                                         "RotarySp", "PitchChng", "AuralExc", "Compress", "Wah", "Dist",
                                         "OverDrive", "AmpSim" };
static const char *const L_CONN[]    = { "serial", "parallel" };
static const char *const L_DLY[]     = { "Dly LCR", "Dly LR", "Echo", "Cross Dly", "Tempo Dly",
                                         "EarlyRef1", "EarlyRef2", "Gate Rev", "Rev Gate" };
static const char *const L_REV[]     = { "Hall1", "Hall2", "Hall3", "Room1", "Room2", "Stage1", "Stage2",
                                         "Plate", "WhiteRoom", "Tunnel", "Canyon", "Basement" };
static const char *const L_SCSEL[]   = { "scene1", "scene2", "control" };
static const char *const L_LAYER[]   = { "single", "unison", "dual", "dual uni", "split", "split uni" };
static const char *const L_LPAN[]    = { "off", "alternate", "random" };
static const char *const L_ARPSEQ[]  = { "arpeggio", "step SEQ" };
static const char *const L_ARPT[]    = { "Up Oct1", "Up Oct2", "Up Oct4", "Down Oct1", "Down Oct2", "Down Oct4",
                                         "UpDwnA1", "UpDwnA2", "UpDwnA4", "UpDwnB1", "UpDwnB2", "UpDwnB4",
                                         "Random1", "Random2", "Random4", "Techno-A", "Techno-B", "Techno-C",
                                         "Techno-D", "DAHouse", "SyncopaA", "SyncopaB", "SyncoEcho",
                                         "TekkEchoA", "TekkEchoB", "PulseLine", "BassLineA", "BassLineB",
                                         "BassLineC", "BassLineD" };
static const char *const L_SUBDIV[]  = { "3/8", "1/4", "3/16", "1/6", "1/8", "3/32", "1/12", "1/16", "1/24", "1/32" };
static const char *const L_KBD[]     = { "mode 1", "mode 2", "mode 3", "mode 4" };
static const char *const L_HOLD[]    = { "off", "on/mode1", "mode2" };
static const char *const L_SCSW[]    = { "scene1", "scene2", "both" };
static const char *const L_FETRIG[]  = { "free", "kbd&midi", "all" };
static const char *const L_FELOOP[]  = { "off", "fwd", "fwd-half", "alt", "alt-half" };
static const char *const L_FESW[]    = { "off", "scene1", "scene2", "both" };
static const char *const L_SEQLOOP[] = { "fwd", "back", "alt A", "alt B" };

/* --- descriptors ---------------------------------------------------------------------- */
#define NONE                        { 0, AR_NONE, 0, FM_NUM, 0, 0, 0, 0, 0 }
#define S(n, o, lo, hi, d)          { n, AR_SCENE, o, FM_NUM, 0, lo, hi, d, 0 }
#define S2(n, o, lo, hi, d)         { n, AR_SCENE, o, FM_NUM, 1, lo, hi, d, 0 }
#define SL(n, o, lo, l)             { n, AR_SCENE, o, FM_LIST, 0, lo, lo + (int)(sizeof l / sizeof *l) - 1, 0, l }
#define C(n, o, lo, hi, d)          { n, AR_COMMON, o, FM_NUM, 0, lo, hi, d, 0 }
#define C2(n, o, lo, hi, d)         { n, AR_COMMON, o, FM_NUM, 1, lo, hi, d, 0 }
#define CL(n, o, lo, l)             { n, AR_COMMON, o, FM_LIST, 0, lo, lo + (int)(sizeof l / sizeof *l) - 1, 0, l }
#define CF(n, o, f, w, lo, hi)      { n, AR_COMMON, o, f, w, lo, hi, 0, 0 }
#define Q(n, o, lo, hi, d)          { n, AR_SEQ, o, FM_NUM, 0, lo, hi, d, 0 }
#define QL(n, o, lo, l)             { n, AR_SEQ, o, FM_LIST, 0, lo, lo + (int)(sizeof l / sizeof *l) - 1, 0, l }

#define VCO(b) SL("Wave", b + 0, 0, L_WAVE), S("Pitch", b + 1, 0, 127, -64), S("Fine", b + 2, 14, 114, -64), \
               S("Edge", b + 3, 0, 127, 0), S("PW", b + 4, 0, 127, 0), S("PWM Depth", b + 5, 0, 127, -64), \
               SL("PWM Src", b + 6, 0, L_PWMSRC), S2("Pmod Dpth", b + 7, 1, 255, -128)

#define MXS(k) { "Source", AR_SCENE, AN1X_S_MATRIX + 3 * (k), FM_MXSRC, 0, 0, 114, 0, 0 }, \
               { "Param", AR_SCENE, AN1X_S_MATRIX + 3 * (k) + 1, FM_MXPAR, 0, 0, 45, 0, 0 }, \
               S("Depth", AN1X_S_MATRIX + 3 * (k) + 2, 0, 127, -64)
#define MXPAGE(a, nm) { FM1ANX_BTN_MTX, nm, { MXS(a), NONE, MXS(a + 1), NONE } }
#define CMX(k) CF("Source", 0x14 + 3 * (k), FM_MXSRC, 0, 0, 114), CF("Param", 0x15 + 3 * (k), FM_CMXPAR, 0, 0, 5), \
               C("Depth", 0x16 + 3 * (k), 0, 127, -64)
#define FET(t) CF("Param", 0x60 + 2 * (t), FM_FEPAR, 0, 0, 56), CF("Scene Sw", 0x61 + 2 * (t), FM_FESW, 0, 0, 3)

static const page_t k_pages[] = {
    /* FX */
    { FM1ANX_BTN_FX, "VARIATION", { CL("Type", 0x1A, 0, L_VAR), S("Dry:Wet", AN1X_S_VAR_DRYWET, 1, 127, 0),
        C2("Param 1", 0x1C, 0, 255, 0), C2("Param 2", 0x1E, 0, 255, 0), C2("Param 3", 0x20, 0, 255, 0),
        C2("Param 4", 0x22, 0, 255, 0), C2("Param 5", 0x24, 0, 255, 0), C2("Param 6", 0x26, 0, 255, 0) } },
    { FM1ANX_BTN_FX, "EQ", { C("Low Freq", 0x28, 0, 127, 0), C("Low Gain", 0x29, 52, 76, -64),
        C("Mid Freq", 0x2A, 0, 127, 0), C("Mid Gain", 0x2B, 52, 76, -64), C("Mid Q", 0x2C, 1, 120, 0),
        C("High Freq", 0x2D, 0, 127, 0), C("High Gain", 0x2E, 52, 76, -64), CL("Dly>Rev", 0x2F, 0, L_CONN) } },
    { FM1ANX_BTN_FX, "DELAY", { CL("Type", 0x30, 0, L_DLY), C("Return", 0x31, 0, 127, 0),
        C2("Param 1", 0x32, 0, 16383, 0), C2("Param 2", 0x34, 0, 16383, 0), C2("Param 3", 0x36, 0, 16383, 0),
        C2("Param 4", 0x38, 0, 16383, 0), C2("Param 5", 0x3A, 0, 16383, 0), C2("Param 6", 0x3C, 0, 16383, 0) } },
    { FM1ANX_BTN_FX, "REVERB", { CL("Type", 0x40, 0, L_REV), C("Return", 0x41, 0, 127, 0),
        C2("Time", 0x42, 0, 69, 0), C2("High Damp", 0x44, 0, 127, 0), C2("Diffusion", 0x46, 0, 127, 0),
        C2("Init Dly", 0x48, 0, 1000, 0), C2("Er:Rev", 0x4A, 1, 127, -64), C2("LPF", 0x4E, 34, 60, 0) } },
    { FM1ANX_BTN_FX, "DLY/REV 2", { C2("Dly Prm 7", 0x3E, 0, 16383, 0), C2("Rev HPF", 0x4C, 0, 52, 0),
        NONE, NONE, NONE, NONE, NONE, NONE } },
    /* OSC */
    { FM1ANX_BTN_OSC, "VCO1", { VCO(AN1X_S_VCO1) } },
    { FM1ANX_BTN_OSC, "VCO2", { VCO(AN1X_S_VCO2) } },
    { FM1ANX_BTN_OSC, "SYNC/FM", { SL("Algorithm", AN1X_S_ALGORITHM, 0, L_ALG), S("Sync Pitch", AN1X_S_SYNC_PITCH, 0, 127, -64),
        S("Sync Depth", AN1X_S_SYNC_DEPTH, 0, 127, -64), SL("Sync Src", AN1X_S_SYNC_SRC, 0, L_SRC5),
        SL("Pmod Sw", AN1X_S_SYNC_MODSW, 1, L_MODSW), S("FM Depth", AN1X_S_FM_DEPTH, 0, 127, -64),
        SL("FM Src 1", AN1X_S_FM_SRC1, 0, L_SRC5), SL("FM Src 2", AN1X_S_FM_SRC2, 0, L_FMSRC2) } },
    { FM1ANX_BTN_OSC, "MIXER", { S("VCO1 Lvl", AN1X_S_VCO1_LEVEL, 0, 127, 0), S("VCO2 Lvl", AN1X_S_VCO2_LEVEL, 0, 127, 0),
        S("Ring Mod", AN1X_S_RING, 0, 127, 0), S("Noise", AN1X_S_NOISE, 0, 127, 0),
        S("Feedback", AN1X_S_VCA_FEEDBACK, 0, 127, 0), NONE, NONE, NONE } },
    /* VCF / EG / VCA */
    { FM1ANX_BTN_VCF, "VCF", { SL("Type", AN1X_S_VCF_TYPE, 0, L_VCF), S("Cutoff", AN1X_S_VCF_CUTOFF, 0, 127, 0),
        S("Resonance", AN1X_S_RESONANCE, 13, 127, -25), S("HPF", AN1X_S_HPF_CUTOFF, 0, 127, 0),
        S2("FEG Depth", AN1X_S_FEG_DEPTH, 0, 255, -128), S("FEG Vel", AN1X_S_FEG_VEL, 0, 127, -64),
        S("Key Track", AN1X_S_VCF_KEYTRK, 32, 127, -64), S("Mod Depth", AN1X_S_VCF_MOD, 0, 127, -64) } },
    { FM1ANX_BTN_VCF, "EG", { S("FEG Atk", AN1X_S_FEG_A, 0, 127, 0), S("FEG Dcy", AN1X_S_FEG_A + 1, 0, 127, 0),
        S("FEG Sus", AN1X_S_FEG_A + 2, 0, 127, 0), S("FEG Rel", AN1X_S_FEG_A + 3, 0, 127, 0),
        S("AEG Atk", AN1X_S_AEG_A, 0, 127, 0), S("AEG Dcy", AN1X_S_AEG_A + 1, 0, 127, 0),
        S("AEG Sus", AN1X_S_AEG_A + 2, 0, 127, 0), S("AEG Rel", AN1X_S_AEG_A + 3, 0, 127, 0) } },
    { FM1ANX_BTN_VCF, "VCA", { S("Volume", AN1X_S_VCA_VOLUME, 0, 127, 0), S("AEG Vel", AN1X_S_AEG_VEL, 0, 127, -64),
        S("Mod Depth", AN1X_S_VCA_MOD, 0, 127, -64), S("Feedback", AN1X_S_VCA_FEEDBACK, 0, 127, 0),
        NONE, NONE, NONE, NONE } },
    /* MOD */
    { FM1ANX_BTN_MOD, "LFO", { SL("LFO1 Wave", AN1X_S_LFO1_WAVE, 0, L_LFO1), S2("LFO1 Speed", AN1X_S_LFO1_SPEED, 0, 255, 1),
        S("LFO1 Delay", AN1X_S_LFO1_DELAY, 0, 127, 0), SL("LFO Reset", AN1X_S_LFO_RESET, 0, L_LRST),
        S2("LFO2 Speed", AN1X_S_LFO2_SPEED, 0, 255, 1), NONE, NONE, NONE } },
    { FM1ANX_BTN_MOD, "PEG/PITCH", { S("PEG Decay", AN1X_S_PEG_DECAY, 0, 127, -64), S("PEG Depth", AN1X_S_PEG_DEPTH, 0, 127, -64),
        SL("PEG Sw", AN1X_S_PEG_SW, 1, L_PEGSW), SL("Poly Mode", AN1X_S_VOICE_MODE, 0, L_POLY),
        S("PB Up", AN1X_S_PB_UP, 40, 88, -64), S("PB Down", AN1X_S_PB_DOWN, 40, 88, -64),
        SL("Porta Mode", AN1X_S_PORT_MODE, 0, L_PORTM), S("Porta Time", AN1X_S_PORT_TIME, 0, 127, 0) } },
    /* MTX: matrix (2 slots per page), common matrix, Free EG */
    MXPAGE(0, "MTX 1-2"), MXPAGE(2, "MTX 3-4"), MXPAGE(4, "MTX 5-6"), MXPAGE(6, "MTX 7-8"),
    MXPAGE(8, "MTX 9-10"), MXPAGE(10, "MTX 11-12"), MXPAGE(12, "MTX 13-14"), MXPAGE(14, "MTX 15-16"),
    { FM1ANX_BTN_MTX, "COMMON MTX", { CMX(0), NONE, CMX(1), NONE } },
    { FM1ANX_BTN_MTX, "FREE EG", { CL("Trigger", 0x5C, 0, L_FETRIG), CL("Loop", 0x5D, 0, L_FELOOP),
        CF("Length", 0x5E, FM_FELEN, 0, 2, 96), C("Key Track", 0x5F, 0, 127, -64), NONE, NONE, NONE, NONE } },
    { FM1ANX_BTN_MTX, "FE TRACKS", { FET(0), FET(1), FET(2), FET(3) } },
    /* UTL */
    { FM1ANX_BTN_UTL, "LAYER", { CL("Scene Sel", 0x0B, 1, L_SCSEL), CL("Layer", 0x0C, 0, L_LAYER),
        CL("Layer Pan", 0x0D, 0, L_LPAN), C("Separation", 0x0E, 0, 32, 0), C("Uni Detune", 0x0F, 0, 32, 0),
        CF("Split", 0x12, FM_NOTE, 0, 0, 127), CL("Porta Sw", 0x13, 0, L_ONOFF), C("Category", 0x0A, 0, 31, 0) } },
    /* ARP / SEQ settings */
    { FM1ANX_BTN_ARP, "ARP", { CL("Arp/Seq", 0x50, 0, L_ONOFF), CL("Mode", 0x51, 0, L_ARPSEQ),
        CL("Arp Type", 0x52, 0, L_ARPT), CL("Subdivide", 0x56, 0, L_SUBDIV), CL("Kbd Mode", 0x53, 0, L_KBD),
        CL("Hold", 0x54, 0, L_HOLD), CL("Scene Sw", 0x55, 1, L_SCSW), C("Swing", 0x57, 50, 83, 0) } },
    { FM1ANX_BTN_ARP, "PLAY EF/SEQ", { CF("Velocity", 0x58, FM_VELPCT, 1, 0, 200), C2("Gate", 0x5A, 1, 200, 0),
        CF("Tempo", 0x10, FM_TEMPO, 1, 39, 240), NONE,
        QL("Seq Base", 0, 0, L_SUBDIV), Q("Seq Length", 1, 1, 16, 0), QL("Seq Loop", 2, 0, L_SEQLOOP),
        Q("Seq CC", 3, 0, 96, 0) } },
};
#define NPAGES ((int)(sizeof k_pages / sizeof *k_pages))

/* --- helpers -------------------------------------------------------------------------- */
static int page_index(int btn, int page)
{
    for (int i = 0, n = 0; i < NPAGES; i++)
        if (k_pages[i].btn == btn) { if (n == page) return i; n++; }
    return -1;
}

int fm1anx_ui_page_count(int btn)
{
    int n = 0;
    for (int i = 0; i < NPAGES; i++) n += k_pages[i].btn == btn;
    return n;
}

const char *fm1anx_ui_page_name(int btn, int page)
{
    int i = page_index(btn, page);
    return i < 0 ? "" : k_pages[i].name;
}

static const prm_t *slot_prm(const fm1anx_ui_t *ui, int slot)
{
    int i = page_index(ui->btn, ui->page);
    if (i < 0 || slot < 0 || slot > 7 || k_pages[i].p[slot].area == AR_NONE) return 0;
    return &k_pages[i].p[slot];
}

static uint8_t *loc(an1x_voice_t *v, const prm_t *p, int scene)
{
    switch (p->area) {
    case AR_SCENE:  return v->scene[scene] + p->off;
    case AR_COMMON: return v->common + p->off;
    case AR_SEQ:    return v->seq + p->off;
    default:        return 0;
    }
}

static int read_raw(const an1x_voice_t *v, const prm_t *p, int scene)
{
    const uint8_t *b = loc((an1x_voice_t *)v, p, scene);
    if (p->fmt == FM_FESW) return b[0] & 3;            /* scene switch in the low 2 bits; upper bits kept */
    return p->w2 ? (b[0] << 7) | b[1] : b[0];
}

static void write_raw(an1x_voice_t *v, const prm_t *p, int scene, int x)
{
    uint8_t *b = loc(v, p, scene);
    if (p->fmt == FM_FESW) { b[0] = (uint8_t)((b[0] & ~3) | (x & 3)); return; }
    if (p->w2) { b[0] = (uint8_t)((x >> 7) & 127); b[1] = (uint8_t)(x & 127); }
    else b[0] = (uint8_t)x;
}

static int edit_scene(const fm1anx_ui_t *ui) { return ui->target == FM1ANX_EDIT_S2 ? 1 : 0; }

static void unarm(fm1anx_ui_t *ui) { memset(ui->armed, 0, sizeof ui->armed); }

/* --- state ---------------------------------------------------------------------------- */
void fm1anx_ui_init(fm1anx_ui_t *ui, an1x_voice_t *v)
{
    memset(ui, 0, sizeof *ui);
    ui->v = v; ui->btn = FM1ANX_BTN_OSC; ui->target = FM1ANX_EDIT_S1;
    for (int k = 0; k < 4; k++) ui->last_pot[k] = -1.f;
}

void fm1anx_ui_set_voice(fm1anx_ui_t *ui, an1x_voice_t *v) { ui->v = v; unarm(ui); }

void fm1anx_ui_button(fm1anx_ui_t *ui, int btn)
{
    if (btn < 0 || btn >= FM1ANX_BTN_COUNT || fm1anx_ui_page_count(btn) == 0) return;
    if (btn == ui->btn) ui->page = (ui->page + 1) % fm1anx_ui_page_count(btn);
    else { ui->btn = btn; ui->page = 0; }
    ui->half = 0;
    unarm(ui);
}

void fm1anx_ui_select(fm1anx_ui_t *ui, int dir)
{
    int n = fm1anx_ui_page_count(ui->btn);
    int pos = ui->page * 2 + ui->half + (dir < 0 ? -1 : 1);
    pos = ((pos % (2 * n)) + 2 * n) % (2 * n);
    ui->page = pos / 2; ui->half = pos & 1;
    unarm(ui);
}

void fm1anx_ui_set_target(fm1anx_ui_t *ui, int target)
{
    if (target >= FM1ANX_EDIT_S1 && target <= FM1ANX_EDIT_BOTH) { ui->target = target; unarm(ui); }
}

int fm1anx_ui_slot_used(const fm1anx_ui_t *ui, int slot) { return slot_prm(ui, slot) != 0; }

int fm1anx_ui_get(const fm1anx_ui_t *ui, int slot)
{
    const prm_t *p = slot_prm(ui, slot);
    return p && ui->v ? read_raw(ui->v, p, edit_scene(ui)) : 0;
}

int fm1anx_ui_set(fm1anx_ui_t *ui, int slot, int raw)
{
    const prm_t *p = slot_prm(ui, slot);
    if (!p || !ui->v) return 0;
    if (raw < p->lo) raw = p->lo;
    if (raw > p->hi) raw = p->hi;
    int flags = 0;
    if (p->area == AR_SCENE) {
        for (int sc = 0; sc < 2; sc++) {
            if (!(ui->target & (1 << sc))) continue;
            if (read_raw(ui->v, p, sc) != raw) { write_raw(ui->v, p, sc, raw); flags |= FM1ANX_UI_CHANGED; }
        }
        if (flags && p->off >= AN1X_S_MATRIX) flags |= FM1ANX_UI_REFRESH;   /* matrix is decoded by perf */
    } else if (read_raw(ui->v, p, 0) != raw) {
        write_raw(ui->v, p, 0, raw);
        flags = FM1ANX_UI_CHANGED | FM1ANX_UI_REFRESH;
    }
    return flags;
}

float fm1anx_ui_pickup_pos(const fm1anx_ui_t *ui, int k)
{
    const prm_t *p = slot_prm(ui, ui->half * 4 + k);
    if (!p || p->hi == p->lo) return 0.f;
    return (float)(fm1anx_ui_get(ui, ui->half * 4 + k) - p->lo) / (float)(p->hi - p->lo);
}

int fm1anx_ui_pot(fm1anx_ui_t *ui, int k, float pos)
{
    if (k < 0 || k > 3) return 0;
    if (pos < 0.f) pos = 0.f;
    if (pos > 1.f) pos = 1.f;
    int slot = ui->half * 4 + k;
    const prm_t *p = slot_prm(ui, slot);
    float prev = ui->last_pot[k];
    ui->last_pot[k] = pos;
    if (!p) return 0;
    if (!ui->armed[k]) {                           /* pickup: take over once the pot reaches or crosses the value */
        float t = fm1anx_ui_pickup_pos(ui, k);
        float tol = 0.5f / (float)(p->hi - p->lo + 1) + 0.01f;
        int crossed = prev >= 0.f && ((prev - t) * (pos - t) <= 0.f);
        if (!(crossed || (pos > t - tol && pos < t + tol))) return 0;
        ui->armed[k] = 1;
    }
    int raw = p->lo + (int)(pos * (float)(p->hi - p->lo) + 0.5f);
    return fm1anx_ui_set(ui, slot, raw);
}

/* --- display -------------------------------------------------------------------------- */
static const char *const k_btn_name[FM1ANX_BTN_COUNT] = { "FX", "OSC", "VCF", "MOD", "MTX", "UTL", "ARP" };

void fm1anx_ui_title(const fm1anx_ui_t *ui, char *out, int n)
{
    static const char *const tgt[4] = { "", "S1", "S2", "S1+2" };
    snprintf(out, (size_t)n, "%s %s  %c %d/%d  %s", k_btn_name[ui->btn], fm1anx_ui_page_name(ui->btn, ui->page),
             ui->half ? 'B' : 'A', ui->page + 1, fm1anx_ui_page_count(ui->btn), tgt[ui->target & 3]);
}

static void note_name(int n, char *out, int len)
{
    static const char *const nm[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    snprintf(out, (size_t)len, "%s%d", nm[n % 12], n / 12 - 2);      /* Yamaha: middle C (60) = C3 */
}

static void src_name(int s, char *out, int len)
{
    static const char *const fixed[] = { "AT", "PB", "KeyTrk", "Velocity", "KeyRnd", "MW", "FV", "FC", "FS",
                                         "RbnX", "RbnZ" };
    if (s == 0) snprintf(out, (size_t)len, "off");
    else if (s <= 95) snprintf(out, (size_t)len, "CC%d", s);
    else if (s <= 106) snprintf(out, (size_t)len, "%s", fixed[s - 96]);
    else snprintf(out, (size_t)len, "Knob%d", s - 106);
}

void fm1anx_ui_label(const fm1anx_ui_t *ui, int slot, char *name, char *val, int n)
{
    const prm_t *p = slot_prm(ui, slot);
    if (!p) { snprintf(name, (size_t)n, "--"); snprintf(val, (size_t)n, " "); return; }
    snprintf(name, (size_t)n, "%s", p->name);
    int raw = fm1anx_ui_get(ui, slot);
    switch (p->fmt) {
    case FM_LIST:
        snprintf(val, (size_t)n, "%s", raw >= p->lo && raw <= p->hi ? p->list[raw - p->lo] : "?");
        break;
    case FM_NOTE:   note_name(raw, val, n); break;
    case FM_FESW:   snprintf(val, (size_t)n, "%s", L_FESW[raw & 3]); break;
    case FM_MXSRC:  src_name(raw, val, n); break;
    case FM_MXPAR:  snprintf(val, (size_t)n, "%s", fm1anx_perf_mx_name(raw)); break;
    case FM_CMXPAR: snprintf(val, (size_t)n, "%s", fm1anx_perf_mx_name(raw ? 46 + raw : 0)); break;
    case FM_FEPAR: {
        int off = fm1anx_perf_fe_offset(raw);
        const char *nm = "off";
        if (off >= 0)                               /* name it after the menu entry for that scene offset */
            for (int i = 0; i < NPAGES && nm[0] == 'o'; i++)
                for (int j = 0; j < 8; j++)
                    if (k_pages[i].p[j].area == AR_SCENE && k_pages[i].p[j].off == off) {
                        nm = k_pages[i].p[j].name; break;
                    }
        snprintf(val, (size_t)n, "%s", nm);
        break;
    }
    case FM_TEMPO:  if (raw <= 39) snprintf(val, (size_t)n, "MIDI"); else snprintf(val, (size_t)n, "%d BPM", raw); break;
    case FM_VELPCT: if (raw == 0) snprintf(val, (size_t)n, "real"); else snprintf(val, (size_t)n, "%d%%", raw); break;
    case FM_FELEN: {
        static const char *const bars[8] = { "1/2 bar", "1 bar", "1.5 bar", "2 bar", "3 bar", "4 bar", "6 bar", "8 bar" };
        if (raw >= 2 && raw <= 9) snprintf(val, (size_t)n, "%s", bars[raw - 2]);
        else if (raw <= 80) snprintf(val, (size_t)n, "%d.%ds", raw / 10, raw % 10);
        else { int t = 80 + (raw - 80) * 5; snprintf(val, (size_t)n, "%d.%ds", t / 10, t % 10); }  /* 8.5..16 s */
        break;
    }
    default:        snprintf(val, (size_t)n, "%d", raw + p->disp); break;
    }
}

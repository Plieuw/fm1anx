/* fm1anx: menu model, 8 settings per page (AN1x knob layout), two halves on the FM-1's 4 pots.
 * Offsets and ranges from the AN1x Data List (docs/VOICE_FORMAT.md, docs/PERFORMANCE.md, docs/FX.md).
 * plieuwski */
#include "fm1anx_ui.h"
#include "fm1anx_perf.h"
#include "fm1anx_fmt.h"
#include "fm1anx_mem.h"
#include "fm1anx_fx.h"

enum { AR_NONE, AR_SCENE, AR_COMMON, AR_SEQ, AR_UI };
enum { FM_NUM, FM_LIST, FM_NOTE, FM_MXSRC, FM_MXPAR, FM_CMXPAR, FM_FEPAR, FM_TEMPO, FM_VELPCT, FM_FELEN, FM_FESW,
       FM_MXSET, FM_MXREF, FM_FESET, FM_FEREF, FM_ARPTYPE, FM_FD, FM_FXP };   /* cursor (Set No / Track No) and the slots it points at */

typedef struct {
    const char *name;
    uint8_t area, off, fmt, w2;     /* w2: 2-byte value (MSB, LSB 7 bits each) */
    int16_t lo, hi, disp;           /* stored range, display = stored + disp */
    const char *const *list;        /* FM_LIST: names, indexed by stored - lo */
} prm_t;

/* list: 0 = the knob parameter groups, 1 = the Edit matrix; grp: the panel colour group (FM1ANX_GRP_*);
 * row: the Edit matrix row (FM1ANX_ROW_*) */
typedef struct { uint8_t btn, list, grp, row; const char *name; prm_t p[8]; } page_t;
enum { LK = 0, LM = 1 };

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
static const char *const L_WAVE[]    = { "saw", "pulse", "saw2", "mix" };
static const char *const L_SYNCWAVE[] = { "saw", "pulse", "innr1", "innr2", "innr3" };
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

/* Ctrl matrix: cursor c (0/1) = "Set No" 1-16 (scene) or C1/C2 (common), then Param, Source, Depth of that set */
#define MXC(c) { "Set No", AR_UI, c, FM_MXSET, 0, 0, 17, 1, 0 }, { "Param", AR_SCENE, 1, FM_MXREF, 0, c, 0, 0, 0 }, \
               { "Source", AR_SCENE, 0, FM_MXREF, 0, c, 0, 0, 0 }, { "Depth", AR_SCENE, 2, FM_MXREF, 0, c, 0, 0, 0 }
/* Knob parameter groups = the AN1x's own 8-knob groups (owner's manual, Knob Parameters).
 * The AN1x Edit matrix (EDIT ROTARY rows) is merged into 8-setting pages where it belongs. */
/* The panel's order and colours (AN1x front panel): knob parameter groups SYNC/FM, PEG/LFO, VCO1, VCO2, VCF,
 * MIXER, VCA (ASSIGN = the QUICK knobs on HOME), each with the knobs' own order; then the Edit matrix rows
 * VOICE SCENE SETUP, VOICE COMMON, VOICE FREE EG, VOICE ARPEGGIO/SEQ, SEQ EDIT/SETUP, left to right. */
static const page_t k_pages[] = {
    /* knob parameter groups */
    { FM1ANX_BTN_OSC, LK, FM1ANX_GRP_SYNC, 0, "SYNC/FM", { SL("Algorithm", AN1X_S_ALGORITHM, 0, L_ALG), S("Sync Pitch", AN1X_S_SYNC_PITCH, 0, 127, -64),
        S("SyncPitDpt", AN1X_S_SYNC_DEPTH, 0, 127, -64), SL("SyncPitSrc", AN1X_S_SYNC_SRC, 0, L_SRC5),
        SL("SyncPmodSw", AN1X_S_SYNC_MODSW, 1, L_MODSW), S("FM Depth", AN1X_S_FM_DEPTH, 0, 127, -64),
        SL("FM Src 1", AN1X_S_FM_SRC1, 0, L_SRC5), SL("FM Src 2", AN1X_S_FM_SRC2, 0, L_FMSRC2) } },
    { FM1ANX_BTN_MOD, LK, FM1ANX_GRP_PEG, 0, "PEG/LFO", { S("PEG Decay", AN1X_S_PEG_DECAY, 0, 127, -64), S("PEG Depth", AN1X_S_PEG_DEPTH, 0, 127, -64),
        SL("PEG Sw", AN1X_S_PEG_SW, 1, L_PEGSW), S("Port Time", AN1X_S_PORT_TIME, 0, 127, 0),
        SL("LFO1 Wave", AN1X_S_LFO1_WAVE, 0, L_LFO1), S2("LFO1 Spd", AN1X_S_LFO1_SPEED, 0, 255, 1),
        S("LFO1 Dly", AN1X_S_LFO1_DELAY, 0, 127, 0), S2("LFO2 Spd", AN1X_S_LFO2_SPEED, 0, 255, 1) } },
    { FM1ANX_BTN_OSC, LK, FM1ANX_GRP_VCO, 0, "VCO1", { VCO(AN1X_S_VCO1) } },
    { FM1ANX_BTN_OSC, LK, FM1ANX_GRP_VCO, 0, "VCO2", { VCO(AN1X_S_VCO2) } },
    { FM1ANX_BTN_VCF, LK, FM1ANX_GRP_VCF, 0, "VCF", { S("Attack", AN1X_S_FEG_A, 0, 127, 0), S("Decay", AN1X_S_FEG_A + 1, 0, 127, 0),
        S("Sustain", AN1X_S_FEG_A + 2, 0, 127, 0), S("Release", AN1X_S_FEG_A + 3, 0, 127, 0),
        S("VCF Cutoff", AN1X_S_VCF_CUTOFF, 0, 127, 0), S("Resonance", AN1X_S_RESONANCE, 13, 127, -25),
        S2("FEG Depth", AN1X_S_FEG_DEPTH, 0, 255, -128), S("Vel Sens", AN1X_S_FEG_VEL, 0, 127, -64) } },
    { FM1ANX_BTN_VCF, LK, FM1ANX_GRP_VCF, 0, "MIXER", { S("VCO1 Level", AN1X_S_VCO1_LEVEL, 0, 127, 0), S("VCO2 Level", AN1X_S_VCO2_LEVEL, 0, 127, 0),
        S("Ring Mod", AN1X_S_RING, 0, 127, 0), S("NoiseLevel", AN1X_S_NOISE, 0, 127, 0),
        S("HPF", AN1X_S_HPF_CUTOFF, 0, 127, 0), SL("VCF Type", AN1X_S_VCF_TYPE, 0, L_VCF),
        S("Fmod Depth", AN1X_S_VCF_MOD, 0, 127, -64), S("Key Track", AN1X_S_VCF_KEYTRK, 32, 127, -64) } },
    { FM1ANX_BTN_VCF, LK, FM1ANX_GRP_VCA, 0, "VCA", { S("Attack", AN1X_S_AEG_A, 0, 127, 0), S("Decay", AN1X_S_AEG_A + 1, 0, 127, 0),
        S("Sustain", AN1X_S_AEG_A + 2, 0, 127, 0), S("Release", AN1X_S_AEG_A + 3, 0, 127, 0),
        S("Feedback", AN1X_S_VCA_FEEDBACK, 0, 127, 0), S("Volume", AN1X_S_VCA_VOLUME, 0, 127, 0),
        S("Amod Depth", AN1X_S_VCA_MOD, 0, 127, -64), S("Vel Sens", AN1X_S_AEG_VEL, 0, 127, -64) } },
    /* Edit matrix: VOICE SCENE SETUP (Mode, Ctrl Matrix, Layer, Unison) */
    { FM1ANX_BTN_MTX, LM, FM1ANX_GRP_MXV, FM1ANX_ROW_SCENE, "SCENE SETUP", { SL("Poly", AN1X_S_VOICE_MODE, 0, L_POLY), SL("Port", AN1X_S_PORT_MODE, 0, L_PORTM),
        SL("LFO Rst", AN1X_S_LFO_RESET, 0, L_LRST), CL("Porta Sw", 0x13, 0, L_ONOFF),
        CL("Layer", 0x0C, 0, L_LAYER), CL("Pan", 0x0D, 0, L_LPAN), C("Separate", 0x0E, 0, 32, 0), C("Detune", 0x0F, 0, 32, 0) } },
    { FM1ANX_BTN_MTX, LM, FM1ANX_GRP_MXV, FM1ANX_ROW_SCENE, "CTRL MATRIX", { MXC(0), MXC(1) } },
    /* VOICE COMMON (Tempo, Split Pnt, Vari EF/EQ, Dry:Wet, Dly/Rev EF) */
    { FM1ANX_BTN_UTL, LM, FM1ANX_GRP_MXV, FM1ANX_ROW_COMMON, "COMMON", { CF("Tempo", 0x10, FM_TEMPO, 1, 39, 240), CF("Split Pnt", 0x12, FM_NOTE, 0, 0, 127),
        CL("Scene Sel", 0x0B, 1, L_SCSEL), C("Category", 0x0A, 0, 31, 0),
        S("PB Up", AN1X_S_PB_UP, 40, 88, -64), S("PB Down", AN1X_S_PB_DOWN, 40, 88, -64), NONE, NONE } },
    { FM1ANX_BTN_FX, LM, FM1ANX_GRP_MXV, FM1ANX_ROW_COMMON, "VARI EF", { CL("Type", 0x1A, 0, L_VAR), S("Dry:Wet", AN1X_S_VAR_DRYWET, 1, 127, 0),
        C2("Param 1", 0x1C, 0, 255, 0), C2("Param 2", 0x1E, 0, 255, 0), C2("Param 3", 0x20, 0, 255, 0),
        C2("Param 4", 0x22, 0, 255, 0), C2("Param 5", 0x24, 0, 255, 0), C2("Param 6", 0x26, 0, 255, 0) } },
    { FM1ANX_BTN_FX, LM, FM1ANX_GRP_MXV, FM1ANX_ROW_COMMON, "EQ", { C("Low Freq", 0x28, 0, 127, 0), C("Low Gain", 0x29, 52, 76, -64),
        C("Mid Freq", 0x2A, 0, 127, 0), C("Mid Gain", 0x2B, 52, 76, -64), C("Mid Q", 0x2C, 1, 120, 0),
        C("High Freq", 0x2D, 0, 127, 0), C("High Gain", 0x2E, 52, 76, -64), CL("Dly>Rev", 0x2F, 0, L_CONN) } },
    { FM1ANX_BTN_FX, LM, FM1ANX_GRP_MXV, FM1ANX_ROW_COMMON, "DELAY", { CL("Type", 0x30, 0, L_DLY), C("Return", 0x31, 0, 127, 0),
        C2("Param 1", 0x32, 0, 16383, 0), C2("Param 2", 0x34, 0, 16383, 0), C2("Param 3", 0x36, 0, 16383, 0),
        C2("Param 4", 0x38, 0, 16383, 0), C2("Param 5", 0x3A, 0, 16383, 0), C2("Param 6", 0x3C, 0, 16383, 0) } },
    { FM1ANX_BTN_FX, LM, FM1ANX_GRP_MXV, FM1ANX_ROW_COMMON, "REVERB", { CL("Type", 0x40, 0, L_REV), C("Return", 0x41, 0, 127, 0),
        C2("Time", 0x42, 0, 69, 0), C2("High Damp", 0x44, 0, 127, 0), C2("Diffusion", 0x46, 0, 127, 0),
        C2("Init Dly", 0x48, 0, 1000, 0), C2("Er:Rev", 0x4A, 1, 127, -64), C2("LPF", 0x4E, 34, 60, 0) } },
    { FM1ANX_BTN_FX, LM, FM1ANX_GRP_MXV, FM1ANX_ROW_COMMON, "DLY/REV 2", { C2("Dly Prm 7", 0x3E, 0, 16383, 0), C2("Rev HPF", 0x4C, 0, 52, 0),
        NONE, NONE, NONE, NONE, NONE, NONE } },
    /* VOICE FREE EG (Track Common, Track; Track Job = REC / SHIFT+HOME) */
    { FM1ANX_BTN_MOD, LM, FM1ANX_GRP_MXV, FM1ANX_ROW_FREEEG, "FREE EG", { CL("Trigger", 0x5C, 0, L_FETRIG), CL("LoopType", 0x5D, 0, L_FELOOP),
        CF("Length", 0x5E, FM_FELEN, 0, 2, 96), C("Key Track", 0x5F, 0, 127, -64),
        { "Track No", AR_UI, 0, FM_FESET, 0, 0, 3, 1, 0 }, { "Param", AR_COMMON, 0, FM_FEREF, 0, 0, 0, 0, 0 },
        { "SceneSw", AR_COMMON, 1, FM_FEREF, 0, 0, 0, 0, 0 }, NONE } },
    /* Free EG drawing (as AN1x Edit): points on a tempo grid, curves between, slew; rendered into the 192 steps */
    { FM1ANX_BTN_MOD, LM, FM1ANX_GRP_MXV, FM1ANX_ROW_FREEEG, "FE DRAW", { { "Point", AR_UI, 0, FM_FD, 0, 0, 16, 0, 0 },
        { "Value", AR_UI, 1, FM_FD, 0, -127, 127, 0, 0 }, { "Curve", AR_UI, 2, FM_FD, 0, 0, FM1ANX_FD_CURVES - 1, 0, 0 },
        { "Slew", AR_UI, 3, FM_FD, 0, 0, 127, 0, 0 }, { "Grid", AR_UI, 4, FM_FD, 0, 0, FM1ANX_FD_GRIDS - 1, 0, 0 },
        { "Track No", AR_UI, 0, FM_FESET, 0, 0, 3, 1, 0 }, { "Shape", AR_UI, 6, FM_FD, 0, 0, FM1ANX_FD_SHAPES - 1, 0, 0 },
        { "Param", AR_COMMON, 0, FM_FEREF, 0, 0, 0, 0, 0 } } },
    /* VOICE ARPEGGIO/SEQ (Common, Arpeggio, Play EF) */
    { FM1ANX_BTN_ARP, LM, FM1ANX_GRP_MXV, FM1ANX_ROW_ARP, "ARP/SEQ", { CL("Arp/Seq", 0x50, 0, L_ONOFF), CL("Mode", 0x51, 0, L_ARPSEQ),
        CF("Type/No", 0x52, FM_ARPTYPE, 0, 0, 29), CL("KbdMode", 0x53, 0, L_KBD),
        CL("Hold", 0x54, 0, L_HOLD), CL("SceneSw", 0x55, 1, L_SCSW), CL("Subdivide", 0x56, 0, L_SUBDIV), NONE } },
    { FM1ANX_BTN_ARP, LM, FM1ANX_GRP_MXV, FM1ANX_ROW_ARP, "PLAY EF", { C("Swing", 0x57, 50, 83, 0), CF("Velocity", 0x58, FM_VELPCT, 1, 0, 200),
        C2("GateTime", 0x5A, 1, 200, 0), CF("Tempo", 0x10, FM_TEMPO, 1, 39, 240), NONE, NONE, NONE, NONE } },
    /* SEQ EDIT/SETUP (Pattern) */
    { FM1ANX_BTN_ARP, LM, FM1ANX_GRP_MXS, FM1ANX_ROW_SEQ, "SEQ SETUP", { QL("Base Unit", 0, 0, L_SUBDIV), Q("Length", 1, 1, 16, 0),
        QL("LoopType", 2, 0, L_SEQLOOP), Q("Ctrl No", 3, 0, 96, 0), NONE, NONE, NONE, NONE } },
};
#define NPAGES ((int)(sizeof k_pages / sizeof *k_pages))

/* --- helpers -------------------------------------------------------------------------- */
/* the FM-1's menu buttons share the panel out, each a few pages in the panel's order:
 *   SEL (OSC): SYNC/FM, VCO1, VCO2   ENV (VCF): VCF, MIXER, VCA   LFO (MOD): PEG/LFO, FREE EG
 *   EDIT (MTX): SCENE SETUP, CTRL MATRIX   FX: VARI EF, EQ, DELAY, REVERB, DLY/REV 2   GLO (UTL): COMMON
 *   ARP: ARP/SEQ, PLAY EF, SEQ SETUP */
static int page_index(int btn, int page)              /* page: position among the button's pages */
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

static int same(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }   /* (no string.h) */

int fm1anx_ui_row_owned(int btn, int row)            /* has the button a page in that Edit matrix row */
{
    for (int i = 0; i < NPAGES; i++) if (k_pages[i].btn == btn && k_pages[i].list == LM && k_pages[i].row == row) return 1;
    return 0;
}

int fm1anx_ui_owner(const char *page)                 /* the button a page is under, -1: none */
{
    for (int i = 0; i < NPAGES; i++) if (same(k_pages[i].name, page)) return k_pages[i].btn;
    return -1;
}

int fm1anx_ui_page_group(int btn, int page)
{
    int i = page_index(btn, page);
    return i < 0 ? FM1ANX_GRP_SYNC : k_pages[i].grp;
}

int fm1anx_ui_group(const fm1anx_ui_t *ui)
{
    int i = page_index(ui->btn, ui->page);
    return i < 0 ? FM1ANX_GRP_SYNC : k_pages[i].grp;
}

int fm1anx_ui_row(const fm1anx_ui_t *ui)
{
    int i = page_index(ui->btn, ui->page);
    return i < 0 || k_pages[i].list != LM ? -1 : k_pages[i].row;
}

int fm1anx_ui_is_matrix(const fm1anx_ui_t *ui)
{
    int i = page_index(ui->btn, ui->page);
    return i >= 0 && k_pages[i].list == LM;
}

/* Resolve a page slot to a concrete descriptor (cursor-dependent slots point at the chosen set/track). */
/* --- the effect pages show the parameters of the effect chosen (as the AN1x's display does): name, range and unit
 * per type, after the Data List / XG. Kinds: how a value reads */
enum { K_NONE, K_RAW, K_MS, K_LVL, K_FB99, K_PCT, K_FREQ, K_LFO, K_DB, K_NOTE, K_RATIO, K_ATT, K_REL, K_THR, K_SEMI,
       K_AMT, K_DIR, K_Q, K_DAMP, K_DELAY_MS, K_DHP, K_DLP, K_REV_TIME, K_FB_CENTER99 };
typedef struct { const char *name; int16_t lo, hi; uint8_t kind; } fxp_t;
#define FXN { 0, 0, 0, K_NONE }
static const fxp_t k_fx_dly[9][7] = {
    /* Dly LCR */  { { "Lch Delay", 0, 6599, K_DELAY_MS }, { "Rch Delay", 0, 6599, K_DELAY_MS }, { "Cch Delay", 0, 6599, K_DELAY_MS },
                     { "Cch Level", 0, 100, K_PCT }, { "FB Level", 0, 198, K_FB_CENTER99 }, { "Dly HPF", 0, 52, K_DHP }, { "Dly LPF", 34, 60, K_DLP } },
    /* Dly LR */   { { "Lch Delay", 0, 6599, K_DELAY_MS }, { "Rch Delay", 0, 6599, K_DELAY_MS }, { "FB Delay 1", 0, 6599, K_DELAY_MS },
                     { "FB Delay 2", 0, 6599, K_DELAY_MS }, { "FB Level", 0, 198, K_FB_CENTER99 }, { "Dly HPF", 0, 52, K_DHP }, { "Dly LPF", 34, 60, K_DLP } },
    /* Echo */     { { "L Delay", 1, 7430, K_MS }, { "L FB Level", 1, 127, K_LVL }, { "R Delay", 1, 7430, K_MS },
                     { "R FB Level", 1, 127, K_LVL }, { "High Damp", 1, 10, K_DAMP }, FXN, FXN },
    /* Cross */    { { "L>R Delay", 1, 7430, K_MS }, { "L>R FB Lvl", 1, 127, K_LVL }, { "R>L Delay", 1, 7430, K_MS },
                     { "R>L FB Lvl", 1, 127, K_LVL }, { "High Damp", 1, 10, K_DAMP }, FXN, FXN },
    /* Tempo */    { { "Delay Time", 0, 10, K_NOTE }, { "FB Level", 1, 127, K_LVL }, { "High Damp", 1, 10, K_DAMP }, FXN, FXN, FXN, FXN },
    /* ER1, ER2, Gate, Reverse: the XG early reflection set */
    { { "ER Type", 0, 5, K_RAW }, { "Room Size", 0, 44, K_RAW }, { "Diffusion", 0, 10, K_RAW }, { "Init Dly", 0, 63, K_RAW },
      { "FB Level", 1, 127, K_LVL }, { "Density", 0, 3, K_RAW }, { "High Damp", 1, 10, K_DAMP } },
    { { "ER Type", 0, 5, K_RAW }, { "Room Size", 0, 44, K_RAW }, { "Diffusion", 0, 10, K_RAW }, { "Init Dly", 0, 63, K_RAW },
      { "FB Level", 1, 127, K_LVL }, { "Density", 0, 3, K_RAW }, { "High Damp", 1, 10, K_DAMP } },
    { { "Gate Type", 0, 1, K_RAW }, { "Room Size", 0, 44, K_RAW }, { "Diffusion", 0, 10, K_RAW }, { "Init Dly", 0, 63, K_RAW },
      { "FB Level", 1, 127, K_LVL }, { "Density", 0, 3, K_RAW }, { "High Damp", 1, 10, K_DAMP } },
    { { "Rev Type", 0, 1, K_RAW }, { "Room Size", 0, 44, K_RAW }, { "Diffusion", 0, 10, K_RAW }, { "Init Dly", 0, 63, K_RAW },
      { "FB Level", 1, 127, K_LVL }, { "Density", 0, 3, K_RAW }, { "High Damp", 1, 10, K_DAMP } } };
static const fxp_t k_fx_var[14][6] = {
    /* Chorus1 */   { { "Mod Freq", 0, 127, K_LFO }, { "PM Depth", 0, 127, K_PCT }, { "AM Type", 0, 15, K_RAW }, { "Dly Offset", 0, 500, K_MS }, FXN, FXN },
    /* Chorus2 */   { { "Mod Freq", 0, 127, K_LFO }, { "PM Depth", 0, 127, K_PCT }, { "AM Type", 0, 15, K_RAW }, { "Dly Offset", 0, 500, K_MS }, FXN, FXN },
    /* Flanger */   { { "Mod Freq", 0, 127, K_LFO }, { "Mod Depth", 0, 127, K_PCT }, { "Dly Offset", 0, 155, K_MS }, { "FB Level", 0, 198, K_FB_CENTER99 }, FXN, FXN },
    /* Symphonic */ { { "Mod Freq", 0, 127, K_LFO }, { "Mod Depth", 0, 127, K_PCT }, { "Dly Offset", 0, 450, K_MS }, FXN, FXN, FXN },
    /* Phaser */    { { "Mod Freq", 0, 127, K_LFO }, { "Mod Depth", 0, 127, K_PCT }, { "Phase Ofs", 0, 127, K_RAW }, { "FB Level", 29, 227, K_FB99 }, FXN, FXN },
    /* AutoPan */   { { "Mod Freq", 0, 127, K_LFO }, { "L/R Depth", 0, 127, K_RAW }, { "F/R Depth", 0, 127, K_RAW }, { "Direction", 0, 5, K_DIR }, FXN, FXN },
    /* Rotary */    { { "Speed", 0, 127, K_LFO }, { "Depth", 0, 127, K_PCT }, { "HPF", 0, 60, K_FREQ }, { "LPF", 34, 60, K_FREQ }, FXN, FXN },
    /* PitchChng */ { { "Pitch", 0, 48, K_SEMI }, { "Init Dly", 0, 127, K_RAW }, { "Fine 1", 14, 114, K_RAW }, { "Fine 2", 14, 114, K_RAW }, { "FB Level", 29, 227, K_FB99 }, FXN },
    /* AuralExc */  { { "HPF Cutoff", 28, 58, K_FREQ }, { "Drive", 0, 127, K_PCT }, { "Mix Level", 0, 127, K_PCT }, FXN, FXN, FXN },
    /* Compress */  { { "Attack", 0, 19, K_ATT }, { "Release", 0, 15, K_REL }, { "Threshold", 0, 42, K_THR }, { "Ratio", 0, 7, K_RATIO }, { "Out Level", 0, 127, K_PCT }, FXN },
    /* Wah */       { { "Mod Freq", 0, 127, K_LFO }, { "Mod Depth", 0, 127, K_RAW }, { "Cutoff Ofs", 0, 127, K_RAW }, { "Resonance", 10, 120, K_Q }, FXN, FXN },
    /* Dist */      { { "Drive", 0, 127, K_PCT }, { "Mid Freq", 0, 60, K_FREQ }, { "Mid Gain", 52, 76, K_DB }, { "High Freq", 0, 60, K_FREQ }, { "High Gain", 52, 76, K_DB }, { "Out Level", 0, 127, K_PCT } },
    /* OverDrive */ { { "Drive", 0, 127, K_PCT }, { "Mid Freq", 0, 60, K_FREQ }, { "Mid Gain", 52, 76, K_DB }, { "High Freq", 0, 60, K_FREQ }, { "High Gain", 52, 76, K_DB }, { "Out Level", 0, 127, K_PCT } },
    /* AmpSim (Data List: Drive, AMP Type, LPF Cutoff, Output Level) */
                    { { "Drive", 0, 127, K_PCT }, { "Amp Type", 0, 3, K_RAW }, { "LPF", 34, 60, K_FREQ }, { "Out Level", 0, 127, K_PCT }, FXN, FXN } };

/* the parameter a Param slot of DELAY / VARI EF / DLY/REV 2 is for the effect chosen: 0 = none for this type */
static int fx_param(const fm1anx_ui_t *ui, prm_t *out)
{
    if (out->fmt != FM_NUM || out->area != AR_COMMON || !out->w2 || !ui->v) return 1;
    if (out->off == 0x42) { out->fmt = FM_FXP; out->disp = K_REV_TIME; return 1; }
    const fxp_t *f = 0;
    if (out->off >= 0x32 && out->off <= 0x3E && !((out->off - 0x32) & 1)) {            /* delay P1..P7 */
        int t = ui->v->common[0x30]; if (t > 8) t = 8;
        f = &k_fx_dly[t][(out->off - 0x32) / 2];
    } else if (out->off >= 0x1C && out->off <= 0x26 && !((out->off - 0x1C) & 1)) {     /* variation P1..P6 */
        int t = ui->v->common[0x1A]; if (t > 13) t = 13;
        f = &k_fx_var[t][(out->off - 0x1C) / 2];
    } else return 1;
    if (f->kind == K_NONE) return 0;
    out->name = f->name; out->lo = f->lo; out->hi = f->hi; out->fmt = FM_FXP; out->disp = f->kind;
    return 1;
}

/* a new effect type starts from its own settings (as the AN1x loads the type's preset values), not the old
 * type's numbers read another way */
static const int16_t k_dly_def[9][7] = {
    { 2499, 3749, 4999, 90, 131, 0, 54 }, { 2499, 3749, 4999, 4999, 131, 0, 54 }, { 4250, 84, 4500, 84, 8, 0, 0 },
    { 1100, 88, 2000, 88, 8, 0, 0 }, { 5, 84, 8, 0, 0, 0, 0 },
    { 0, 19, 5, 10, 64, 0, 8 }, { 1, 19, 5, 10, 64, 0, 8 }, { 0, 19, 5, 10, 64, 0, 8 }, { 0, 19, 5, 10, 64, 0, 8 } };
static const int16_t k_var_def[14][6] = {
    { 6, 54, 0, 77, 0, 0 }, { 8, 70, 0, 50, 0, 0 }, { 14, 60, 10, 158, 0, 0 }, { 12, 60, 100, 0, 0, 0 },
    { 20, 60, 50, 148, 0, 0 }, { 20, 127, 0, 0, 0, 0 }, { 40, 64, 0, 60, 0, 0 }, { 36, 0, 64, 64, 128, 0 },
    { 44, 50, 64, 0, 0, 0 }, { 2, 4, 24, 3, 100, 0 }, { 30, 80, 40, 30, 0, 0 },
    { 60, 40, 64, 50, 64, 64 }, { 40, 40, 64, 50, 64, 64 }, { 50, 0, 60, 46, 0, 0 } };   /* AmpSim: as the old default sounded */
static void fx_defaults(an1x_voice_t *v, int off, int t)
{
    uint8_t *c = v->common;
    if (off == 0x30) {
        if (t > 8) t = 8;
        for (int i = 0; i < 7; i++) { int x = k_dly_def[t][i]; c[0x32 + 2 * i] = (uint8_t)(x >> 7); c[0x33 + 2 * i] = (uint8_t)(x & 127); }
    } else {
        if (t > 13) t = 13;
        for (int i = 0; i < 6; i++) { int x = k_var_def[t][i]; c[0x1C + 2 * i] = (uint8_t)(x >> 7); c[0x1D + 2 * i] = (uint8_t)(x & 127); }
    }
}

static void fx_text(int kind, int raw, char *val, int n)
{
    static const char *const notes[11] = { "1/32", "1/16T", "1/16", "1/8T", "1/16.", "1/8", "1/4T", "1/8.", "1/4", "1/2T", "1/4." };
    static const char *const dir[6] = { "L<->R", "L->R", "L<-R", "L turn", "R turn", "L/R" };
    static const char *const ratio[8] = { "1.0", "1.5", "2.0", "3.0", "5.0", "7.0", "10", "20" };
    if ((kind == K_DHP && raw == 0) || (kind == K_DLP && raw == 60)) {
        fm1anx_snprintf(val, (size_t)n, "Thru"); return;
    }
    if (kind == K_DHP || kind == K_DLP) kind = K_FREQ;
    if (kind == K_DELAY_MS) { raw++; kind = K_MS; }
    switch (kind) {
    case K_REV_TIME: { int t = fm1anx_fx_rev_tenths(raw);
        fm1anx_snprintf(val, (size_t)n, "%d.%d s", t / 10, t % 10); break; }
    case K_MS:    fm1anx_snprintf(val, (size_t)n, "%d.%d ms", raw / 10, raw % 10); break;
    case K_LVL:   { int v = raw - 64; fm1anx_snprintf(val, (size_t)n, "%s%d", v > 0 ? "+" : "", v); break; }
    case K_FB_CENTER99:
    case K_FB99:  { int v = raw - (kind == K_FB_CENTER99 ? 99 : 128); fm1anx_snprintf(val, (size_t)n, "%s%d", v > 0 ? "+" : "", v); break; }
    case K_PCT:   fm1anx_snprintf(val, (size_t)n, "%d", raw); break;
    case K_FREQ:  { int hz = (int)(fm1anx_fx_xg_freq(raw) + 0.5f);
                    if (hz >= 1000) fm1anx_snprintf(val, (size_t)n, "%d.%dk", hz / 1000, hz % 1000 / 100);
                    else fm1anx_snprintf(val, (size_t)n, "%d Hz", hz);
                    break; }
    case K_LFO:   { int c = (int)(fm1anx_fx_lfo_hz(raw) * 100.f + 0.5f); fm1anx_snprintf(val, (size_t)n, "%d.%d%d Hz", c / 100, c / 10 % 10, c % 10); break; }
    case K_DB:    { int v = (raw - 64) * 12 / 64; fm1anx_snprintf(val, (size_t)n, "%s%d dB", v > 0 ? "+" : "", v); break; }
    case K_NOTE:  fm1anx_snprintf(val, (size_t)n, "%s", notes[raw < 0 ? 0 : raw > 10 ? 10 : raw]); break;
    case K_RATIO: fm1anx_snprintf(val, (size_t)n, "%s:1", ratio[raw & 7]); break;
    case K_ATT:   fm1anx_snprintf(val, (size_t)n, "%d ms", 1 + raw * 2 > 40 ? 40 : 1 + raw * 2); break;
    case K_REL:   { int ms = 10; for (int i = 0; i < (raw & 15); i++) ms = ms * 132 / 100; fm1anx_snprintf(val, (size_t)n, "%d ms", ms > 680 ? 680 : ms); break; }
    case K_THR:   fm1anx_snprintf(val, (size_t)n, "%d dB", -48 + (raw > 42 ? 42 : raw)); break;
    case K_SEMI:  { int v = raw - 24; fm1anx_snprintf(val, (size_t)n, "%s%d st", v > 0 ? "+" : "", v); break; }
    case K_DIR:   fm1anx_snprintf(val, (size_t)n, "%s", dir[raw < 0 ? 0 : raw > 5 ? 5 : raw]); break;
    case K_Q:     fm1anx_snprintf(val, (size_t)n, "%d.%d", raw / 10, raw % 10); break;
    case K_DAMP:  if (raw >= 10) fm1anx_snprintf(val, (size_t)n, "1.0");
                  else fm1anx_snprintf(val, (size_t)n, "0.%d", raw);
                  break;
    default:      fm1anx_snprintf(val, (size_t)n, "%d", raw); break;
    }
}

static int resolve(const fm1anx_ui_t *ui, int slot, prm_t *out)
{
    int i = page_index(ui->btn, ui->page);
    if (i < 0 || slot < 0 || slot > 7 || k_pages[i].p[slot].area == AR_NONE) return 0;
    *out = k_pages[i].p[slot];
    if (out->list == L_WAVE && out->off == AN1X_S_VCO1 && ui->v &&
        ui->v->scene[ui->target == FM1ANX_EDIT_S2][AN1X_S_ALGORITHM]) {
        out->list = L_SYNCWAVE; out->hi = 4;
    }
    if (out->fmt == FM_MXREF) {
        int set = ui->mx_set[out->lo & 1], which = out->off;         /* which: 0 source, 1 param, 2 depth */
        if (set < 16) {
            out->area = AR_SCENE; out->off = (uint8_t)(AN1X_S_MATRIX + 3 * set + which);
            out->fmt = which == 0 ? FM_MXSRC : which == 1 ? FM_MXPAR : FM_NUM;
            out->lo = 0; out->hi = which == 0 ? 114 : which == 1 ? 45 : 127; out->disp = which == 2 ? -64 : 0;
        } else {
            out->area = AR_COMMON; out->off = (uint8_t)(0x14 + 3 * (set - 16) + which);
            out->fmt = which == 0 ? FM_MXSRC : which == 1 ? FM_CMXPAR : FM_NUM;
            out->lo = 0; out->hi = which == 0 ? 114 : which == 1 ? 5 : 127; out->disp = which == 2 ? -64 : 0;
        }
    } else if (out->fmt == FM_ARPTYPE) {
        out->hi = ui->v && ui->v->common[0x51] ? 127 : 29;     /* step SEQ: user pattern on C#1 (Usr001-128) */
    } else if (out->fmt == FM_FD && out->off == 0) {
        out->hi = ui->v ? fm1anx_fd_segments(ui->fd.grid, ui->v->common[0x5E]) : 16;
    } else if (out->fmt == FM_FEREF) {
        int which = out->off;
        out->off = (uint8_t)(0x60 + 2 * ui->fe_track + which);
        out->fmt = which == 0 ? FM_FEPAR : FM_FESW; out->lo = 0; out->hi = which == 0 ? 56 : 3;
    }
    return fx_param(ui, out);
}

static const prm_t *slot_prm(const fm1anx_ui_t *ui, int slot)      /* static copy: valid until the next call */
{
    static prm_t tmp;
    return resolve(ui, slot, &tmp) ? &tmp : 0;
}

static uint8_t *loc(an1x_voice_t *v, const prm_t *p, int scene)
{
    switch (p->area) {
    case AR_SCENE:  return v->scene[scene] + p->off;
    case AR_COMMON: return v->common + p->off;
    case AR_SEQ:    return v->seq + p->off;
    default:        return 0;            /* AR_UI: handled by the callers */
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
    ui->v = v; ui->btn = -1; ui->page = 0; ui->target = FM1ANX_EDIT_S1; ui->mx_set[1] = 1;
    fm1anx_fd_init(&ui->fd);
    for (int k = 0; k < 4; k++) ui->last_pot[k] = -1.f;
}

void fm1anx_ui_set_voice(fm1anx_ui_t *ui, an1x_voice_t *v) { ui->v = v; ui->fd.track = -1; unarm(ui); }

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

static fm1anx_fd_t *fd_of(const fm1anx_ui_t *ui)     /* the drawing, looking at the current track */
{
    fm1anx_fd_t *d = (fm1anx_fd_t *)&ui->fd;
    if (ui->v) fm1anx_fd_view(d, ui->v->free_eg, ui->fe_track & 3, ui->v->common[0x5E]);
    return d;
}

static int fd_get(const fm1anx_ui_t *ui, int which)
{
    fm1anx_fd_t *d = fd_of(ui);
    switch (which) {
    case 0: return d->cur;
    case 1: return d->val[d->cur];
    case 2: return d->curve[d->cur < d->nseg ? d->cur : d->nseg - 1];
    case 3: return d->slew;
    case 4: return d->grid;
    case 6: return d->shape;
    default: return 0;
    }
}

static int fd_set(fm1anx_ui_t *ui, int which, int raw)
{
    fm1anx_fd_t *d = fd_of(ui);
    switch (which) {
    case 0: d->cur = (uint8_t)raw; return FM1ANX_UI_VIEW;
    case 4: d->grid = (uint8_t)raw; fd_of(ui); if (d->cur > d->nseg) d->cur = d->nseg; return FM1ANX_UI_VIEW;
    case 1: d->val[d->cur] = (int8_t)raw; break;
    case 2: d->curve[d->cur < d->nseg ? d->cur : d->nseg - 1] = (uint8_t)raw; break;
    case 3: d->slew = (uint8_t)raw; break;
    case 6: fm1anx_fd_shape(d, raw); break;
    default: return 0;
    }
    fm1anx_fd_render(d, ui->v->free_eg + 192 * (ui->fe_track & 3));
    return FM1ANX_UI_CHANGED;
}

static int ui_cursor_get(const fm1anx_ui_t *ui, const prm_t *p)
{
    if (p->fmt == FM_FD) return fd_get(ui, p->off);
    return p->fmt == FM_MXSET ? ui->mx_set[p->off & 1] : ui->fe_track;
}

int fm1anx_ui_is_fedraw(const fm1anx_ui_t *ui)
{
    const char *n = fm1anx_ui_page_name(ui->btn, ui->page), *f = "FE DRAW";
    while (*n && *n == *f) { n++; f++; }
    return *n == *f;
}

int fm1anx_ui_fedraw_slot(const fm1anx_ui_t *ui, int slot)
{
    prm_t pc;
    if (!resolve(ui, slot, &pc) || pc.fmt != FM_FD) return -1;
    return pc.off;
}

int fm1anx_ui_get(const fm1anx_ui_t *ui, int slot)
{
    const prm_t *p = slot_prm(ui, slot);
    if (!p || !ui->v) return 0;
    if (p->area == AR_UI) return ui_cursor_get(ui, p);
    return read_raw(ui->v, p, edit_scene(ui));
}

int fm1anx_ui_set(fm1anx_ui_t *ui, int slot, int raw)
{
    prm_t pc; const prm_t *p = &pc;
    if (!resolve(ui, slot, &pc) || !ui->v) return 0;
    if (raw < p->lo) raw = p->lo;
    if (raw > p->hi) raw = p->hi;
    int flags = 0;
    if (p->area == AR_UI) {                         /* cursor: Set No / Track No */
        if (ui_cursor_get(ui, p) == raw) return 0;
        if (p->fmt == FM_FD) return fd_set(ui, p->off, raw);
        if (p->fmt == FM_MXSET) ui->mx_set[p->off & 1] = (uint8_t)raw; else ui->fe_track = (uint8_t)raw;
        for (int k = 0; k < 4; k++) if (k != (slot & 3)) ui->armed[k] = 0;   /* the other pots now show other data */
        return FM1ANX_UI_VIEW;
    }
    if (p->area == AR_SCENE) {
        for (int sc = 0; sc < 2; sc++) {
            if (!(ui->target & (1 << sc))) continue;
            int value = raw;
            if (p->off == AN1X_S_VCO1 && !ui->v->scene[sc][AN1X_S_ALGORITHM] && value > 3) value = 3;
            if (read_raw(ui->v, p, sc) != value) {
                write_raw(ui->v, p, sc, value); flags |= FM1ANX_UI_CHANGED;
                if (p->off == AN1X_S_ALGORITHM && !value && ui->v->scene[sc][AN1X_S_VCO1] > 3)
                    ui->v->scene[sc][AN1X_S_VCO1] = 3;
            }
        }
        if (flags && p->off >= AN1X_S_MATRIX) flags |= FM1ANX_UI_REFRESH;   /* matrix is decoded by perf */
    } else if (read_raw(ui->v, p, 0) != raw) {
        write_raw(ui->v, p, 0, raw);
        flags = FM1ANX_UI_CHANGED | FM1ANX_UI_REFRESH;
        if (p->area == AR_COMMON && (p->off == 0x30 || p->off == 0x1A)) fx_defaults(ui->v, p->off, raw);
    }
    return flags;
}

float fm1anx_ui_pickup_pos(const fm1anx_ui_t *ui, int k)
{
    prm_t pc; const prm_t *p = &pc;
    if (!resolve(ui, ui->half * 4 + k, &pc) || p->hi == p->lo) return 0.f;
    return (float)(fm1anx_ui_get(ui, ui->half * 4 + k) - p->lo) / (float)(p->hi - p->lo);
}

int fm1anx_ui_pot(fm1anx_ui_t *ui, int k, float pos)
{
    if (k < 0 || k > 3) return 0;
    if (pos < 0.f) pos = 0.f;
    if (pos > 1.f) pos = 1.f;
    int slot = ui->half * 4 + k;
    prm_t pc; const prm_t *p = resolve(ui, slot, &pc) ? &pc : 0;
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

void fm1anx_ui_title(const fm1anx_ui_t *ui, char *out, int n)
{
    static const char *const tgt[4] = { "", "S1", "S2", "S1+2" };
    static const char *const bn[FM1ANX_BTN_COUNT] = { "FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "ARP" };
    fm1anx_snprintf(out, (size_t)n, "%s %s  %c %d/%d  %s", ui->btn >= 0 ? bn[ui->btn] : "",
             fm1anx_ui_page_name(ui->btn, ui->page), ui->half ? 'B' : 'A', ui->page + 1, fm1anx_ui_page_count(ui->btn),
             tgt[ui->target & 3]);
}

static void note_name(int n, char *out, int len)
{
    static const char *const nm[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    fm1anx_snprintf(out, (size_t)len, "%s%d", nm[n % 12], n / 12 - 2);      /* Yamaha: middle C (60) = C3 */
}

static void src_name(int s, char *out, int len)
{
    static const char *const fixed[] = { "AT", "PB", "KeyTrk", "Velocity", "KeyRnd", "MW", "FV", "FC", "FS",
                                         "RbnX", "RbnZ" };
    if (s == 0) fm1anx_snprintf(out, (size_t)len, "off");
    else if (s <= 95) fm1anx_snprintf(out, (size_t)len, "CC%d", s);
    else if (s <= 106) fm1anx_snprintf(out, (size_t)len, "%s", fixed[s - 96]);
    else fm1anx_snprintf(out, (size_t)len, "Knob%d", s - 106);
}

void fm1anx_ui_label(const fm1anx_ui_t *ui, int slot, char *name, char *val, int n)
{
    prm_t pc; const prm_t *p = resolve(ui, slot, &pc) ? &pc : 0;
    if (!p) { fm1anx_snprintf(name, (size_t)n, "--"); fm1anx_snprintf(val, (size_t)n, " "); return; }
    fm1anx_snprintf(name, (size_t)n, "%s", p->name);
    int raw = fm1anx_ui_get(ui, slot);
    switch (p->fmt) {
    case FM_LIST:
        fm1anx_snprintf(val, (size_t)n, "%s", raw >= p->lo && raw <= p->hi ? p->list[raw - p->lo] : "?");
        break;
    case FM_NOTE:   note_name(raw, val, n); break;
    case FM_FESW:   fm1anx_snprintf(val, (size_t)n, "%s", L_FESW[raw & 3]); break;
    case FM_ARPTYPE:
        if (p->hi == 127) fm1anx_snprintf(val, (size_t)n, "C#1:Usr%03d", raw + 1);
        else fm1anx_snprintf(val, (size_t)n, "%s", raw <= 29 ? L_ARPT[raw] : "?");
        break;
    case FM_MXSET:  if (raw < 16) fm1anx_snprintf(val, (size_t)n, "%d", raw + 1); else fm1anx_snprintf(val, (size_t)n, "C%d", raw - 15); break;
    case FM_FESET:  fm1anx_snprintf(val, (size_t)n, "%d", raw + 1); break;
    case FM_FD:
        switch (p->off) {
        case 0:  fm1anx_snprintf(val, (size_t)n, "%d/%d", raw + 1, p->hi + 1); break;
        case 1:  fm1anx_snprintf(val, (size_t)n, "%s%d", raw > 0 ? "+" : "", raw); break;
        case 2:  fm1anx_snprintf(val, (size_t)n, "%s", fm1anx_fd_curve_name(raw)); break;
        case 4:  fm1anx_snprintf(val, (size_t)n, "%s", fm1anx_fd_grid_name(raw, ui->v ? ui->v->common[0x5E] : 9)); break;
        case 6:  fm1anx_snprintf(val, (size_t)n, "%s", fm1anx_fd_shape_name(raw)); break;
        default: fm1anx_snprintf(val, (size_t)n, "%d", raw); break;
        }
        break;
    case FM_MXSRC:  src_name(raw, val, n); break;
    case FM_MXPAR:  fm1anx_snprintf(val, (size_t)n, "%s", fm1anx_perf_mx_name(raw)); break;
    case FM_CMXPAR: fm1anx_snprintf(val, (size_t)n, "%s", fm1anx_perf_mx_name(raw ? 46 + raw : 0)); break;
    case FM_FEPAR: {
        int off = fm1anx_perf_fe_offset(raw);
        const char *nm = "off";
        if (off >= 0)                               /* name it after the menu entry for that scene offset */
            for (int i = 0; i < NPAGES && nm[0] == 'o'; i++)
                for (int j = 0; j < 8; j++)
                    if (k_pages[i].p[j].area == AR_SCENE && k_pages[i].p[j].fmt != FM_MXREF && k_pages[i].p[j].off == off) {
                        nm = k_pages[i].p[j].name; break;
                    }
        fm1anx_snprintf(val, (size_t)n, "%s", nm);
        break;
    }
    case FM_FXP:    fx_text(p->disp, raw, val, n); break;
    case FM_TEMPO:  if (raw <= 39) fm1anx_snprintf(val, (size_t)n, "MIDI"); else fm1anx_snprintf(val, (size_t)n, "%d BPM", raw); break;
    case FM_VELPCT: if (raw == 0) fm1anx_snprintf(val, (size_t)n, "real"); else fm1anx_snprintf(val, (size_t)n, "%d%%", raw); break;
    case FM_FELEN: {
        static const char *const bars[8] = { "1/2 bar", "1 bar", "1.5 bar", "2 bar", "3 bar", "4 bar", "6 bar", "8 bar" };
        if (raw >= 2 && raw <= 9) fm1anx_snprintf(val, (size_t)n, "%s", bars[raw - 2]);
        else if (raw <= 80) fm1anx_snprintf(val, (size_t)n, "%d.%ds", raw / 10, raw % 10);
        else { int t = 80 + (raw - 80) * 5; fm1anx_snprintf(val, (size_t)n, "%d.%ds", t / 10, t % 10); }  /* 8.5..16 s */
        break;
    }
    default:        fm1anx_snprintf(val, (size_t)n, "%d", raw + p->disp); break;
    }
}

/* --- RANDOMIZE (PRESET list, as InfeKt-FM1): a variation of the voice ------------------------------------------
 * The sound pages' scene settings (OSC, VCF/VCA, PEG/LFO; not the matrix, setup, FX, arp) of both scenes move by up
 * to `amount` (0..1) of their range (not volume, VCA feedback or the VCOs' coarse pitch); a list setting (wave, filter type, ...) changes with chance amount / 3.
 * Same seed, same result. */
static uint32_t rnd_next(uint32_t *s) { *s = *s * 1664525u + 1013904223u; return *s >> 8; }

void fm1anx_ui_randomize(an1x_voice_t *v, uint32_t seed, float amount)
{
    uint32_t s = seed ? seed : 1u;
    if (amount < 0.f) amount = 0.f;
    if (amount > 1.f) amount = 1.f;
    for (int pg = 0; pg < NPAGES; pg++) {
        const page_t *P = &k_pages[pg];
        if (P->list != LK) continue;                       /* the knob parameter groups */
        for (int i = 0; i < 8; i++) {
            const prm_t *p = &P->p[i];
            if (p->area != AR_SCENE || (p->fmt != FM_NUM && p->fmt != FM_LIST)) continue;
            if (p->off == AN1X_S_VCA_VOLUME || p->off == AN1X_S_VCA_FEEDBACK ||        /* level and tuning stay */
                p->off == AN1X_S_VCO1 + AN1X_VCO_PITCH || p->off == AN1X_S_VCO2 + AN1X_VCO_PITCH) continue;
            for (int sc = 0; sc < 2; sc++) {
                int hi = p->off == AN1X_S_VCO1 && v->scene[sc][AN1X_S_ALGORITHM] ? 4 : p->hi;
                int x = read_raw(v, p, sc), span = hi - p->lo;
                if (p->fmt == FM_LIST) {
                    if ((float)(rnd_next(&s) & 0xFFFF) < amount / 3.f * 65536.f)
                        x = p->lo + (int)(rnd_next(&s) % (uint32_t)(span + 1));
                } else {
                    int d = (int)((float)span * amount + 0.5f);
                    if (d > 0) x += (int)(rnd_next(&s) % (uint32_t)(2 * d + 1)) - d;
                }
                if (x < p->lo) x = p->lo;
                if (x > hi) x = hi;
                write_raw(v, p, sc, x);
            }
        }
    }
}

/* --- what a slot is, for drawing it as a knob -------------------------------------------------------------- */
int fm1anx_ui_slot_info(const fm1anx_ui_t *ui, int slot, fm1anx_slot_info_t *o)
{
    prm_t pc;
    if (!resolve(ui, slot, &pc) || !ui->v) return 0;
    o->scene = pc.area == AR_SCENE;
    o->off = pc.off;
    o->lo = pc.lo; o->hi = pc.hi;
    o->list = pc.fmt != FM_NUM && pc.fmt != FM_TEMPO && pc.fmt != FM_VELPCT && !(pc.fmt == FM_FD && (pc.off <= 1 || pc.off == 3))
              && !(pc.fmt == FM_FXP && pc.disp != K_NOTE && pc.disp != K_DIR && pc.disp != K_RATIO);
    o->w2 = pc.w2;
    o->bipolar = pc.fmt == FM_NUM && pc.disp < 0 && -pc.disp > pc.lo && -pc.disp < pc.hi;
    o->center = o->bipolar ? -pc.disp : pc.lo;
    if (pc.fmt == FM_FD && pc.off == 1) { o->bipolar = 1; o->center = 0; }
    if (pc.fmt == FM_FXP && (pc.disp == K_LVL || pc.disp == K_FB_CENTER99 || pc.disp == K_FB99 || pc.disp == K_DB || pc.disp == K_SEMI)) {
        o->bipolar = 1; o->center = pc.disp == K_FB_CENTER99 ? 99 : pc.disp == K_FB99 ? 128 : pc.disp == K_SEMI ? 24 : 64;
    }
    if (pc.area == AR_UI) { o->s1 = o->s2 = ui_cursor_get(ui, &pc); o->scene = 0; }
    else if (o->scene) { o->s1 = read_raw(ui->v, &pc, 0); o->s2 = read_raw(ui->v, &pc, 1); }
    else o->s1 = o->s2 = read_raw(ui->v, &pc, 0);
    return 1;
}

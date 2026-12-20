/* fm1anx: menu model for the FM-1 panel, laid out the AN1x way.
 *
 * Every menu page holds 8 knob settings, in two lists in the AN1x panel's order and colours: the knob parameter
 * groups (SYNC/FM, PEG/LFO, VCO1, VCO2, VCF, MIXER, VCA; ASSIGN = the QUICK knobs on HOME) and the Edit matrix rows
 * (VOICE SCENE SETUP, VOICE COMMON, VOICE FREE EG, VOICE ARPEGGIO/SEQ, SEQ EDIT/SETUP) as 8-setting pages.
 * The FM-1's menu buttons share them out, a few pages each in the panel's order (fm1anx_ui.c, page_index).
 * The FM-1 has 4 pots (K1-K4), so a page has two halves: A = settings 1-4, B = settings 5-8.
 *   - menu button:          its first page; pressed again: its next page
 *   - SELECT (+1 / -1):     A -> B -> next page A ... (and back)
 *   - K1-K4:                the 4 settings of the shown half, with pickup (no value jumps)
 * Platform independent: the platform layer feeds buttons/pots and draws the labels.
 * plieuwski */
#ifndef FM1ANX_UI_H
#define FM1ANX_UI_H

#include <stdint.h>
#include "fm1anx_fedraw.h"
#include "an1x_voice.h"

enum { FM1ANX_BTN_FX, FM1ANX_BTN_OSC, FM1ANX_BTN_VCF, FM1ANX_BTN_MOD, FM1ANX_BTN_MTX, FM1ANX_BTN_UTL,
       FM1ANX_BTN_ARP, FM1ANX_BTN_COUNT };

/* panel colour groups (AN1x front panel) and Edit matrix rows */
enum { FM1ANX_GRP_SYNC, FM1ANX_GRP_PEG, FM1ANX_GRP_VCO, FM1ANX_GRP_VCF, FM1ANX_GRP_VCA, FM1ANX_GRP_ASSIGN,
       FM1ANX_GRP_MXV, FM1ANX_GRP_MXS };
enum { FM1ANX_ROW_SCENE, FM1ANX_ROW_COMMON, FM1ANX_ROW_FREEEG, FM1ANX_ROW_ARP, FM1ANX_ROW_SEQ, FM1ANX_ROW_UTIL };

enum { FM1ANX_EDIT_S1 = 1, FM1ANX_EDIT_S2 = 2, FM1ANX_EDIT_BOTH = 3 };

/* return flags of a value change */
#define FM1ANX_UI_CHANGED 1     /* voice data changed (scene data is read live by the engine) */
#define FM1ANX_UI_REFRESH 2     /* common/seq/matrix/FX changed: call fm1anx_perf_refresh() */
#define FM1ANX_UI_VIEW    4     /* only the view changed (Set No / Track No cursor): redraw */

typedef struct {
    an1x_voice_t *v;
    int btn, page, half;        /* section, page within section, 0 = A (1-4), 1 = B (5-8) */
    int target;                 /* edit target for scene settings */
    uint8_t armed[4];           /* pot has picked up the current value */
    float last_pot[4];
    uint8_t mx_set[2];          /* Ctrl Matrix "Set No" cursors (half A, half B): 0-15 scene sets, 16-17 common C1/C2 */
    uint8_t fe_track;           /* Free EG "Track No" 0-3 */
    fm1anx_fd_t fd;             /* Free EG drawing (FE DRAW page) */
} fm1anx_ui_t;

int fm1anx_ui_is_fedraw(const fm1anx_ui_t *ui);      /* the FE DRAW page is shown */
int fm1anx_ui_fedraw_slot(const fm1anx_ui_t *ui, int slot);   /* which FE DRAW setting a slot is (0 point, 1 value, ...), -1 */

void fm1anx_ui_init(fm1anx_ui_t *ui, an1x_voice_t *v);
void fm1anx_ui_set_voice(fm1anx_ui_t *ui, an1x_voice_t *v);
void fm1anx_ui_button(fm1anx_ui_t *ui, int btn);
void fm1anx_ui_select(fm1anx_ui_t *ui, int dir);
void fm1anx_ui_set_target(fm1anx_ui_t *ui, int target);

/* pot k (0-3) moved to pos 0..1. Returns FM1ANX_UI_* flags (0 = nothing, e.g. not picked up yet). */
int  fm1anx_ui_pot(fm1anx_ui_t *ui, int k, float pos);

/* direct access to the 8 settings of the current page (slot 0-7), raw stored value */
int  fm1anx_ui_get(const fm1anx_ui_t *ui, int slot);
int  fm1anx_ui_set(fm1anx_ui_t *ui, int slot, int raw);
int  fm1anx_ui_slot_used(const fm1anx_ui_t *ui, int slot);

/* display */
int  fm1anx_ui_page_count(int btn);
const char *fm1anx_ui_page_name(int btn, int page);
int  fm1anx_ui_page_group(int btn, int page);      /* FM1ANX_GRP_* of a page under a button */
int  fm1anx_ui_group(const fm1anx_ui_t *ui);        /* FM1ANX_GRP_* of the page shown */
int  fm1anx_ui_row(const fm1anx_ui_t *ui);          /* FM1ANX_ROW_* (Edit matrix), -1 for a knob group */
int  fm1anx_ui_is_matrix(const fm1anx_ui_t *ui);
int  fm1anx_ui_owner(const char *page);
int  fm1anx_ui_row_owned(int btn, int row);            /* the FM1ANX_BTN_* a page is under, -1: none */
void fm1anx_ui_title(const fm1anx_ui_t *ui, char *out, int n);           /* "OSC VCO1  A 1/4  S1" */
void fm1anx_ui_label(const fm1anx_ui_t *ui, int slot, char *name, char *val, int n);
float fm1anx_ui_pickup_pos(const fm1anx_ui_t *ui, int k);                /* where pot k must go to pick up */
/* a slot as a knob: its range, whether it is a scene byte (live value in the engine's scene), its value in scene
 * 1 and 2 (the same for common / list cursors), and for a bipolar setting its centre */
typedef struct { int scene, off, lo, hi, list, w2, bipolar, center, s1, s2; } fm1anx_slot_info_t;
int fm1anx_ui_slot_info(const fm1anx_ui_t *ui, int slot, fm1anx_slot_info_t *o);
/* a variation of the voice: its sound settings in both scenes moved by up to amount (0..1) of their range */
void fm1anx_ui_randomize(an1x_voice_t *v, uint32_t seed, float amount);

#endif

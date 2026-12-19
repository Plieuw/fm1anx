/* fm1anx: the FM-1 firmware. Joins the fm1anx engine (firmware/engine: AN1x-style voices, scenes, matrix,
 * Free EG, arp/step SEQ, XG-era effects), the menu model (firmware/ui) and AN1x SysEx (firmware/an1x) to the
 * fm1-base platform (Felucca HAL). Part of fm1-base's unity build (device/unity.c, host/plat_host.c), after the
 * platform: gfx.c and announce.c are in scope. The engine units are compiled apart at -O2 (fm1.toml o2).
 *
 * Threads: app_render (audio interrupt) owns the engine; the main loop (app_frame) owns the menus, flash and
 * screen and talks to the render through a small event queue. MIDI in is read inside the render.
 * plieuwski */
#include "fm1anx_engine.h"
#include "fm1anx_fx.h"
#include "fm1anx_perf.h"
#include "fm1anx_ui.h"
#include "an1x_sysex.h"
#include "an1x_init.h"
#include "fm1anx_fmt.h"

_Static_assert(sizeof(an1x_voice_t) <= VB_SLOT, "voice slot too small");
_Static_assert(VB_PER_SEC * VB_SLOT <= 0xF00u, "the sector tail 0xF00.. stays erased");
_Static_assert(BANK_A_OFF + (BANK_A_N + VB_PER_SEC - 1) / VB_PER_SEC * 0x1000u <= PAT_OFF, "bank A overlaps the patterns");
_Static_assert(PAT_OFF + 128u * AN1X_SEQ_SIZE <= PLAT_DATA_HI, "patterns outside the data area");
_Static_assert(BANK_B_OFF + (BANK_B_N + VB_PER_SEC - 1) / VB_PER_SEC * 0x1000u <= PLAT_XDATA1_HI, "bank B outside XDATA1");

/* ------------------------------------------------------------------ state --- */
static fm1anx_engine_t eng;
static fm1anx_perf_t pf;
static fm1anx_fx_t fx PLAT_POOL;
static an1x_voice_t vbuf[2];             /* the edit buffer and the one being loaded (ping-pong) */
static volatile uint8_t vcur;            /* vbuf[vcur]: what the menus edit and the render plays */
static float blk_l[APP_BLOCK], blk_r[APP_BLOCK];
static volatile int32_t peak_q;          /* last block's peak, 0..1000 (host checks, the meter) */
static volatile uint8_t overload;

#define SET_MAGIC 0x414E5831u            /* "ANX1" */
typedef struct {
    uint32_t magic;
    int8_t octave;                       /* -2 .. +2 */
    uint8_t ble_off;
    uint16_t voice;                      /* 0..127 bank A, 128..191 bank B */
    uint8_t quick[8];                    /* the 8 assign knobs, 0..127 */
    uint8_t rsv[4];
} settings_t;
static settings_t set;
static uint32_t set_changed_at;          /* settings saved a while after the last change (flash wear) */

/* --------------------------------------------------------- render events --- */
enum { AEV_ON, AEV_OFF, AEV_PATCH, AEV_REFRESH, AEV_MORPH, AEV_SRC, AEV_AT, AEV_PANIC, AEV_CC };
typedef struct { uint8_t t; uint8_t a; int16_t b; float f; } ev_t;
#define EVQ 64u
static ev_t evq[EVQ];
static volatile uint32_t ev_w, ev_r, ev_done;   /* ev_done: events the render has taken (patch handover) */

static void post(uint8_t t, int a, int b, float f)      /* main loop only */
{
    uint32_t w = ev_w;
    if (w - ev_r >= EVQ) return;         /* full: dropped (a key held through a 64-event burst) */
    evq[w % EVQ] = (ev_t){ t, (uint8_t)a, (int16_t)b, f };
    __asm__ volatile("" ::: "memory");
    ev_w = w + 1;
}

static void all_notes_off(void)
{
    for (int n = 0; n < 128; n++) fm1anx_perf_note_off(&pf, n);
    fm1anx_all_off(&eng);
}

static void events(void)                 /* render */
{
    uint32_t r = ev_r, w = ev_w;
    __asm__ volatile("" ::: "memory");
    for (; r != w; r++) {
        const ev_t *e = &evq[r % EVQ];
        switch (e->t) {
        case AEV_ON:      fm1anx_perf_note_on(&pf, e->a, e->b); break;
        case AEV_OFF:     fm1anx_perf_note_off(&pf, e->a); break;
        case AEV_PATCH:   all_notes_off(); fm1anx_perf_set_patch(&pf, &vbuf[e->a & 1]); break;
        case AEV_REFRESH: fm1anx_perf_refresh(&pf); break;
        case AEV_MORPH:   fm1anx_perf_set_morph(&pf, e->f); break;
        case AEV_SRC:     fm1anx_perf_set_source(&pf, e->b, e->f); break;
        case AEV_AT:      fm1anx_perf_aftertouch(&pf, e->a); break;
        case AEV_CC:      fm1anx_perf_cc(&pf, e->a, e->b); break;
        case AEV_PANIC:   all_notes_off(); break;
        }
    }
    ev_r = r;
    ev_done = r;
}

static volatile uint32_t midi_count;
static void midi_in(void)                /* render: every packet that came in (SysEx comes by app_sysex_byte) */
{
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = (pkt >> 24) & 0x7Fu;
        switch (st & 0xF0u) {            /* omni */
        case 0x90: if (d2) { fm1anx_perf_note_on(&pf, (int)d1, (int)d2); break; } /* fall through */
        case 0x80: fm1anx_perf_note_off(&pf, (int)d1); break;
        case 0xB0: fm1anx_perf_cc(&pf, (int)d1, (int)d2); break;
        case 0xD0: fm1anx_perf_aftertouch(&pf, (int)d1); break;
        case 0xE0: fm1anx_perf_pitchbend(&pf, (int)(d1 | d2 << 7)); break;
        case 0xF0:
            if (st == 0xF8u) fm1anx_perf_clock(&pf);
            else if (st == 0xFAu || st == 0xFBu) fm1anx_perf_start(&pf);
            else if (st == 0xFCu) fm1anx_perf_stop(&pf);
            break;
        }
        if (st != 0xF8u && st != 0xFEu) midi_count++;
    }
}

void app_overload(void) { overload = 1; }

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    static float gain_now;
    float gain = (float)master_q12 * (8388607.0f / 4096.0f) * 2.0f;   /* engine level ~0.5 FS at MASTER max */
    float pk = 0.f;
    midi_in();
    events();
    if (overload) {                      /* shed a voice (8 -> 4 at most): a dropped voice beats a dropout */
        overload = 0;
        if (eng.nvoices > 4) { eng.nvoices--; eng.voice[eng.nvoices].note = -1; eng.voice[eng.nvoices].gate = 0; }
    }
    if (n > APP_BLOCK) n = APP_BLOCK;
    fm1anx_perf_process(&pf, blk_l, blk_r, (int)n);
    for (uint32_t i = 0; i < n; i++) {
        gain_now += (gain - gain_now) * 0.004f;
        float l = blk_l[i], r = blk_r[i];
        float a = l < 0.f ? -l : l, b = r < 0.f ? -r : r;
        if (a > pk) pk = a;
        if (b > pk) pk = b;
        l = l > 1.f ? 1.f : l < -1.f ? -1.f : l;
        r = r > 1.f ? 1.f : r < -1.f ? -1.f : r;
        lr[2 * i] = (int32_t)(l * gain_now);
        lr[2 * i + 1] = (int32_t)(r * gain_now);
    }
    peak_q = (int32_t)(pk * 1000.f);
}

void app_panic(void) { fm1anx_all_off(&eng); }

/* ------------------------------------------------------------- flash data --- */
static uint8_t sec_buf[4096];            /* a sector being rewritten */

/* write n bytes at off (data windows), each touched sector read, changed, erased and written back */
static int flash_write(uint32_t off, const void *src, uint32_t n)
{
    const uint8_t *s = (const uint8_t *)src;
    while (n) {
        uint32_t sec = off & ~0xFFFu, o = off - sec, k = 0x1000u - o;
        const uint8_t *cur = plat_data(sec);
        if (!cur) return -1;
        if (k > n) k = n;
        if (!memcmp(cur + o, s, k)) { off += k; s += k; n -= k; continue; }
        memcpy(sec_buf, cur, 0x1000u);
        memcpy(sec_buf + o, s, k);
        if (plat_data_erase(sec) || plat_data_write(sec, sec_buf, 0x1000u)) return -1;
        off += k; s += k; n -= k;
    }
    return 0;
}

static uint32_t slot_off(uint32_t idx)
{
    uint32_t base = idx < BANK_A_N ? BANK_A_OFF : BANK_B_OFF, i = idx < BANK_A_N ? idx : idx - BANK_A_N;
    return base + i / VB_PER_SEC * 0x1000u + i % VB_PER_SEC * VB_SLOT;
}

static int slot_used(uint32_t idx)
{
    const an1x_voice_t *v = (const an1x_voice_t *)plat_data(slot_off(idx));
    return v && v->have != 0xFFu && (v->have & AN1X_HAVE_COMMON);
}

static void slot_read(uint32_t idx, an1x_voice_t *dst)
{
    const uint8_t *p = plat_data(slot_off(idx));
    if (p && slot_used(idx)) memcpy(dst, p, sizeof *dst);
    else an1x_voice_init(dst);
}

/* --------------------------------------------------------------------- UI --- */
enum { V_HOME, V_EDIT, V_STORE };
static struct {
    fm1anx_ui_t m;                       /* menu model (firmware/ui) */
    int view, qhalf;                     /* HOME: assign knobs 1-4 or 5-8 */
    int sel_pend; uint32_t sel_at;       /* PRESET turned: load after a short rest */
    /* the PRESET list (as InfeKt-FM1): within the bank, then INIT and RANDOMIZE below the first voice */
    int list, lp, lbank;                 /* list open; position (-1 INIT, -2 RANDOMIZE, 0.. slot); its bank 0 A, 1 B */
    uint32_t list_at;                    /* last turn: the list closes 2 s after it (not on INIT / RANDOMIZE) */
    int ask_init;                        /* INIT: 0 not yet, 1 RESET PATCH? asked (REC loads, HOME cancels), 2 done */
    an1x_voice_t undo; int has_undo;     /* the voice before INIT / the first RANDOMIZE: HOME on RANDOMIZE takes it back */
    uint32_t rseed;
    int store_to;
    uint8_t vdirty;                      /* edit buffer differs from its slot */
    float morph; int morph_i;            /* ALGO = SCENE: 0..64 */
    char msg[2][24]; uint32_t msg_until;
    uint32_t keys, btn, oct_both_t, rec_t;
    uint8_t prs[NKEYS], at_last;
    uint8_t redraw;
} ui;

static void text_cat(char *d, const char *s) { while (*d) d++; while (*s) *d++ = *s++; *d = 0; }
static void int_text(int32_t v, char *b)
{
    char t[12]; int n = 0; uint32_t u = (uint32_t)(v < 0 ? -v : v);
    do t[n++] = (char)('0' + u % 10u); while ((u /= 10u) && n < 11);
    if (v < 0) *b++ = '-';
    while (n) *b++ = t[--n];
    *b = 0;
}

void app_say(const char *a, const char *b)
{
    uint32_t i;
    char t[52];
    for (i = 0; i < 23u && a && a[i]; i++) ui.msg[0][i] = a[i];
    ui.msg[0][i] = 0;
    for (i = 0; i < 23u && b && b[i]; i++) ui.msg[1][i] = b[i];
    ui.msg[1][i] = 0;
    ui.msg_until = plat_ms() + 1300u;
    ui.redraw = 1;
    if (ann_on()) {
        t[0] = 0; text_cat(t, ui.msg[0]);
        if (ui.msg[1][0]) { text_cat(t, " "); text_cat(t, ui.msg[1]); }
        ann_say(t, 0, ANN_NOW);
    }
}

static void voice_label(uint32_t idx, char *t)     /* "A001" / "B064" */
{
    uint32_t n = (idx < BANK_A_N ? idx : idx - BANK_A_N) + 1u;
    t[0] = idx < BANK_A_N ? 'A' : 'B';
    t[1] = (char)('0' + n / 100u); t[2] = (char)('0' + n / 10u % 10u); t[3] = (char)('0' + n % 10u); t[4] = 0;
}

static void settings_touch(void) { set_changed_at = plat_ms() | 1u; }

/* the voice at idx becomes the edit buffer: loaded into the free buffer, handed to the render */
static void voice_load(uint32_t idx)
{
    uint32_t nb = vcur ^ 1u;
    slot_read(idx, &vbuf[nb]);
    post(AEV_PATCH, (int)nb, 0, 0.f);
    vcur = (uint8_t)nb;
    fm1anx_ui_set_voice(&ui.m, &vbuf[nb]);
    set.voice = (uint16_t)idx;
    ui.vdirty = 0;
    ui.has_undo = 0;
    settings_touch();
    {                                    /* the voice decides scene 1 / 2 / control: the knob follows */
        uint8_t ss = vbuf[nb].common[0x0B];
        ui.morph_i = ss == 2 ? 64 : ss == 1 ? 0 : ui.morph_i;
        ui.morph = (float)ui.morph_i / 64.f;
        if (ss == 3 || ss == 0) post(AEV_MORPH, 0, 0, ui.morph);
    }
    ui.redraw = 1;
}

/* the old buffer is the render's until it took the patch event: wait for it before loading again */
static int render_has_taken(void) { return ev_done == ev_w; }

enum { LP_RANDOM = -2, LP_INIT = -1 };
static int bank_n(int b) { return b ? (int)BANK_B_N : (int)BANK_A_N; }
static int bank_of(uint32_t idx) { return idx < BANK_A_N ? 0 : 1; }
static uint32_t idx_of(int b, int lp) { return (uint32_t)(b ? (int)BANK_A_N + lp : lp); }

/* the edit buffer becomes v (a variation, INIT): through the free buffer, as a voice change */
static void voice_take(const an1x_voice_t *v)
{
    uint32_t nb = vcur ^ 1u;
    memcpy(&vbuf[nb], v, sizeof *v);
    post(AEV_PATCH, (int)nb, 0, 0.f);
    vcur = (uint8_t)nb;
    fm1anx_ui_set_voice(&ui.m, &vbuf[nb]);
    ui.vdirty = 1;
    ui.redraw = 1;
}

static void keep_undo(void)
{
    if (ui.has_undo) return;
    memcpy(&ui.undo, &vbuf[vcur], sizeof ui.undo);
    ui.has_undo = 1;
}

static void load_init(void)
{
    static an1x_voice_t v;
    keep_undo();
    an1x_voice_init(&v);
    voice_take(&v);
    ui.ask_init = 2;                                 /* done: not asked again until the list moves */
    app_say("INIT", "loaded");
}

static void randomize(void)
{
    static an1x_voice_t v;
    if (!render_has_taken()) return;
    keep_undo();
    memcpy(&v, &ui.undo, sizeof v);                 /* each REC: a new variation of the voice it started from */
    ui.rseed = ui.rseed * 747796405u + 2891336453u + plat_ms();
    fm1anx_ui_randomize(&v, ui.rseed, 0.12f);
    voice_take(&v);
    app_say("RANDOMIZE", "new variation");
}

static void list_close(void) { ui.list = 0; ui.ask_init = 0; ui.redraw = 1; }

static void edited(int flags)
{
    if (flags & FM1ANX_UI_CHANGED) ui.vdirty = 1;
    if (flags & FM1ANX_UI_REFRESH) post(AEV_REFRESH, 0, 0, 0.f);
    if (flags) ui.redraw = 1;
}

/* SysEx (USB interrupt -> ring -> main loop): AN1x bulk dumps
 *   current buffer (10 xx 00): into the edit buffer
 *   user voice nn (11 nn 00): into slot nn of the bank shown (A 1-128, B 1-64)
 *   user pattern nn (01 nn 00): into pattern memory */
#define ANX_SX_RING 8192u
static uint8_t anx_sx_ring[ANX_SX_RING];
static volatile uint32_t anx_sx_w, anx_sx_r;
static volatile uint8_t anx_sx_over;
static uint8_t anx_sx_buf[AN1X_SYSEX_MAX];
static an1x_sysex_rx_t anx_sx_rx;
static an1x_voice_t anx_sx_voice;

void app_sysex_byte(uint8_t b)           /* USB interrupt: keep it short */
{
    uint32_t w = anx_sx_w;
    if (w - anx_sx_r >= ANX_SX_RING) { anx_sx_over = 1; return; }
    anx_sx_ring[w % ANX_SX_RING] = b;
    anx_sx_w = w + 1;
}

static void sysex_poll(void)
{
    an1x_sysex_info_t info;
    int budget = 4096;
    if (anx_sx_over) { anx_sx_over = 0; app_say("SYSEX", "TOO FAST"); }
    while (anx_sx_r != anx_sx_w && budget--) {
        uint8_t b = anx_sx_ring[anx_sx_r % ANX_SX_RING];
        if (b == 0xF0u) memcpy(&anx_sx_voice, &vbuf[vcur], sizeof anx_sx_voice);   /* parts not sent stay as they are */
        anx_sx_r++;
        if (!an1x_sysex_rx_byte(&anx_sx_rx, b, &anx_sx_voice, &info)) continue;
        if (info.result != AN1X_OK) { app_say("SYSEX", "ERROR"); continue; }
        if (info.user_pattern >= 0) {
            if (flash_write(PAT_OFF + (uint32_t)info.user_pattern * AN1X_SEQ_SIZE, info.data, AN1X_SEQ_SIZE) == 0) {
                char t[8] = "P"; int_text(info.user_pattern + 1, t + 1);
                app_say("PATTERN IN", t);
            }
        } else if (info.user_voice >= 0) {
            uint32_t bank0 = set.voice < BANK_A_N ? 0u : BANK_A_N, nmax = bank0 ? BANK_B_N : BANK_A_N, idx;
            char t[6], nm[AN1X_NAME_LEN + 1];
            if ((uint32_t)info.user_voice >= nmax) { app_say("SYSEX", "NO SLOT"); continue; }
            idx = bank0 + (uint32_t)info.user_voice;
            anx_sx_voice.have |= info.updated;
            if (flash_write(slot_off(idx), &anx_sx_voice, sizeof anx_sx_voice)) { app_say("SYSEX", "FLASH ERR"); continue; }
            voice_label(idx, t);
            an1x_voice_name(&anx_sx_voice, nm);
            app_say(t, nm);
            if (idx == set.voice && !ui.vdirty && render_has_taken()) voice_load(idx);
        } else if (info.updated) {       /* the current buffer: straight into the edit buffer */
            memcpy(&vbuf[vcur], &anx_sx_voice, sizeof anx_sx_voice);
            post(AEV_REFRESH, 0, 0, 0.f);
            ui.vdirty = 1;
            app_say("SYSEX", "EDIT BUF");
        }
    }
}

int fm1anx_ble_off(void) { return set.ble_off; }

static void settings_defaults(void)
{
    memset(&set, 0, sizeof set);
    set.magic = SET_MAGIC;
    for (int k = 0; k < 8; k++) set.quick[k] = 0;
}

static void settings_load(void)
{
    if (plat_store_load(OBJ_SETTINGS, &set, sizeof set) != (int)sizeof set || set.magic != SET_MAGIC ||
        set.octave < -2 || set.octave > 2 || set.ble_off > 1u || set.voice >= BANK_A_N + BANK_B_N)
        settings_defaults();
    for (int k = 0; k < 8; k++) if (set.quick[k] > 127u) set.quick[k] = 0;
}

void app_init(void)
{
    settings_load();
    fm1anx_init(&eng, APP_SR, FM1ANX_MAX_VOICES);
    fm1anx_fx_init(&fx, APP_SR);
    fm1anx_perf_init(&pf, &eng, &fx, APP_SR);
    fm1anx_perf_set_user_patterns(&pf, plat_data(PAT_OFF));
    vcur = 0;
    slot_read(set.voice, &vbuf[0]);
    fm1anx_perf_set_patch(&pf, &vbuf[0]);
    fm1anx_ui_init(&ui.m, &vbuf[0]);
    an1x_sysex_rx_init(&anx_sx_rx, anx_sx_buf, sizeof anx_sx_buf);
    {
        uint8_t ss = vbuf[0].common[0x0B];
        ui.morph_i = ss == 2 ? 64 : 0;
        ui.morph = (float)ui.morph_i / 64.f;
    }
    for (int k = 0; k < 8; k++) fm1anx_perf_set_source(&pf, FM1ANX_SRC_KNOB1 + k, set.quick[k] / 127.f);
}

/* --------------------------------------------------------------- controls --- */
static void octave_step(int d)
{
    int o = clamp(set.octave + d, -2, 2);
    char t[4];
    if (o == set.octave) return;
    post(AEV_PANIC, 0, 0, 0.f);           /* a key held across the change would not find its note off */
    set.octave = (int8_t)o;
    settings_touch();
    t[0] = o < 0 ? '-' : '+'; t[1] = (char)('0' + (o < 0 ? -o : o)); t[2] = 0;
    app_say("OCTAVE", t);
}

static void store_now(void)
{
    char t[6], nm[AN1X_NAME_LEN + 1];
    uint32_t idx = (uint32_t)ui.store_to;
    an1x_voice_t *v = &vbuf[vcur];
    v->have |= AN1X_HAVE_COMMON;
    voice_label(idx, t);
    if (flash_write(slot_off(idx), v, sizeof *v) == 0) {
        set.voice = (uint16_t)idx;
        ui.vdirty = 0;
        settings_touch();
        an1x_voice_name(v, nm);
        app_say("STORED", t);
    } else {
        app_say("STORE", "FAILED");
    }
    ui.view = V_HOME;
}

static void common_toggle(int off, int mod, const char *what)
{
    an1x_voice_t *v = &vbuf[vcur];
    v->common[off] = (uint8_t)((v->common[off] + 1) % mod);
    ui.vdirty = 1;
    post(AEV_REFRESH, 0, 0, 0.f);
    app_say(what, v->common[off] ? "ON" : "OFF");
}

static void button(uint32_t k)
{
    static const int8_t SEC[NB] = { FM1ANX_BTN_FX, FM1ANX_BTN_OSC, FM1ANX_BTN_VCF, FM1ANX_BTN_MOD, FM1ANX_BTN_MTX,
                                    FM1ANX_BTN_UTL, -1, -1, FM1ANX_BTN_ARP, -1, -1, -1, -1, -1 };
    if (k < NB && SEC[k] >= 0 && ui.list) list_close();
    if (k < NB && SEC[k] >= 0) {         /* a menu: first page, pressed again the next */
        if (ui.view != V_EDIT && ui.m.btn == SEC[k]) ui.view = V_EDIT;   /* back to the page it was on */
        else { ui.view = V_EDIT; fm1anx_ui_button(&ui.m, SEC[k]); }
        ui.redraw = 1;
        return;
    }
    switch (k) {
    case B_HOME:
        if (ui.list) {
            if (ui.lp == LP_RANDOM && ui.has_undo && render_has_taken()) {   /* back to the voice before */
                voice_take(&ui.undo);
                ui.vdirty = 0;
                ui.has_undo = 0;
                app_say("RANDOMIZE", "undone");
            }
            list_close();
            break;
        }
        if (ui.view != V_HOME) ui.view = V_HOME;
        else {                           /* on HOME: edit scene 1 <-> 2 */
            int t = ui.m.target == FM1ANX_EDIT_S1 ? FM1ANX_EDIT_S2 : FM1ANX_EDIT_S1;
            fm1anx_ui_set_target(&ui.m, t);
            app_say("EDIT", t == FM1ANX_EDIT_S1 ? "SCENE 1" : "SCENE 2");
        }
        break;
    case B_SAVE:
        if (ui.view == V_STORE) store_now();
        else { ui.view = V_STORE; ui.store_to = set.voice; app_say("STORE", "PRESET + SAVE"); }
        break;
    case B_PLAY: common_toggle(0x50, 2, "ARP/SEQ"); break;
    case B_SEQ: {
        an1x_voice_t *v = &vbuf[vcur];
        v->common[0x51] ^= 1u;
        ui.vdirty = 1;
        post(AEV_REFRESH, 0, 0, 0.f);
        app_say("MODE", v->common[0x51] ? "STEP SEQ" : "ARPEGGIO");
        break;
    }
    case B_REC:
        if (ui.list && ui.lp == LP_INIT) { if (render_has_taken()) load_init(); break; }
        if (ui.list && ui.lp == LP_RANDOM) { randomize(); break; }
        ui.rec_t = plat_ms() | 1u; break;           /* on release: hold; held 1 s: Bluetooth */
    case B_OCTDN: case B_OCTUP:
        if (ui.list) {                               /* list open: OCT- / OCT+ = bank */
            int b = k == B_OCTUP ? 1 : 0;
            if (b != ui.lbank) {
                ui.lbank = b;
                if (ui.lp >= bank_n(b)) ui.lp = bank_n(b) - 1;
                if (ui.lp >= 0) { ui.sel_pend = (int)idx_of(b, ui.lp); ui.sel_at = plat_ms(); }
                ui.list_at = plat_ms();
                app_say("BANK", b ? "B" : "A");
            }
            break;
        }
        if ((ui.btn | 1u << k) >> B_OCTDN & (ui.btn | 1u << k) >> B_OCTUP & 1u) {   /* both: panic */
            post(AEV_PANIC, 0, 0, 0.f);
            app_say("PANIC", "");
        } else {
            octave_step(k == B_OCTUP ? 1 : -1);
        }
        break;
    }
    ui.redraw = 1;
}

static int enc_step(const fm1anx_ui_t *m, int slot, int e)    /* a fast turn moves 4x */
{
    (void)m; (void)slot;
    int a = e < 0 ? -e : e;
    return a >= 3 ? e * 4 : e;
}

static void input(void)
{
    uint32_t keys, btn = plat_buttons(), k, now = plat_ms();
    int32_t e;
    uint8_t at = 0;
    touch_poll();
    keys = touch_keys();
    for (k = 0; k < NKEYS; k++) {        /* key 0 is F3 (MIDI 53) */
        uint32_t bit = 1u << k;
        int note = 53 + (int)k + 12 * set.octave;
        if ((keys & bit) && !(ui.keys & bit)) {
            uint32_t v = touch_vel(k);
            post(AEV_ON, note, (int)v, 0.f);
            plat_midi_send(0x09u | 0x90u << 8 | (uint32_t)note << 16 | v << 24, TO_USB | TO_BLE);
            ui.prs[k] = 0;
        } else if (!(keys & bit) && (ui.keys & bit)) {
            post(AEV_OFF, note, 0, 0.f);
            plat_midi_send(0x08u | 0x80u << 8 | (uint32_t)note << 16, TO_USB | TO_BLE);
            ui.prs[k] = 0;
        } else if (keys & bit) {
            ui.prs[k] = touch_pressure(k);
            if (ui.prs[k] > at) at = ui.prs[k];
        }
    }
    if (at != ui.at_last) {              /* the hardest-pressed key: channel aftertouch */
        ui.at_last = at;
        post(AEV_AT, at, 0, 0.f);
        plat_midi_send(0x0Du | 0xD0u << 8 | (uint32_t)at << 16, TO_USB | TO_BLE);
    }
    for (k = 0; k < NB; k++) {
        uint32_t bit = 1u << k;
        if ((btn & bit) && !(ui.btn & bit)) button(k);
    }
    if (ui.rec_t) {                      /* REC: held a second Bluetooth on / off, a press: arp hold */
        if (btn >> B_REC & 1u) {
            if (FM1B_BLE && now - ui.rec_t >= 1000u) {
                ui.rec_t = 0;
                set.ble_off = (uint8_t)!set.ble_off;
                settings_touch();
                plat_ble_enable(!set.ble_off);
                app_say("BLUETOOTH", set.ble_off ? "OFF" : "ON");
            }
        } else {
            ui.rec_t = 0;
            common_toggle(0x54, 2, "HOLD");
        }
    }
    if ((e = plat_enc(EN_SELECT)) != 0) {
        if (ui.view == V_EDIT) { while (e > 0) { fm1anx_ui_select(&ui.m, 1); e--; } while (e < 0) { fm1anx_ui_select(&ui.m, -1); e++; } }
        else ui.qhalf ^= 1;
        ui.redraw = 1;
    }
    if ((e = plat_enc(EN_ALGO)) != 0) {  /* SCENE: morph scene 1 <-> 2 */
        ui.morph_i = clamp(ui.morph_i + e, 0, 64);
        ui.morph = (float)ui.morph_i / 64.f;
        post(AEV_MORPH, 0, 0, ui.morph);
        ui.redraw = 1;
    }
    if ((e = plat_enc(EN_PRESET)) != 0) {
        int n = (int)(BANK_A_N + BANK_B_N);
        if (ui.view == V_STORE) ui.store_to = ((ui.store_to + e) % n + n) % n;
        else {                           /* the list: within the bank, stops at its ends; below the first INIT, RANDOMIZE */
            int a = e < 0 ? -e : e;
            if (!ui.list) { ui.list = 1; ui.lbank = bank_of(set.voice); ui.lp = (int)(set.voice - (ui.lbank ? BANK_A_N : 0u)); }
            {
                int to = clamp(ui.lp + (a >= 3 ? e * 4 : e), LP_RANDOM, bank_n(ui.lbank) - 1);
                if (ui.lp > 0 && to < 0) to = 0;         /* stops at the first voice; INIT / RANDOMIZE a turn further */
                if (to == LP_RANDOM && ui.lp != LP_RANDOM) ui.has_undo = 0;   /* variations of the voice found there */
                ui.lp = to;
            }
            ui.list_at = now;
            ui.ask_init = 0;
            if (ui.lp >= 0) { ui.sel_pend = (int)idx_of(ui.lbank, ui.lp); ui.sel_at = now; }
            else ui.sel_pend = -1;
            (void)n;
        }
        ui.redraw = 1;
    }
    for (k = 0; k < 4u; k++) {
        if ((e = plat_enc(EN_K1 + (int)k)) == 0) continue;
        if (ui.view == V_EDIT) {
            int slot = ui.m.half * 4 + (int)k;
            if (!fm1anx_ui_slot_used(&ui.m, slot)) continue;
            edited(fm1anx_ui_set(&ui.m, slot, fm1anx_ui_get(&ui.m, slot) + enc_step(&ui.m, slot, e)));
        } else {                         /* HOME: QUICK = the AN1x's 8 assign knobs */
            int q = ui.qhalf * 4 + (int)k;
            set.quick[q] = (uint8_t)clamp(set.quick[q] + enc_step(&ui.m, 0, e), 0, 127);
            post(AEV_SRC, 0, FM1ANX_SRC_KNOB1 + q, set.quick[q] / 127.f);
            settings_touch();
            ui.redraw = 1;
        }
    }
    if (ui.list && ui.lp == LP_INIT && !ui.ask_init && now - ui.list_at > 150u && render_has_taken()) {
        if (ui.vdirty) { ui.ask_init = 1; app_say("RESET PATCH?", "REC yes, HOME no"); }   /* an edited voice: ask */
        else load_init();
    }
    if (ui.list && ui.lp >= 0 && now - ui.list_at > 2000u && ui.sel_pend < 0) list_close();
    if (ui.sel_pend >= 0 && now - ui.sel_at > 150u && render_has_taken()) {
        int idx = ui.sel_pend;
        ui.sel_pend = -1;
        voice_load((uint32_t)idx);
    }
    if (keys != ui.keys || btn != ui.btn) ui.redraw = 1;
    ui.keys = keys;
    ui.btn = btn;
    {
        static const uint8_t SECBTN[FM1ANX_BTN_COUNT] = { B_FX, B_SEL, B_ENV, B_LFO, B_EDIT, B_GLO, B_ARP };
        uint32_t lit = btn;
        if (ui.view == V_EDIT && ui.m.btn >= 0 && ui.m.btn < FM1ANX_BTN_COUNT) lit |= 1u << SECBTN[ui.m.btn];
        if (ui.view == V_HOME) lit |= 1u << B_HOME;
        if (ui.vdirty || ui.view == V_STORE) lit |= 1u << B_SAVE;
        if (vbuf[vcur].common[0x50] & 1u) lit |= 1u << B_PLAY;
        if (vbuf[vcur].common[0x51] & 1u) lit |= 1u << B_SEQ;
        if (vbuf[vcur].common[0x54]) lit |= 1u << B_REC;
        plat_glow(1);
        plat_leds(lit, keys);
    }
}

void app_input_only(void) { input(); }

/* ------------------------------------------------------------------- draw --- */
static void row(int32_t y, const char *name, const char *val, int knob, int dim)
{
    char k[4] = "K1";
    k[1] = (char)('1' + knob);
    cv_text(4, y + 3, &FONT_XS, k, dim ? C_DIM : C_GRAY);
    cv_text(26, y + 2, &FONT_S, name, dim ? C_DIM : C_AMB);
    cv_text(236 - text_w(&FONT_S, val), y + 2, &FONT_S, val, dim ? C_DIM : C_HI);
}

static void draw(void)
{
    char t[40], nm[AN1X_NAME_LEN + 1], name[24], val[24];
    uint32_t now = plat_ms();
    int i;
    /* header: voice, or a message for a moment */
    cv_begin(240, 32, C_BLACK);
    if (now < ui.msg_until) {
        int32_t x = cv_text(8, 6, &FONT_B, ui.msg[0], C_WHITE);
        cv_text(x + 8, 6, &FONT_B, ui.msg[1], C_HI);
    } else {
        uint32_t idx = ui.view == V_STORE ? (uint32_t)ui.store_to : ui.sel_pend >= 0 ? (uint32_t)ui.sel_pend : set.voice;
        voice_label(idx, t);
        int32_t x = cv_text(8, 6, &FONT_B, t, ui.view == V_STORE ? C_WHITE : C_HI);
        if (ui.view == V_STORE && idx != set.voice) {
            if (slot_used(idx)) { an1x_voice_t *p = (an1x_voice_t *)plat_data(slot_off(idx)); an1x_voice_name(p, nm); }
            else memcpy(nm, "(empty)", 8);
        } else {
            an1x_voice_name(&vbuf[vcur], nm);
        }
        x = cv_text(x + 8, 6, &FONT_B, nm, C_WHITE);
        if (ui.vdirty && ui.view != V_STORE) cv_text(x + 2, 6, &FONT_B, "*", C_HI);
        if (FM1B_BLE) cv_text(212, 10, &FONT_XS, "BLE", plat_ble_connected() ? C_HI : C_DIM);
    }
    cv_blit(0, 0);
    /* title strip */
    cv_begin(240, 20, C_BLACK);
    if (ui.list) {
        if (ui.lp == LP_INIT) fm1anx_snprintf(t, sizeof t, "%s", ui.ask_init == 1 ? "RESET PATCH?  REC yes, HOME no" : "INIT  (REC: again)");
        else if (ui.lp == LP_RANDOM) fm1anx_snprintf(t, sizeof t, "RANDOMIZE  REC new, HOME undo");
        else fm1anx_snprintf(t, sizeof t, "PRESET  bank %c   OCT-/+ bank", ui.lbank ? 'B' : 'A');
    }
    else if (ui.view == V_EDIT) fm1anx_ui_title(&ui.m, t, sizeof t);
    else if (ui.view == V_STORE) memcpy(t, "STORE: PRESET picks, SAVE", 26);
    else {
        memcpy(t, ui.qhalf ? "QUICK  knob 5-8  " : "QUICK  knob 1-4  ", 18);
        text_cat(t, ui.m.target == FM1ANX_EDIT_S2 ? "S2" : ui.m.target == FM1ANX_EDIT_BOTH ? "S1+2" : "S1");
    }
    cv_text(4, 3, &FONT_S, t, C_WHITE);
    cv_rect(0, 19, 240, 1, C_LINE);
    cv_blit(0, 34);
    if (ui.list) {                       /* the PRESET list: 6 rows, the cursor on the third */
        for (int band = 0; band < 2; band++) {
            cv_begin(240, 80, C_BLACK);
            for (i = 0; i < (band ? 2 : 4); i++) {
                int lp = ui.lp - 2 + band * 4 + i, y = i * 20, cur = lp == ui.lp;
                if (lp < LP_RANDOM || lp >= bank_n(ui.lbank)) continue;
                if (lp == LP_RANDOM) memcpy(name, "RANDOMIZE", 10);
                else if (lp == LP_INIT) memcpy(name, "INIT", 5);
                else {
                    uint32_t idx = idx_of(ui.lbank, lp);
                    voice_label(idx, name);
                    name[4] = ' ';
                    if (slot_used(idx)) an1x_voice_name((const an1x_voice_t *)plat_data(slot_off(idx)), name + 5);
                    else memcpy(name + 5, "(empty)", 8);
                }
                if (cur) cv_rect(0, y, 240, 20, C_HI);
                cv_text(10, y + 2, &FONT_S, name, cur ? C_BLACK : (lp >= 0 && idx_of(ui.lbank, lp) == set.voice) ? C_WHITE : C_AMB);
            }
            if (band) {
                int32_t x0 = 30, w = 180, px = x0 + ui.morph_i * w / 64;
                cv_text(4, 62, &FONT_XS, "S1", ui.morph_i == 0 ? C_HI : C_GRAY);
                cv_text(220, 62, &FONT_XS, "S2", ui.morph_i == 64 ? C_HI : C_GRAY);
                cv_rect(x0, 67, w, 2, C_LINE);
                cv_rect(px - 2, 62, 5, 12, C_HI);
            }
            cv_blit(0, band ? 140 : 56);
        }
        goto footer;
    }
    /* the 4 settings on K1-K4 */
    cv_begin(240, 80, C_BLACK);
    for (i = 0; i < 4; i++) {
        if (ui.view == V_EDIT) {
            fm1anx_ui_label(&ui.m, ui.m.half * 4 + i, name, val, 24);
        } else {
            int prm, depth; const char *n = 0;
            int q = ui.qhalf * 4 + i;
            fm1anx_perf_knob_info(&pf, q, &prm, &depth, &n);
            fm1anx_snprintf(name, sizeof name, "%s", n ? n : "--");
            int_text(set.quick[q], val);
        }
        row(i * 20, name, val, i, 0);
    }
    cv_blit(0, 56);
    /* the other half, dim; then the scene morph */
    cv_begin(240, 80, C_BLACK);
    if (ui.view == V_EDIT) {
        for (i = 0; i < 4; i++) {
            fm1anx_ui_label(&ui.m, (ui.m.half ^ 1) * 4 + i, name, val, 24);
            cv_text(26, i * 14 + 2, &FONT_XS, name, C_DIM);
            cv_text(236 - text_w(&FONT_XS, val), i * 14 + 2, &FONT_XS, val, C_DIM);
        }
    }
    {
        int32_t x0 = 30, w = 180, px = x0 + ui.morph_i * w / 64;
        cv_text(4, 62, &FONT_XS, "S1", ui.morph_i == 0 ? C_HI : C_GRAY);
        cv_text(220, 62, &FONT_XS, "S2", ui.morph_i == 64 ? C_HI : C_GRAY);
        cv_rect(x0, 67, w, 2, C_LINE);
        cv_rect(px - 2, 62, 5, 12, C_HI);
    }
    cv_blit(0, 140);
footer:
    /* footer: octave, tempo, arp, level */
    cv_begin(240, 18, C_BLACK);
    {
        const uint8_t *c = vbuf[vcur].common;
        int tempo = (c[0x10] << 7) | c[0x11];
        int32_t x;
        t[0] = 'O'; t[1] = 'C'; t[2] = 'T'; t[3] = ' '; t[4] = set.octave < 0 ? '-' : '+';
        t[5] = (char)('0' + (set.octave < 0 ? -set.octave : set.octave)); t[6] = 0;
        x = cv_text(4, 3, &FONT_XS, t, C_GRAY);
        if (tempo >= 40 && tempo <= 240) fm1anx_snprintf(t, sizeof t, "%d BPM", tempo); else fm1anx_snprintf(t, sizeof t, "MIDI CLK");
        x = cv_text(x + 12, 3, &FONT_XS, t, C_GRAY);
        x = cv_text(x + 12, 3, &FONT_XS, (c[0x50] & 1u) ? ((c[0x51] & 1u) ? "SEQ ON" : "ARP ON") : "ARP OFF",
                    (c[0x50] & 1u) ? C_HI : C_DIM);
        {
            int32_t lv = peak_q * 50 / 1000;
            cv_rect(186, 6, 50, 6, C_LINE);
            cv_rect(186, 6, lv > 50 ? 50 : lv, 6, peak_q >= 990 ? C_WHITE : C_HI);
        }
    }
    cv_blit(0, 222);
}

static void speak(void)                  /* a screen reader that has just started listening hears the screen */
{
    char t[96], nm[AN1X_NAME_LEN + 1], v[6];
    if (ann_on() && ann_where()) {
        voice_label(set.voice, v);
        an1x_voice_name(&vbuf[vcur], nm);
        t[0] = 0; text_cat(t, APP_NAME ". "); text_cat(t, v); text_cat(t, " "); text_cat(t, nm);
        ann_say(t, 0, ANN_NOW);
    }
    ann_tick(plat_ms());
}

void app_ui_init(void)
{
    touch_on(1);
    lcd_fill(0, 0, 240, 240, C_BLACK);
    ui.sel_pend = -1;
    ui.view = V_HOME;
    ui.redraw = 1;
}

void app_frame(void)
{
    static int32_t last_peak;
    static uint32_t last_ble;
    uint32_t now = plat_ms();
    input();
    sysex_poll();
    speak();
    if (set_changed_at && now - set_changed_at > 3000u) {   /* settings kept a while after the last change */
        set_changed_at = 0;
        plat_store_save(OBJ_SETTINGS, &set, sizeof set);
    }
    if ((peak_q >> 5) != (last_peak >> 5)) { last_peak = peak_q; ui.redraw = 1; }
    if ((uint32_t)plat_ble_connected() != last_ble) { last_ble = (uint32_t)plat_ble_connected(); ui.redraw = 1; }
    if (ui.msg_until && now >= ui.msg_until) { ui.msg_until = 0; ui.redraw = 1; }
    if (ui.redraw) { ui.redraw = 0; draw(); }
}

/* ------------------------------------------------------------ companion --- */
int app_file_busy(void) { return 0; }
void app_file_changed(uint32_t obj)
{
    if (obj != OBJ_SETTINGS) return;
    settings_load();
    ui.redraw = 1;
}

#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{
    if (!strcmp(what, "octave")) *got = set.octave;
    else if (!strcmp(what, "voice")) *got = set.voice;
    else if (!strcmp(what, "vdirty")) *got = ui.vdirty;
    else if (!strcmp(what, "view")) *got = ui.view;
    else if (!strcmp(what, "page")) *got = ui.m.btn * 100 + ui.m.page * 10 + ui.m.half;
    else if (!strcmp(what, "target")) *got = ui.m.target;
    else if (!strcmp(what, "morph")) *got = ui.morph_i;
    else if (!strcmp(what, "sound")) *got = peak_q > 20;
    else if (!strcmp(what, "cutoff")) *got = vbuf[vcur].scene[0][AN1X_S_VCF_CUTOFF];
    else if (!strcmp(what, "arp")) *got = vbuf[vcur].common[0x50] & 1;
    else if (!strcmp(what, "used0")) *got = slot_used(0);
    else if (!strcmp(what, "voices")) *got = eng.nvoices;
    else if (!strcmp(what, "list")) *got = ui.list ? ui.lp : -99;
    else if (!strcmp(what, "lbank")) *got = ui.lbank;
    else if (!strcmp(what, "pitch")) *got = vbuf[vcur].scene[0][AN1X_S_VCO1 + AN1X_VCO_PITCH];
    else if (!strcmp(what, "asked")) *got = ui.ask_init;
    else if (!strncmp(what, "sum.", 4)) {         /* sum.N: a checksum of voice slot N as stored (host SysEx tests) */
        int n = atoi(what + 4);
        const uint8_t *p = n >= 0 && n < (int)(BANK_A_N + BANK_B_N) ? plat_data(slot_off((uint32_t)n)) : 0;
        uint32_t h = 0;
        if (!p) return 0;
        for (uint32_t i = 0; i < offsetof(an1x_voice_t, have); i++) h = h * 31u + p[i];
        *got = (int)(h & 0x7FFFFFFFu);
    }
    else return 0;
    return 1;
}
#endif

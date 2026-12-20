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
#include "an1x_presets.h"
#include "fm1anx_fmt.h"
#include "fastmath.h"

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
static uint8_t two_cores;                /* the second core renders the odd voices */
static int run2(void (*fn)(uint32_t), uint32_t arg) { return plat_cpu2_on() && plat_cpu2_run(fn, arg); }
static int wait2(void) { return plat_cpu2_wait(); }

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
/* program change: bank select 0 (MSB and LSB 0) = bank A 1-128, anything else = bank B 1-64 */
static volatile uint8_t bank_msb, bank_lsb;
static volatile int pc_req;              /* 1 + voice index, for the main loop */
/* receive channels (system 00 00 08 / 09, as the AN1x): when they differ, a dual / split voice plays its
 * scene-1 layer from channel 1 and scene 2 from channel 2; 0xFF = omni (both layers from any channel) */
static volatile uint8_t rcv_ch[2] = { 0xFFu, 0xFFu };

static void midi_in(void)                /* render: every packet that came in (SysEx comes by app_sysex_byte) */
{
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = (pkt >> 24) & 0x7Fu;
        if (st < 0xF0u) {
            uint8_t ch = (uint8_t)(st & 15u), r0 = rcv_ch[0], r1 = rcv_ch[1];
            eng.layer_only = (int8_t)(r0 == r1 || r0 > 15u || r1 > 15u ? -1 : ch == r0 ? 0 : ch == r1 ? 1 : -1);
        }
        switch (st & 0xF0u) {            /* omni */
        case 0x90: if (d2) { fm1anx_perf_note_on(&pf, (int)d1, (int)d2); break; } /* fall through */
        case 0x80: fm1anx_perf_note_off(&pf, (int)d1); break;
        case 0xB0:
            if (d1 == 0u) bank_msb = (uint8_t)d2;
            else if (d1 == 32u) bank_lsb = (uint8_t)d2;
            else fm1anx_perf_cc(&pf, (int)d1, (int)d2);
            break;
        case 0xC0: pc_req = (int)(((bank_msb | bank_lsb) ? BANK_A_N : 0u) + d1) + 1; break;   /* the main loop loads it */
        case 0xD0: fm1anx_perf_aftertouch(&pf, (int)d1); break;
        case 0xE0: fm1anx_perf_pitchbend(&pf, (int)(d1 | d2 << 7)); break;
        case 0xF0:
            if (st == 0xF8u) fm1anx_perf_clock(&pf);
            else if (st == 0xFAu || st == 0xFBu) fm1anx_perf_start(&pf);
            else if (st == 0xFCu) fm1anx_perf_stop(&pf);
            break;
        }
        if (port != PORT_USB) {          /* SysEx over Bluetooth or the jack: its packets' bytes into the same ring */
            uint32_t cin = pkt & 0x0Fu, nb = cin == 0x4u || cin == 0x7u ? 3u : cin == 0x6u ? 2u : cin == 0x5u ? 1u : 0u;
            for (uint32_t i = 0; i < nb; i++) app_sysex_byte((uint8_t)(pkt >> (8u + 8u * i)));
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
    if (overload) {                      /* shed a voice (10 -> 5 at most): a dropped voice beats a dropout */
        overload = 0;
        if (eng.nvoices > 5) { eng.nvoices--; eng.voice[eng.nvoices].note = -1; eng.voice[eng.nvoices].gate = 0; }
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
    else if (!(idx < AN1X_PRESETS && an1x_preset((int)idx, dst))) an1x_voice_init(dst);   /* bank A: the built-in voices */
}

/* a slot's name: what is stored there, else the built-in voice, else empty */
static void slot_name(uint32_t idx, char nm[AN1X_NAME_LEN + 1])
{
    static an1x_voice_t v;
    if (slot_used(idx)) an1x_voice_name((const an1x_voice_t *)plat_data(slot_off(idx)), nm);
    else if (idx < AN1X_PRESETS && an1x_preset((int)idx, &v)) an1x_voice_name(&v, nm);
    else memcpy(nm, "(empty)", 8);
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
    uint8_t qfollow;                     /* a voice was handed to the render: the QUICK knobs follow it once it took it */
    int8_t meter_slot, meter_n;          /* the knob last turned (slot 0-7, pot 0-3): its value on the key lights */
    uint8_t meter_quick;
    uint32_t meter_t;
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

/* the QUICK knobs start where the voice is: a knob that controls a setting directly (matrix depth 0) shows that
 * setting's value in the edited scene, any other one the centre. Nothing is sent: a knob acts when it is turned */
static const int8_t MX_OFF[46] = { -1, -1, -1, -1, 0x03, 0x04, 0x07, -1, 0x0C, -1, 0x10, 0x11, 0x14, 0x18, 0x19,
    0x1A, 0x1B, 0x1C, -1, 0x21, 0x22, 0x23, 0x24, 0x25, -1, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x31,
    0x33, 0x34, -1, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x41, 0x42 };
static void quick_follow(void)
{
    const an1x_voice_t *v = &vbuf[vcur];
    int sc = ui.m.target == FM1ANX_EDIT_S2 ? 1 : 0;
    for (int q = 0; q < 8; q++) {
        int prm = 0, depth = 1;
        const char *n = 0;
        set.quick[q] = 64;
        if (fm1anx_perf_knob_info(&pf, q + 1, &prm, &depth, &n) && depth == 0 && prm > 0 && prm < 46 && MX_OFF[prm] >= 0)
            set.quick[q] = v->scene[sc][MX_OFF[prm]];
    }
}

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
    ui.qfollow = 1;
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
    ui.qfollow = 1;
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

/* the answer to every AN1x message, so a loader page can show what landed (and where it went wrong):
 *   F0 7D 41 4E 58 kind nn code F7   ("ANX"; 7D: the ID for non-commercial use)
 *   kind 1 user voice stored in slot nn (0-127 bank A, then B), 2 pattern nn stored, 3 edit buffer, 0x7E too fast,
 *   0x7F refused: code = the parser's result (1 not AN1x, 2 truncated, 3 checksum, 4 size, 5 address), 6 no slot,
 *   7 flash */
static void sysex_ack(int kind, int nn, int code)
{
    uint8_t m[9] = {0xF0, 0x7D, 0x41, 0x4E, 0x58, (uint8_t)(kind & 127), (uint8_t)(nn & 127), (uint8_t)(code & 127), 0xF7};
    plat_midi_send(0x04u | (uint32_t)m[0] << 8 | (uint32_t)m[1] << 16 | (uint32_t)m[2] << 24, TO_USB);
    plat_midi_send(0x04u | (uint32_t)m[3] << 8 | (uint32_t)m[4] << 16 | (uint32_t)m[5] << 24, TO_USB);
    plat_midi_send(0x07u | (uint32_t)m[6] << 8 | (uint32_t)m[7] << 16 | (uint32_t)m[8] << 24, TO_USB);
}

static uint32_t sx_in_bytes, sx_ok, sx_bad;      /* for the screen and the host checks */

/* SysEx out (bulk dumps an editor asked for): one message at a time, a few packets a frame */
static uint8_t sx_out[AN1X_SYSEX_MAX];
static uint32_t sx_out_n, sx_out_i;
static int16_t sx_req[130];              /* requests waiting: 0..127 user voice, 200+k current-buffer block, 300+nn pattern */
static uint32_t sx_req_n;
static uint32_t sx_sent;                 /* messages sent, for the host checks */

static void sx_out_drain(void)
{
    for (int k = 0; k < 96 && sx_out_i < sx_out_n; k++) {
        uint32_t left = sx_out_n - sx_out_i, nb = left > 3u ? 3u : left, cin;
        uint32_t pkt = 0;
        cin = left > 3u ? 0x4u : nb == 3u ? 0x7u : nb == 2u ? 0x6u : 0x5u;
        for (uint32_t i = 0; i < nb; i++) pkt |= (uint32_t)sx_out[sx_out_i + i] << (8u + 8u * i);
        plat_midi_send(pkt | cin, TO_USB);
        sx_out_i += nb;
    }
}

static void fe_encode(uint8_t *dst, const uint8_t *fe)   /* Free EG: 2 bytes a step, as the AN1x sends it */
{
    for (int i = 0; i < AN1X_FREEEG_SIZE; i++) { dst[2 * i] = (uint8_t)(fe[i] >> 7); dst[2 * i + 1] = fe[i] & 127u; }
}

static void sx_reply_next(void)          /* the next waiting request, once the last one is out */
{
    static uint8_t d[AN1X_USER_VOICE_SYSEX_SIZE];
    static an1x_voice_t v;
    if (sx_out_i < sx_out_n || !sx_req_n) return;
    int r = sx_req[0];
    for (uint32_t i = 1; i < sx_req_n; i++) sx_req[i - 1] = sx_req[i];
    sx_req_n--;
    size_t n = 0;
    if (r >= 0 && r < 128) {             /* user voice nn: bank A as stored (or built in) */
        uint32_t o = 0;
        slot_read((uint32_t)r, &v);
        memcpy(d, v.common, AN1X_COMMON_SIZE); o += AN1X_COMMON_SIZE;
        fe_encode(d + o, v.free_eg); o += AN1X_FREEEG_SYSEX_SIZE;
        memcpy(d + o, v.scene[0], AN1X_SCENE_SIZE); o += AN1X_SCENE_SIZE;
        memcpy(d + o, v.scene[1], AN1X_SCENE_SIZE); o += AN1X_SCENE_SIZE;
        memcpy(d + o, v.seq, AN1X_SEQ_SIZE); o += AN1X_SEQ_SIZE;
        n = an1x_sysex_build_bulk(0, 0x11, (uint8_t)r, 0, d, (uint16_t)o, sx_out, sizeof sx_out);
    } else if (r >= 200 && r < 205) {    /* the edit buffer's blocks: common, SEQ, scene 1, scene 2, Free EG */
        const an1x_voice_t *c = &vbuf[vcur];
        static const uint8_t AM[5] = {0x00, 0x0E, 0x10, 0x11, 0x12};
        int k = r - 200;
        if (k == 0) n = an1x_sysex_build_bulk(0, 0x10, 0x00, 0, c->common, AN1X_COMMON_SIZE, sx_out, sizeof sx_out);
        else if (k == 1) n = an1x_sysex_build_bulk(0, 0x10, 0x0E, 0, c->seq, AN1X_SEQ_SIZE, sx_out, sizeof sx_out);
        else if (k < 4) n = an1x_sysex_build_bulk(0, 0x10, AM[k], 0, c->scene[k - 2], AN1X_SCENE_SIZE, sx_out, sizeof sx_out);
        else { fe_encode(d, c->free_eg); n = an1x_sysex_build_bulk(0, 0x10, 0x12, 0, d, AN1X_FREEEG_SYSEX_SIZE, sx_out, sizeof sx_out); }
    } else if (r >= 300 && r < 428) {    /* user pattern nn */
        const uint8_t *p = plat_data(PAT_OFF + (uint32_t)(r - 300) * AN1X_SEQ_SIZE);
        if (p) {
            for (int i = 0; i < AN1X_SEQ_SIZE; i++) d[i] = p[i] > 127u ? 0u : p[i];
            n = an1x_sysex_build_bulk(0, 0x01, (uint8_t)(r - 300), 0, d, AN1X_SEQ_SIZE, sx_out, sizeof sx_out);
        }
    }
    sx_out_n = (uint32_t)n;
    sx_out_i = 0;
    if (n) sx_sent++;
}

static void sx_request(int r)
{
    if (sx_req_n < sizeof sx_req / sizeof sx_req[0]) sx_req[sx_req_n++] = (int16_t)r;
}

/* a dump request F0 43 2n 5C AH AM AL F7, as an editor (AN1xEdit) sends it; and the identity request
 * F0 7E xx 06 01 F7, answered as an AN1x (Data List: family 41, device 1A 02, level 7E) */
static void sx_handle_request(const uint8_t *m, size_t len)
{
    if (len == 6u && m[1] == 0x7Eu && m[3] == 0x06u && m[4] == 0x01u) {
        static const uint8_t ID[15] = {0xF0, 0x7E, 0x7F, 0x06, 0x02, 0x43, 0x00, 0x41, 0x1A, 0x02, 0x00, 0x00, 0x00, 0x7E, 0xF7};
        if (sx_out_i >= sx_out_n) { memcpy(sx_out, ID, sizeof ID); sx_out_n = sizeof ID; sx_out_i = 0; sx_sent++; }
        return;
    }
    if (len != 8u || m[1] != 0x43u || (m[2] & 0xF0u) != 0x20u || m[3] != AN1X_MODEL_ID) return;
    uint8_t ah = m[4], am = m[5];
    if (ah == 0x11u) sx_request(am & 127);
    else if (ah == 0x01u) sx_request(300 + (am & 127));
    else if (ah == 0x10u) {
        if (am == 0x00u) sx_request(200);
        else if (am == 0x0Eu) sx_request(201);
        else if (am == 0x10u) sx_request(202);
        else if (am == 0x11u) sx_request(203);
        else if (am == 0x12u) sx_request(204);
        else if (am == 0x7Fu) for (int k = 0; k < 5; k++) sx_request(200 + k);   /* the whole edit buffer */
    }
}

static void sysex_poll(void)
{
    static const char *const ERR[] = {"OK", "NOT AN1X", "CUT SHORT", "CHECKSUM", "WRONG SIZE", "ADDRESS ?"};
    an1x_sysex_info_t info;
    int budget = 4096;
    if (anx_sx_over) { anx_sx_over = 0; app_say("SYSEX", "TOO FAST"); sysex_ack(0x7E, 0, 0); }
    while (anx_sx_r != anx_sx_w && budget--) {
        uint8_t b = anx_sx_ring[anx_sx_r % ANX_SX_RING];
        if (b == 0xF0u) memcpy(&anx_sx_voice, &vbuf[vcur], sizeof anx_sx_voice);   /* parts not sent stay as they are */
        anx_sx_r++;
        sx_in_bytes++;
        if (!an1x_sysex_rx_byte(&anx_sx_rx, b, &anx_sx_voice, &info)) {
            if (b == 0xF7u) sx_handle_request(anx_sx_buf, anx_sx_rx.len);
            continue;
        }
        if ((anx_sx_buf[2] & 0xF0u) == 0x10u) {          /* a parameter change (an editor's knob): quietly */
            if (anx_sx_buf[4] == 0u && anx_sx_buf[5] == 0u && (anx_sx_buf[6] == 8u || anx_sx_buf[6] == 9u))
                rcv_ch[anx_sx_buf[6] - 8u] = anx_sx_buf[7];      /* system: receive channel 1 / 2 (demo songs) */
            if (info.result == AN1X_OK && info.updated) {
                memcpy(&vbuf[vcur], &anx_sx_voice, sizeof anx_sx_voice);
                post(AEV_REFRESH, 0, 0, 0.f);
                ui.vdirty = 1;
                ui.redraw = 1;
            }
            continue;
        }
        if (info.result != AN1X_OK && anx_sx_rx.len > 9 && anx_sx_buf[1] == 0x43u && (anx_sx_buf[2] & 0xF0u) == 0x00u
            && anx_sx_buf[3] == AN1X_MODEL_ID && anx_sx_buf[6] == 0u && anx_sx_buf[7] == 0u && anx_sx_buf[8] == 0u) {
            sysex_ack(4, 0, 0);                          /* an AN1x system bulk (a full backup starts with one): not used */
            continue;
        }
        if (info.result != AN1X_OK) {
            if (info.result == AN1X_ERR_NOT_AN1X) continue;        /* other gear's SysEx: not ours, no word */
            sx_bad++;
            app_say("SYSEX", info.result < 6 ? ERR[info.result] : "ERROR");
            sysex_ack(0x7F, info.user_voice >= 0 ? info.user_voice : 0, info.result);
            continue;
        }
        if (info.user_pattern >= 0) {
            if (flash_write(PAT_OFF + (uint32_t)info.user_pattern * AN1X_SEQ_SIZE, info.data, AN1X_SEQ_SIZE) == 0) {
                char t[8] = "P"; int_text(info.user_pattern + 1, t + 1);
                app_say("PATTERN IN", t);
                sx_ok++;
                sysex_ack(2, info.user_pattern, 0);
            } else { sx_bad++; app_say("SYSEX", "FLASH ERR"); sysex_ack(0x7F, info.user_pattern, 7); }
        } else if (info.user_voice >= 0) {
            uint32_t bank0 = set.voice < BANK_A_N ? 0u : BANK_A_N, nmax = bank0 ? BANK_B_N : BANK_A_N, idx;
            char t[6], nm[AN1X_NAME_LEN + 1];
            if ((uint32_t)info.user_voice >= nmax) { sx_bad++; app_say("SYSEX", "NO SLOT IN B"); sysex_ack(0x7F, info.user_voice, 6); continue; }
            idx = bank0 + (uint32_t)info.user_voice;
            anx_sx_voice.have |= info.updated;
            if (flash_write(slot_off(idx), &anx_sx_voice, sizeof anx_sx_voice)) {
                sx_bad++; app_say("SYSEX", "FLASH ERR"); sysex_ack(0x7F, info.user_voice, 7); continue;
            }
            voice_label(idx, t);
            an1x_voice_name(&anx_sx_voice, nm);
            app_say(t, nm);
            sx_ok++;
            sysex_ack(1, (int)idx & 127, idx >= BANK_A_N);
            if (idx == set.voice && !ui.vdirty && render_has_taken()) voice_load(idx);
        } else if (info.updated) {       /* the current buffer: straight into the edit buffer */
            memcpy(&vbuf[vcur], &anx_sx_voice, sizeof anx_sx_voice);
            post(AEV_REFRESH, 0, 0, 0.f);
            ui.vdirty = 1;
            sx_ok++;
            app_say("SYSEX", "EDIT BUF");
            sysex_ack(3, 0, info.updated);
        }
    }
}

int fm1anx_ble_off(void) { return set.ble_off; }

static void settings_defaults(void)
{
    memset(&set, 0, sizeof set);
    set.magic = SET_MAGIC;
    for (int k = 0; k < 8; k++) set.quick[k] = 64;
}

static void settings_load(void)
{
    if (plat_store_load(OBJ_SETTINGS, &set, sizeof set) != (int)sizeof set || set.magic != SET_MAGIC ||
        set.octave < -2 || set.octave > 2 || set.ble_off > 1u || set.voice >= BANK_A_N + BANK_B_N)
        settings_defaults();
    for (int k = 0; k < 8; k++) if (set.quick[k] > 127u) set.quick[k] = 64;
}

void app_init(void)
{
    settings_load();
    fm1anx_init(&eng, APP_SR, FM1ANX_MAX_VOICES);
    if (plat_cpu2_set(1) == 0) { two_cores = 1; fm1anx_set_worker(&eng, run2, wait2); }   /* else one core */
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
    quick_follow();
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
            ui.qfollow = 1;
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

static int key_meter(uint32_t now, uint32_t *bright, uint32_t *mid, uint32_t *dim);

/* step SEQ: the first 16 keys are the 16 steps (as the AN1x's Knob Event view): a step with a note lit by its velocity
 * (loud bright, soft mid), a rest dim, past the pattern's length dark; the step playing flashes */
static void seq_lights(uint32_t *bright, uint32_t *mid, uint32_t *dim)
{
    const uint8_t *q = pf.cur_pat ? pf.cur_pat : vbuf[vcur].seq;
    int len = pf.seq_len >= 1 && pf.seq_len <= 16 ? pf.seq_len : 16;
    for (int i = 0; i < len; i++) {
        uint32_t b = 1u << i;
        int vel = q[22 + i];
        if (vel >= 90) *bright |= b; else if (vel > 0) *mid |= b; else *dim |= b;
    }
    if (pf.running && pf.t_now - pf.seq_at < 0.09) {   /* the step playing: a flash (dark if lit, bright if not) */
        uint32_t b = 1u << (pf.seq_cur & 15);
        if (*bright & b) *bright &= ~b; else *bright |= b;
    }
    *mid &= ~*bright; *dim &= ~(*bright | *mid);
}

/* the notes the arp / sequencer plays (the sounding voices) on the key lights, brighter with velocity; a note off
 * the 27 keys folds in by octaves and dims an octave a step: in range bright to mid, an octave off mid, further dim */
static void arp_lights(uint32_t *bright, uint32_t *mid, uint32_t *dim)
{
    int base = 53 + 12 * set.octave + pf.transpose;
    for (int i = 0; i < eng.nvoices; i++) {
        const fm1anx_voice_t *v = &eng.voice[i];
        if (!v->gate || v->note < 0) continue;
        int pos = v->note - base, d = 0;
        while (pos < 0) { pos += 12; d++; }
        while (pos >= NKEYS) { pos -= 12; d++; }
        float sc = v->velocity / 127.f - 0.4f * (float)d;
        uint32_t b = 1u << pos;
        if (sc > 0.62f) *bright |= b;
        else if (sc > 0.3f) *mid |= b;
        else *dim |= b;
    }
    *mid &= ~*bright; *dim &= ~(*bright | *mid);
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
            ui.meter_slot = (int8_t)slot; ui.meter_n = (int8_t)k; ui.meter_quick = 0; ui.meter_t = now | 1u;
            edited(fm1anx_ui_set(&ui.m, slot, fm1anx_ui_get(&ui.m, slot) + enc_step(&ui.m, slot, e)));
            {                            /* as the AN1x: a knob move goes out as its CC (USB and Bluetooth, channel 1) */
                fm1anx_slot_info_t k;
                int cc;
                if (fm1anx_ui_slot_info(&ui.m, slot, &k) && k.scene && !k.w2 && (cc = fm1anx_perf_cc_of(k.off)) > 0) {
                    int val = ui.m.target == FM1ANX_EDIT_S2 ? k.s2 : k.s1;
                    plat_midi_send(0x0Bu | 0xB0u << 8 | (uint32_t)cc << 16 | (uint32_t)(val & 127) << 24, TO_USB | TO_BLE);
                }
            }
        } else {                         /* HOME: QUICK = the AN1x's 8 assign knobs */
            int q = ui.qhalf * 4 + (int)k;
            ui.meter_slot = (int8_t)q; ui.meter_n = (int8_t)k; ui.meter_quick = 1; ui.meter_t = now | 1u;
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
        if (pf.beat_ph < 0.16f) lit ^= 1u << B_SEL;      /* SEL blinks on the beat (lit: it goes dark on the beat) */
        if (ui.view == V_HOME) lit |= 1u << B_HOME;
        if (ui.vdirty || ui.view == V_STORE) lit |= 1u << B_SAVE;
        if (vbuf[vcur].common[0x50] & 1u) lit |= 1u << B_PLAY;
        if (vbuf[vcur].common[0x51] & 1u) lit |= 1u << B_SEQ;
        if (vbuf[vcur].common[0x54]) lit |= 1u << B_REC;
        uint32_t kb = keys, km = 0, kd = 0;
        if (key_meter(now, &kb, &km, &kd)) kb |= keys;    /* a knob just turned: its value on the keys (played keys stay lit) */
        else if ((vbuf[vcur].common[0x50] & 1u) && (vbuf[vcur].common[0x51] & 1u)) seq_lights(&kb, &km, &kd);   /* step SEQ */
        else if (vbuf[vcur].common[0x50] & 1u) arp_lights(&kb, &km, &kd);   /* arp on: the notes it plays */
        plat_lights(lit, kb, ~lit & ((1u << NB) - 1u), kd, 1);
        plat_lights_mid(0, km & ~kb);
    }
}

void app_input_only(void) { input(); }

/* ------------------------------------------------------------------- draw --- */
/* The look: the AN1x's green backlit LCD on top (voice, scene, where you are), below it a 2027 soft-synth panel in
 * AN1x blue: the four settings as knobs with their modulation drawn live around them (Serum-like: the outer ring
 * spans how far the matrix / Free EG move it, a dot where it sounds now), scene 1 / scene 2 marks on every knob,
 * the other half as small knobs, the SCENE morph as a macro slider. */
#define LCD_BG   RGB(158, 196, 74)       /* the AN1x display's backlit green */
#define LCD_DIM  RGB(132, 168, 58)
#define LCD_INK  RGB(22, 38, 14)
#define PANEL    RGB(12, 18, 30)
#define TRACK    RGB(38, 52, 74)
#define AN_BLUE  RGB(46, 128, 230)       /* the AN1x's blue */
#define AN_LBLUE RGB(120, 188, 255)
#define MOD_GRN  RGB(150, 232, 96)
#define TXT      RGB(206, 220, 238)
#define TXT_DIM  RGB(104, 122, 148)
#define LED_RED  RGB(255, 60, 50)

/* the AN1x panel's colours per knob group / Edit matrix row label: box, its text, the knob ring */
static const struct { uint16_t bg, fg, ring; } k_grp_col[] = {
    [FM1ANX_GRP_SYNC]   = { RGB(58, 72, 88),    RGB(236, 240, 246), RGB(150, 172, 200) },   /* SYNC/FM: slate */
    [FM1ANX_GRP_PEG]    = { RGB(14, 14, 16),    RGB(236, 240, 246), RGB(210, 214, 222) },   /* PEG/LFO: black */
    [FM1ANX_GRP_VCO]    = { RGB(36, 50, 58),    RGB(70, 206, 150),  RGB(70, 206, 150) },    /* VCO1/2: teal type */
    [FM1ANX_GRP_VCF]    = { RGB(46, 186, 128),  RGB(16, 34, 30),    RGB(46, 196, 132) },    /* VCF, MIXER: green */
    [FM1ANX_GRP_VCA]    = { RGB(232, 228, 214), RGB(30, 30, 34),    RGB(232, 228, 214) },   /* VCA: cream */
    [FM1ANX_GRP_ASSIGN] = { RGB(196, 148, 82),  RGB(30, 24, 18),    RGB(214, 164, 92) },    /* ASSIGN: tan */
    [FM1ANX_GRP_MXV]    = { RGB(20, 26, 34),    RGB(80, 200, 130),  AN_BLUE },              /* VOICE rows: green */
    [FM1ANX_GRP_MXS]    = { RGB(20, 26, 34),    RGB(226, 140, 60),  RGB(226, 140, 60) },    /* SEQ / UTILITY: orange */
};
static uint16_t knob_ring = AN_BLUE;   /* the value ring of the page shown (its panel colour) */

static void dot(int32_t x, int32_t y, int32_t r, uint16_t c)
{
    for (int32_t j = -r; j <= r; j++)
        for (int32_t i = -r; i <= r; i++)
            if (i * i + j * j <= r * r + r) cv_pset(x + i, y + j, c);
}

/* an arc of the knob's 270-degree sweep, t0..t1 in 0..1 (0 = lower left, 1 = lower right), radius r, th pixels */
static void arc(int32_t cx, int32_t cy, int32_t r, int32_t th, float t0, float t1, uint16_t c)
{
    if (t1 < t0) { float x = t0; t0 = t1; t1 = x; }
    t0 = fm_clampf(t0, 0.f, 1.f); t1 = fm_clampf(t1, 0.f, 1.f);
    float steps = (t1 - t0) * 4.71f * (float)(r + th) * 1.6f + 1.f;
    for (int k = 0; k <= (int)steps; k++) {
        float a = 2.356f + (t0 + (t1 - t0) * (float)k / steps) * 4.712f;
        float cs = fm_cosf(a), sn = fm_sinf(a);
        for (int32_t w = 0; w < th; w++)
            cv_pset(cx + (int32_t)((float)(r + w) * cs + 0.5f), cy + (int32_t)((float)(r + w) * sn + 0.5f), c);
    }
}

static void arc_point(int32_t cx, int32_t cy, int32_t r, float t, int32_t *x, int32_t *y)
{
    float a = 2.356f + fm_clampf(t, 0.f, 1.f) * 4.712f;
    *x = cx + (int32_t)((float)r * fm_cosf(a) + 0.5f);
    *y = cy + (int32_t)((float)r * fm_sinf(a) + 0.5f);
}

static void text_center(int32_t cx, int32_t y, const felucca_font_t *f, const char *s, uint16_t c, int32_t maxw)
{
    char b[24];
    int n = 0;
    while (s[n] && n < 23) { b[n] = s[n]; n++; }
    b[n] = 0;
    while (n > 1 && text_w(f, b) > maxw) b[--n] = 0;   /* cut to fit the column */
    cv_text(cx - text_w(f, b) / 2, y, f, b, c);
}

/* the modulation seen on each big knob: the range it moved over lately (a slow decay), for the outer ring */
static struct { float lo, hi; int slot; } kmod[4];


static float knob_t(const fm1anx_slot_info_t *k, float v) { return k->hi > k->lo ? (v - (float)k->lo) / (float)(k->hi - k->lo) : 0.f; }

/* the live (sounding) value of a scene byte: the engine's scene after morph, matrix, Free EG and direct control */
static int live_of(const fm1anx_slot_info_t *k, float *v)
{
    if (!k->scene || k->w2 || k->list || k->off >= AN1X_S_MATRIX) return 0;
    *v = eng.s.v[k->off];
    if (eng.live_age) {                  /* what the newest voice uses: envelopes, LFOs, key tracking included */
        if (k->off == AN1X_S_VCF_CUTOFF) *v = eng.live_cutoff;
        else if (k->off == AN1X_S_VCO1 + AN1X_VCO_PW) *v = eng.live_pw[0];
        else if (k->off == AN1X_S_VCO2 + AN1X_VCO_PW) *v = eng.live_pw[1];
        else if (k->off == AN1X_S_SYNC_PITCH) *v = eng.live_sync;
    }
    return 1;
}

/* the knob last turned, on the 27 key lights for 1.5 s, the way the knob's ring shows it: mid = the set value (from
 * the left, or from the centre for a bipolar setting), bright = the value's key and where modulation has it now,
 * dim = the span modulation sweeps */
static int key_meter(uint32_t now, uint32_t *bright, uint32_t *mid, uint32_t *dim)
{
    if (!ui.meter_t || now - ui.meter_t > 1500u || ui.list) return 0;
    float t, t0 = 0.f, tl = -1.f, tlo = 0.f, thi = 0.f;
    if (ui.meter_quick || ui.view != V_EDIT) {
        if (ui.view == V_EDIT) return 0;
        t = set.quick[ui.meter_slot & 7] / 127.f;
    } else {
        fm1anx_slot_info_t k;
        if (!fm1anx_ui_slot_info(&ui.m, ui.meter_slot, &k)) return 0;
        float v = (float)(ui.m.target == FM1ANX_EDIT_S2 ? k.s2 : k.s1), live;
        t = knob_t(&k, v);
        if (k.bipolar) t0 = knob_t(&k, (float)k.center);
        if (live_of(&k, &live)) {
            tl = knob_t(&k, live);
            int n = ui.meter_n & 3;
            if (kmod[n].slot == ui.meter_slot && kmod[n].hi - kmod[n].lo > 0.6f) { tlo = knob_t(&k, kmod[n].lo); thi = knob_t(&k, kmod[n].hi); }
        }
    }
    int kv = (int)(fm_clampf(t, 0.f, 1.f) * (NKEYS - 1) + 0.5f), kc = (int)(fm_clampf(t0, 0.f, 1.f) * (NKEYS - 1) + 0.5f);
    uint32_t m = 0, d = 0, b = 1u << kv;
    for (int i = kc < kv ? kc : kv; i <= (kc < kv ? kv : kc); i++) m |= 1u << i;
    if (thi > tlo) {
        int a = (int)(fm_clampf(tlo, 0.f, 1.f) * (NKEYS - 1) + 0.5f), z = (int)(fm_clampf(thi, 0.f, 1.f) * (NKEYS - 1) + 0.5f);
        for (int i = a; i <= z; i++) d |= 1u << i;
        if (tl >= 0.f) b |= 1u << (int)(fm_clampf(tl, 0.f, 1.f) * (NKEYS - 1) + 0.5f);
    }
    *bright = b; *mid = m & ~b; *dim = d & ~m & ~b;
    return 1;
}

static void big_knob(int32_t cx, int32_t cy, int n, int slot, const char *label, const char *val, int has,
                     const fm1anx_slot_info_t *k, int quick_v)
{
    const int32_t R = 17;
    arc(cx, cy, R, 4, 0.f, 1.f, TRACK);
    if (has || quick_v >= 0) {
        float base = quick_v >= 0 ? (float)quick_v / 127.f
                   : knob_t(k, (float)(ui.m.target == FM1ANX_EDIT_S2 ? k->s2 : k->s1));
        float from = quick_v < 0 && k->bipolar ? knob_t(k, (float)k->center) : 0.f;
        arc(cx, cy, R, 4, from, base, knob_ring);
        if (quick_v < 0 && k->scene && !k->list && k->s1 != k->s2) {   /* what the scenes do: S1 blue .. S2 green, */
            int32_t x, y;                                                /* the morph between them white */
            float a = knob_t(k, (float)k->s1), b = knob_t(k, (float)k->s2), m = ui.morph_i / 64.f;
            arc(cx, cy, R + 6, 1, a < b ? a : b, a < b ? b : a, RGB(70, 92, 124));
            arc_point(cx, cy, R + 6, a, &x, &y); dot(x, y, 2, AN_LBLUE);
            arc_point(cx, cy, R + 6, b, &x, &y); dot(x, y, 2, MOD_GRN);
            arc_point(cx, cy, R + 6, a + (b - a) * m, &x, &y); dot(x, y, 1, RGB(255, 255, 255));
        }
        float live;
        if (quick_v < 0 && live_of(k, &live)) {         /* modulation: the ring and where it is now */
            if (kmod[n].slot != slot) { kmod[n].slot = slot; kmod[n].lo = kmod[n].hi = live; }
            kmod[n].lo = live < kmod[n].lo ? live : kmod[n].lo + (live - kmod[n].lo) * 0.03f;
            kmod[n].hi = live > kmod[n].hi ? live : kmod[n].hi + (live - kmod[n].hi) * 0.03f;
            if (kmod[n].hi - kmod[n].lo > 0.6f) arc(cx, cy, R + 8, 2, knob_t(k, kmod[n].lo), knob_t(k, kmod[n].hi), MOD_GRN);
            int32_t x, y;
            arc_point(cx, cy, R + 2, knob_t(k, live), &x, &y);
            dot(x, y, 2, kmod[n].hi - kmod[n].lo > 0.6f ? MOD_GRN : TXT);
        } else {
            int32_t x, y;
            arc_point(cx, cy, R + 2, base, &x, &y);
            dot(x, y, 2, TXT);
        }
        dot(cx, cy, 9, RGB(24, 34, 52));               /* the knob's cap */
        int32_t x, y;
        arc_point(cx, cy, 8, base, &x, &y);
        cv_line(cx, cy, x, y, AN_LBLUE);
    }
    text_center(cx, cy + 26, &FONT_XS, label, has || quick_v >= 0 ? TXT : TXT_DIM, 58);
    text_center(cx, cy + 41, &FONT_T, val, has || quick_v >= 0 ? AN_LBLUE : TXT_DIM, 58);
}

static void small_knob(int32_t cx, int32_t cy, const char *label, int has, const fm1anx_slot_info_t *k, int quick_v)
{
    arc(cx, cy, 8, 2, 0.f, 1.f, TRACK);
    if (has || quick_v >= 0) {
        float base = quick_v >= 0 ? (float)quick_v / 127.f : knob_t(k, (float)(ui.m.target == FM1ANX_EDIT_S2 ? k->s2 : k->s1));
        arc(cx, cy, 8, 2, quick_v < 0 && k->bipolar ? knob_t(k, (float)k->center) : 0.f, base, TXT_DIM);
    }
    text_center(cx, cy + 11, &FONT_T, label, TXT_DIM, 58);
}

static void draw_lcd(void)
{
    char t[44], nm[AN1X_NAME_LEN + 1];
    uint32_t now = plat_ms();
    cv_begin(240, 46, PANEL);
    cv_rect(4, 3, 232, 40, LCD_DIM);                  /* the LCD window, a lighter face inside its rim */
    cv_rect(5, 4, 230, 38, LCD_BG);
    if (now < ui.msg_until) {
        int32_t x = cv_text(10, 6, &FONT_B, ui.msg[0], LCD_INK);
        cv_text(x + 8, 6, &FONT_B, ui.msg[1], LCD_INK);
    } else {
        uint32_t idx = ui.view == V_STORE ? (uint32_t)ui.store_to : ui.sel_pend >= 0 ? (uint32_t)ui.sel_pend : set.voice;
        voice_label(idx, t);
        int32_t x = cv_text(10, 6, &FONT_B, t, LCD_INK);
        if (ui.view == V_STORE && idx != set.voice) {
            slot_name(idx, nm);
        } else {
            an1x_voice_name(&vbuf[vcur], nm);
        }
        x = cv_text(x + 8, 6, &FONT_B, nm, LCD_INK);
        if (ui.vdirty && ui.view != V_STORE) cv_text(x + 2, 6, &FONT_B, "*", LCD_INK);
    }
    /* the AN1x's SCENE 1 / SCENE 2 buttons: the one being edited filled */
    for (int s = 0; s < 2; s++) {
        int on = ui.m.target & (1 << s);
        int32_t x = 186 + s * 24;
        cv_rect(x, 6, 21, 15, LCD_INK);
        if (!on) cv_rect(x + 1, 7, 19, 13, LCD_BG);
        cv_text(x + 4, 6, &FONT_XS, s ? "S2" : "S1", on ? LCD_BG : LCD_INK);
    }
    /* second line: where you are */
    if (ui.list) {
        if (ui.lp == LP_INIT) fm1anx_snprintf(t, sizeof t, "%s", ui.ask_init == 1 ? "RESET PATCH?  REC yes  HOME no" : "INIT   REC: again");
        else if (ui.lp == LP_RANDOM) fm1anx_snprintf(t, sizeof t, "RANDOMIZE   REC new  HOME undo");
        else fm1anx_snprintf(t, sizeof t, "PRESET  bank %c   OCT-/+ bank", ui.lbank ? 'B' : 'A');
    } else if (ui.view == V_EDIT) fm1anx_ui_title(&ui.m, t, sizeof t);
    else if (ui.view == V_STORE) fm1anx_snprintf(t, sizeof t, "STORE   PRESET: slot   SAVE: write");
    else fm1anx_snprintf(t, sizeof t, "QUICK  assign knobs %s", ui.qhalf ? "5-8" : "1-4");
    cv_text(10, 24, &FONT_XS, t, LCD_INK);
    if (FM1B_BLE) cv_text(208, 24, &FONT_XS, "BLE", plat_ble_connected() ? LCD_INK : LCD_DIM);
    cv_blit(0, 0);
}

static void knob_label(int slot, char *name, char *val, int *has, fm1anx_slot_info_t *k, int *qv)
{
    *qv = -1;
    *has = 0;
    if (ui.view == V_EDIT) {
        *has = fm1anx_ui_slot_info(&ui.m, slot, k);
        fm1anx_ui_label(&ui.m, slot, name, val, 24);
        if (!*has) { name[0] = '-'; name[1] = '-'; name[2] = 0; val[0] = 0; }
    } else {                                           /* QUICK: the assign knobs, named after what they move */
        int prm, depth; const char *n = 0;
        int q = slot;
        fm1anx_perf_knob_info(&pf, q + 1, &prm, &depth, &n);   /* (knobs 1..8) */
        fm1anx_snprintf(name, 24, "%s", n ? n : "Knob");
        int_text(set.quick[q], val);
        *qv = set.quick[q];
    }
}

static void draw_knobs(void)
{
    char name[24], val[24];
    fm1anx_slot_info_t k;
    int has, qv, half = ui.view == V_EDIT ? ui.m.half : ui.qhalf;
    knob_ring = ui.view == V_EDIT ? k_grp_col[fm1anx_ui_group(&ui.m)].ring : k_grp_col[FM1ANX_GRP_ASSIGN].ring;
    cv_begin(240, 80, PANEL);
    for (int i = 0; i < 4; i++) {
        int slot = half * 4 + i;
        knob_label(slot, name, val, &has, &k, &qv);
        big_knob(30 + 60 * i, 24, i, slot + ui.m.btn * 100 + ui.m.page * 10 + ui.view * 1000, name, val, has, &k, qv);
    }
    cv_blit(0, 46);
}

/* where you are: the pages under the button pressed, in their panel colours (knob groups: the AN1x's group colours;
 * Edit matrix: VOICE rows green, SEQ orange), the one shown lit with its red LED; pressing the button again goes to
 * the next. Below: what the controls do here. */
static void panel_strip(void)
{
    int n = fm1anx_ui_page_count(ui.m.btn);
    if (n < 1) return;
    int32_t w = (228 - (n - 1) * 4) / n;
    for (int i = 0; i < n; i++) {
        int32_t x = 6 + i * (w + 4), y = 42;
        int g = fm1anx_ui_page_group(ui.m.btn, i), on = i == ui.m.page;
        uint16_t bg = k_grp_col[g].bg, fg = k_grp_col[g].fg;
        cv_rect(x, y, w, 15, on ? RGB(255, 255, 255) : PANEL);
        cv_rect(x + 1, y + 1, w - 2, 13, bg);
        int led = w >= 54;                               /* narrow tabs (FX's five): the border alone marks it */
        text_center(x + w / 2 + (led ? 4 : 0), y + 2, &FONT_T, fm1anx_ui_page_name(ui.m.btn, i), fg, w - (led ? 14 : 4));
        if (led) dot(x + 6, y + 7, 2, on ? LED_RED : RGB(60, 40, 40));
    }
    static const char *const bn[FM1ANX_BTN_COUNT] = { "FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "ARP" };
    char t[48];
    fm1anx_snprintf(t, sizeof t, "%s=PAGE  SELECT=%s", ui.m.btn >= 0 ? bn[ui.m.btn] : "", ui.m.half ? "1-4" : "5-8");   /* (text_center: 23 chars) */
    text_center(120, 61, &FONT_T, t, TXT_DIM, 228);
}

/* --- the VCF / MIXER / VCA pages draw what they set: the filter's response (with the live cutoff: FEG, LFO,
 * matrix) and the envelope's shape with where the last note's envelope is now */
extern float fm1anx_cut_range, fm1anx_cut_pivot;
static float cut_hz_ui(float v) { return 7.6f * fm_exp2f(fm1anx_cut_pivot * (10.5f / 127.f) + (v - fm1anx_cut_pivot) * (fm1anx_cut_range / 127.f)); }

static const fm1anx_voice_t *newest_voice(void)
{
    const fm1anx_voice_t *n = 0;
    for (int i = 0; i < eng.nvoices; i++) {
        const fm1anx_voice_t *v = &eng.voice[i];
        if (v->aeg.stage != 0 && (!n || v->age > n->age)) n = v;
    }
    return n;
}

static void graph_frame(int32_t x, int32_t y, int32_t w, int32_t h)
{
    cv_rect(x, y, w, h, RGB(16, 24, 38));
    cv_rect(x, y + h - 1, w, 1, TRACK);
}

static void filter_graph(int32_t x0, int32_t y0, int32_t w, int32_t h, uint16_t col)
{
    const uint8_t *sc = vbuf[vcur].scene[ui.m.target == FM1ANX_EDIT_S2 ? 1 : 0];
    int type = sc[AN1X_S_VCF_TYPE];
    float cut = eng.live_cutoff >= 0.f ? eng.live_cutoff : (float)sc[AN1X_S_VCF_CUTOFF];
    float fc = cut_hz_ui(cut), rr = ((float)sc[AN1X_S_RESONANCE] - 25.f) / 102.f;
    float q = rr > 0.f ? 0.7f + rr * rr * 14.f : 0.7f + rr * 1.5f;   /* resonance as a peak */
    float hpf = sc[AN1X_S_HPF_CUTOFF] ? cut_hz_ui(sc[AN1X_S_HPF_CUTOFF]) : 0.f;
    graph_frame(x0, y0, w, h);
    int32_t py = -1;
    for (int32_t i = 0; i < w; i++) {
        float f = 20.f * fm_exp2f((float)i / (float)(w - 1) * 9.97f);   /* 20 Hz .. 20 kHz */
        float x = f / fc, x2 = x * x, d = (1.f - x2) * (1.f - x2) + x2 / (q * q);
        float m2;
        switch (type) {
        case 0:  m2 = (1.f / d) / ((1.f - x2) * (1.f - x2) + x2 / 0.36f); break;   /* LPF24 */
        case 1:  m2 = (1.f / d) / (1.f + x2); break;                                /* LPF18 */
        case 2:  m2 = 1.f / d; break;                                               /* LPF12 */
        case 3:  m2 = (x2 / (q * q)) / d; break;                                    /* BPF */
        case 4:  m2 = x2 * x2 / d; break;                                           /* HPF12 */
        default: m2 = (1.f - x2) * (1.f - x2) / d + 1e-6f; break;                   /* BEF */
        }
        if (hpf > 0.f) { float xh = f / hpf; m2 *= xh * xh / (1.f + xh * xh); }
        float db = 10.f * fm_log2f(m2 + 1e-9f) * 0.30103f;
        int32_t y = y0 + (int32_t)((18.f - fm_clampf(db, -42.f, 18.f)) / 60.f * (float)(h - 2));
        if (py >= 0) cv_line(x0 + i - 1, py, x0 + i, y, col); else cv_rect(x0 + i, y, 1, 1, col);
        py = y;
    }
    {                                                  /* the cutoff's place */
        int32_t xc = x0 + (int32_t)(fm_log2f(fm_clampf(fc, 20.f, 20000.f) / 20.f) / 9.97f * (float)(w - 1));
        cv_rect(xc, y0 + 1, 1, h - 2, RGB(70, 92, 124));
    }
}

static void env_graph(int32_t x0, int32_t y0, int32_t w, int32_t h, int a_off, int feg, uint16_t col)
{
    const uint8_t *sc = vbuf[vcur].scene[ui.m.target == FM1ANX_EDIT_S2 ? 1 : 0];
    float A = sc[a_off], D = sc[a_off + 1], S = sc[a_off + 2] / 127.f, R = sc[a_off + 3];
    float wa = 4.f + A * 0.25f, wd = 4.f + D * 0.25f, wr = 4.f + R * 0.25f, ws = 18.f, tot = wa + wd + ws + wr;
    float k = (float)(w - 4) / tot;
    int32_t xa = x0 + 2, x1 = xa + (int32_t)(wa * k), x2 = x1 + (int32_t)(wd * k), x3 = x2 + (int32_t)(ws * k),
            x4 = x3 + (int32_t)(wr * k), yb = y0 + h - 3, yt = y0 + 2, ys = yb - (int32_t)(S * (float)(yb - yt));
    graph_frame(x0, y0, w, h);
    cv_line(xa, yb, x1, yt, col); cv_line(x1, yt, x2, ys, col); cv_line(x2, ys, x3, ys, col); cv_line(x3, ys, x4, yb, col);
    const fm1anx_voice_t *v = newest_voice();
    if (!v) return;
    const fm1anx_env_t *g = feg ? &v->feg : &v->aeg;
    float l = fm_clampf(g->level, 0.f, 1.f);
    int32_t px, py = yb - (int32_t)(l * (float)(yb - yt));
    switch (g->stage) {
    case 1:  px = xa + (int32_t)(l * (float)(x1 - xa)); break;
    case 2:  px = x1 + (int32_t)((S < 1.f ? (1.f - l) / (1.f - S) : 1.f) * (float)(x2 - x1)); break;
    case 3:  px = (x2 + x3) / 2; break;
    case 4:  px = x3 + (int32_t)((S > 0.01f ? 1.f - fm_clampf(l / S, 0.f, 1.f) : 1.f) * (float)(x4 - x3)); break;
    default: return;
    }
    dot(px, py, 2, RGB(255, 255, 255));
}

/* on the VCF / MIXER / VCA pages the graphs take the small knobs' row (the other half is a SELECT away) */
static int graph_page(void)
{
    if (ui.view != V_EDIT || ui.list || fm1anx_ui_is_matrix(&ui.m)) return 0;
    const char *n = fm1anx_ui_page_name(ui.m.btn, ui.m.page);
    if (n[0] == 'V' && n[1] == 'C' && n[2] == 'F') return 1;
    if (n[0] == 'M' && n[1] == 'I') return 2;
    if (n[0] == 'V' && n[1] == 'C' && n[2] == 'A') return 3;
    return 0;
}

static void draw_lower(void)
{
    char name[24], val[24];
    fm1anx_slot_info_t k;
    int has, qv, half = (ui.view == V_EDIT ? ui.m.half : ui.qhalf) ^ 1;
    cv_begin(240, 76, PANEL);
    cv_rect(8, 0, 224, 1, TRACK);
    int gp = graph_page();
    if (gp == 1) { filter_graph(6, 3, 112, 36, k_grp_col[FM1ANX_GRP_VCF].ring); env_graph(122, 3, 112, 36, AN1X_S_FEG_A, 1, k_grp_col[FM1ANX_GRP_VCF].ring); }
    else if (gp == 2) filter_graph(6, 3, 228, 36, k_grp_col[FM1ANX_GRP_VCF].ring);
    else if (gp == 3) env_graph(6, 3, 228, 36, AN1X_S_AEG_A, 0, k_grp_col[FM1ANX_GRP_VCA].ring);
    else for (int i = 0; i < 4; i++) {                 /* the other half, small */
        knob_label(half * 4 + i, name, val, &has, &k, &qv);
        small_knob(30 + 60 * i, 13, name, has, &k, qv);
    }
    if (ui.view == V_EDIT) panel_strip(); else {
    /* SCENE: the morph as a macro slider, scene 1 blue to scene 2 green */
    {
        int32_t x0 = 34, w = 172, px = x0 + ui.morph_i * w / 64;
        cv_text(6, 48, &FONT_XS, "S1", ui.morph_i == 0 ? AN_LBLUE : TXT_DIM);
        cv_text(214, 48, &FONT_XS, "S2", ui.morph_i == 64 ? MOD_GRN : TXT_DIM);
        cv_rect(x0, 54, w, 4, TRACK);
        for (int32_t x = x0; x < px; x++) {
            int32_t f = (x - x0) * 255 / (w ? w : 1);
            cv_rect(x, 54, 1, 4, RGB((46 * (255 - f) + 150 * f) / 255, (128 * (255 - f) + 232 * f) / 255,
                                     (230 * (255 - f) + 96 * f) / 255));
        }
        dot(px, 56, 5, TXT);
        text_center(120, 64, &FONT_T, "SCENE", TXT_DIM, 60);
    }
    }
    cv_blit(0, 128);
}

static void draw_list(void)
{
    char name[24];
    for (int band = 0; band < 2; band++) {
        cv_begin(240, band ? 76 : 80, PANEL);
        for (int i = 0; i < (band ? 3 : 4); i++) {
            int lp = ui.lp - 2 + band * 4 + i, y = i * 20, cur = lp == ui.lp;
            if (lp < LP_RANDOM || lp >= bank_n(ui.lbank)) continue;
            if (lp == LP_RANDOM) memcpy(name, "RANDOMIZE", 10);
            else if (lp == LP_INIT) memcpy(name, "INIT", 5);
            else {
                uint32_t idx = idx_of(ui.lbank, lp);
                voice_label(idx, name);
                name[4] = ' ';
                slot_name(idx, name + 5);
            }
            if (cur) { cv_rect(6, y + 1, 228, 18, AN_BLUE); cv_rect(6, y + 1, 3, 18, MOD_GRN); }
            cv_text(16, y + 2, &FONT_S, name, cur ? RGB(255, 255, 255)
                    : (lp >= 0 && idx_of(ui.lbank, lp) == set.voice) ? MOD_GRN : TXT);
        }
        cv_blit(0, band ? 128 : 46);
    }
}

static void draw_footer(void)
{
    char t[24];
    const uint8_t *c = vbuf[vcur].common;
    int tempo = (c[0x10] << 7) | c[0x11];
    int32_t x;
    cv_begin(240, 36, PANEL);
    t[0] = 'O'; t[1] = 'C'; t[2] = 'T'; t[3] = ' '; t[4] = set.octave < 0 ? '-' : '+';
    t[5] = (char)('0' + (set.octave < 0 ? -set.octave : set.octave)); t[6] = 0;
    x = cv_text(8, 18, &FONT_XS, t, TXT_DIM);
    if (tempo >= 40 && tempo <= 240) fm1anx_snprintf(t, sizeof t, "%d BPM", tempo); else fm1anx_snprintf(t, sizeof t, "MIDI CLK");
    x = cv_text(x + 12, 18, &FONT_XS, t, TXT_DIM);
    x = cv_text(x + 12, 18, &FONT_XS, (c[0x50] & 1u) ? ((c[0x51] & 1u) ? "SEQ" : "ARP") : "ARP", (c[0x50] & 1u) ? MOD_GRN : TXT_DIM);
    {                                                /* CPU load of the render (2C: two cores), dropouts since start */
        uint32_t cpu = plat_cpu_pct(), xr = plat_xruns();
        int on2 = two_cores && plat_cpu2_on();
        if (xr) fm1anx_snprintf(t, sizeof t, "%s%u%% X%u", on2 ? "" : "1C ", (unsigned)cpu, (unsigned)(xr > 999u ? 999u : xr));
        else if (on2) fm1anx_snprintf(t, sizeof t, "2C %u%%", (unsigned)cpu);
        else fm1anx_snprintf(t, sizeof t, "1C/%d %u%%", plat_cpu2_gave_up(), (unsigned)cpu);   /* why: plat.h plat_cpu2_gave_up */
        cv_text(x + 10, 18, &FONT_XS, t, cpu >= 85u || xr ? RGB(255, 90, 70) : TXT_DIM);
    }
    {
        int32_t lv = peak_q * 56 / 1000;
        cv_rect(176, 23, 56, 5, TRACK);
        cv_rect(176, 23, lv > 56 ? 56 : lv, 5, peak_q >= 990 ? RGB(255, 90, 70) : AN_BLUE);
    }
    cv_blit(0, 204);
}

static void draw(void)
{
    draw_lcd();
    if (ui.list) draw_list();
    else { draw_knobs(); draw_lower(); }
    draw_footer();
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
    if (ui.qfollow && render_has_taken()) { ui.qfollow = 0; quick_follow(); ui.redraw = 1; }
    sx_reply_next();
    sx_out_drain();
    if (pc_req && render_has_taken()) {                  /* program change */
        int idx = pc_req - 1;
        pc_req = 0;
        if (idx >= 0 && idx < (int)(BANK_A_N + BANK_B_N)) { if (ui.list) list_close(); voice_load((uint32_t)idx); }
    }
    if (set_changed_at && now - set_changed_at > 3000u) {   /* settings kept a while after the last change */
        set_changed_at = 0;
        plat_store_save(OBJ_SETTINGS, &set, sizeof set);
    }
    {                                                /* the footer alone: level, CPU load, dropouts */
        static uint32_t last_cpu = 999u, last_xr, last_fd;
        uint32_t cpu = plat_cpu_pct() / 5u, xr = plat_xruns();
        int fd = 0;
        if ((peak_q >> 5) != (last_peak >> 5)) { last_peak = peak_q; fd = 1; }
        if (cpu != last_cpu || xr != last_xr) { last_cpu = cpu; last_xr = xr; fd = 1; }
        if (fd && !ui.redraw && now - last_fd >= 40u) { last_fd = now; draw_footer(); }
    }
    if ((uint32_t)plat_ble_connected() != last_ble) { last_ble = (uint32_t)plat_ble_connected(); ui.redraw = 1; }
    if (ui.msg_until && now >= ui.msg_until) { ui.msg_until = 0; ui.redraw = 1; }
    if (ui.redraw) { ui.redraw = 0; draw(); }
    else if (ui.view == V_EDIT && !ui.list) {        /* the knobs follow their modulation, ~30 times a second */
        static uint32_t last_kd;
        static int32_t last_sig;
        if (now - last_kd >= 33u) {
            int32_t sig = 0;
            last_kd = now;
            for (int i = 0; i < 4; i++) {
                fm1anx_slot_info_t k;
                float live;
                if (fm1anx_ui_slot_info(&ui.m, ui.m.half * 4 + i, &k) && live_of(&k, &live))
                    sig = sig * 31 + (int32_t)(live * 2.f) * 7 + (int32_t)((kmod[i].hi - kmod[i].lo) * 2.f);
            }
            if (sig != last_sig) { last_sig = sig; draw_knobs(); }
            if (graph_page()) {                       /* the graphs move with the sound */
                static int32_t last_g;
                const fm1anx_voice_t *v = newest_voice();
                int32_t g = (int32_t)(eng.live_cutoff * 4.f) * 131 + (v ? (int32_t)(v->aeg.level * 200.f) * 7 + (int32_t)(v->feg.level * 200.f) + v->aeg.stage * 1000 : -1);
                if (g != last_g) { last_g = g; draw_lower(); }
            }
        }
    }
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
    else if (!strcmp(what, "sx_ok")) *got = (int)sx_ok;
    else if (!strcmp(what, "sx_bad")) *got = (int)sx_bad;
    else if (!strcmp(what, "sx_sent")) *got = (int)sx_sent;
    else if (!strcmp(what, "midi_in")) *got = (int)midi_count;
    else if (!strcmp(what, "pc")) *got = pc_req;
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

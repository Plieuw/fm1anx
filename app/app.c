/* fm1anx: the FM-1 firmware. Joins the fm1anx engine (firmware/engine: AN1x-style voices, scenes, matrix,
 * Free EG, arp/step SEQ, XG-era effects), the menu model (firmware/ui) and AN1x SysEx (firmware/an1x) to the
 * fm1-base platform (Felucca HAL). Part of fm1-base's unity build (device/unity.c, host/plat_host.c), after the
 * platform: gfx.c and announce.c are in scope. The engine units are compiled apart at -O2 (fm1.toml o2).
 *
 * Threads: app_render (audio interrupt) owns the engine; the main loop (app_frame) owns the menus, flash and
 * screen and talks to the render through a small event queue. MIDI in is read inside the render.
 * plieuwski */
#include "fm1anx_engine.h"
#include "fm1anx_dsp.h"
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
static volatile int32_t peak_q;          /* last block's post-MASTER peak, 0..1000 (the meter) */
#ifdef PLAT_HOST
static int32_t signal_present;            /* pre-MASTER synth signal, for the existing 'sound' probe */
#endif
static volatile uint8_t overload;
/* Publish one aligned word after both cores finish. Five 4-bit bars,
 * active count, voice budget and worker fallback. */
static volatile uint32_t meter_word;
static void capture_meters(uint32_t n)
{
    static uint32_t frames;
    frames += n;
    if (frames < 4410u) return;
    frames -= 4410u;
    fm1anx_meters_t m = fm1anx_read_meters(&pf);
    uint32_t w = ((uint32_t)m.voices << 20) | ((uint32_t)m.cap << 24) | ((uint32_t)m.fallback << 28);
    for (unsigned j = 0; j < 5; j++) {
        unsigned steps = 0;
        for (float threshold = 1.f / 8192.f; steps < 15 && m.peak[j] >= threshold; threshold *= 2.f) steps++;
        w |= steps << (4 * j);
    }
    meter_word = w;
}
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
enum { AEV_ON, AEV_OFF, AEV_PATCH, AEV_REFRESH, AEV_SRC, AEV_AT, AEV_PANIC, AEV_CC, AEV_QUICK_EDIT };
typedef struct { uint8_t t; uint8_t a; int16_t b; float f; } ev_t;
#define EVQ 64u
static ev_t evq[EVQ];
static volatile uint32_t wheel_live, clock_display;
#define PLAYING_KEYS (1u << 31)
static volatile uint32_t generated_keys; /* one atomic snapshot for the main loop */

static uint32_t pitch_key(int note)
{
    int key = note - (53 + 12 * set.octave);
    while (key < 0) key += 12;
    while (key >= NKEYS) key -= 12;
    return 1u << key;
}

static void publish_keys(uint32_t n)
{
    static uint32_t flash;
    uint32_t mask = 0;
    if (pf.running && !pf.paused && pf.arp_on) {
        mask = PLAYING_KEYS;
        for (int i = 0; i < pf.nact; i++) mask |= pitch_key(pf.act[i].note);
        if (pf.step_flash) flash = (uint32_t)(APP_SR * 0.024f);
        if (flash) {
            mask |= pitch_key(pf.step_note);
            flash = flash > n ? flash - n : 0;
        }
    } else flash = 0;
    pf.step_flash = 0;
    generated_keys = mask;
}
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
        case AEV_SRC:     fm1anx_perf_set_source(&pf, e->b, e->f); break;
        case AEV_AT:      fm1anx_perf_aftertouch(&pf, e->a); break;
        case AEV_QUICK_EDIT:
            pf.moved[41 + e->a] = pf.moved[FM1ANX_SRC_KNOB1 + e->a] = 0;
            pf.cc_val[41 + e->a] = 0;
            pf.src[FM1ANX_SRC_KNOB1 + e->a - FM1ANX_SRC_AT] = 0.f;
            pf.layer_knob[0][e->a] = pf.layer_knob[1][e->a] = -1;
            break;
        case AEV_CC:      fm1anx_perf_cc(&pf, e->a, e->b); break;
        case AEV_PANIC:   all_notes_off(); break;
        }
    }
    ev_r = r;
    wheel_live = pf.cc_val[1];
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
    uint8_t r0 = rcv_ch[0], r1 = rcv_ch[1];
    pf.independent_rx = r0 != r1 && r0 <= 15u && r1 <= 15u;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = (pkt >> 24) & 0x7Fu;
        if (st < 0xF0u) {
            uint8_t ch = (uint8_t)(st & 15u);
            eng.layer_only = (int8_t)(!pf.independent_rx ? -1 : ch == r0 ? 0 : ch == r1 ? 1 : -1);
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
            if (st == 0xF8u || st == 0xFAu || st == 0xFBu || st == 0xFCu) {
                unsigned src = port == PORT_USB ? 1u : port == PORT_TRS ? 2u :
                               plat_midi_in_from() == TO_BLE_DEV ? 4u : 3u;
                fm1anx_perf_realtime(&pf, src, st, plat_midi_in_t24());
            }
            break;
        }
        if (port != PORT_USB) {          /* SysEx over Bluetooth or the jack: its packets' bytes into the same ring */
            uint32_t cin = pkt & 0x0Fu, nb = cin == 0x4u || cin == 0x7u ? 3u : cin == 0x6u ? 2u : cin == 0x5u ? 1u : 0u;
            for (uint32_t i = 0; i < nb; i++) app_sysex_byte((uint8_t)(pkt >> (8u + 8u * i)));
        }
        if (st != 0xF8u && st != 0xFEu) midi_count++;
        eng.layer_only = -1; /* local keys and later steps do not inherit a MIDI packet */
    }
}

void app_overload(void) { overload = 1; }

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    static float gain_now;
    float gain = (float)master_q12 * (2.0f / 4096.0f); /* preserve the normal-level MASTER gain */
    float pk = 0.f;
#ifdef PLAT_HOST
    float signal_pk = 0.f;
#endif
    midi_in();
    events();
    if (overload) {                      /* an overload: the quietest voice fades out (one block, no click), new notes
                                          * get one voice less (10 -> 5 at most, back with the next voice) */
        overload = 0;
        fm1anx_shed(&eng, 5);
    }
    if (n > APP_BLOCK) n = APP_BLOCK;
    fm1anx_perf_mix(&pf, blk_l, blk_r, (int)n);
    float ext = fm1anx_perf_external_bpm(&pf);
    clock_display = ext > 0.f ? ((uint32_t)pf.clk_source << 16) | (uint32_t)(ext + 0.5f) : 0;
    capture_meters(n);
    publish_keys(n);
    for (uint32_t i = 0; i < n; i++) {
        gain_now += (gain - gain_now) * 0.004f;
#ifdef PLAT_HOST
        float sl = fm_fabsf(blk_l[i]), sr = fm_fabsf(blk_r[i]);
        if (sl > signal_pk) signal_pk = sl;
        if (sr > signal_pk) signal_pk = sr;
#endif
        blk_l[i] *= gain_now;
        blk_r[i] *= gain_now;
    }
    /* DAC follows MASTER. Reserve the FM-1 PCM guard for reconstructed peaks. */
    fm1anx_perf_dac(&pf, blk_l, blk_r, (int)n);
    int mute = !master_q12 && gain_now < 1e-5f;
    for (uint32_t i = 0; i < n; i++) {
        float l = mute ? 0.f : fm1anx_output_sample(blk_l[i]);
        float r = mute ? 0.f : fm1anx_output_sample(blk_r[i]);
        float a = l < 0.f ? -l : l, b = r < 0.f ? -r : r;
        if (a > pk) pk = a;
        if (b > pk) pk = b;
        lr[2 * i] = fm1anx_pcm24(l);
        lr[2 * i + 1] = fm1anx_pcm24(r);
    }
    peak_q = (int32_t)(pk * 1000.f);
#ifdef PLAT_HOST
    /* Host-only sound probe. A 128-frame slice can land entirely in
     * an oscillator cancellation. Hold the same peak threshold for
     * 25 ms, well inside the test's 100 ms MASTER transitions. */
    static uint32_t hold_frames;
    int32_t q = (int32_t)(signal_pk * 1000.f);
    if (q > 20) hold_frames = (uint32_t)(APP_SR * 0.025f);
    else hold_frames = hold_frames > n ? hold_frames - n : 0;
    signal_present = hold_frames != 0;
#endif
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
    int wheel;                           /* ALGO and MIDI CC1, 0..127 */
    char msg[2][24]; uint32_t msg_until;
    uint32_t keys, btn, oct_both_t, rec_t;
    uint8_t prs[NKEYS], at_last;
    uint8_t redraw, redraw_k;            /* the whole screen / just the knobs (and the graph under them) */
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

/* One controller path for the panel and external CC41..48. */
static int16_t qcc_pend[8] = { -1, -1, -1, -1, -1, -1, -1, -1 };
static void quick_cc_flush(void)
{
    for (int q = 0; q < 8; q++) {
        if (qcc_pend[q] < 0) continue;
        int cc = 41 + q, v = qcc_pend[q];
        qcc_pend[q] = -1;
        plat_midi_send(0x0Bu | 0xB0u << 8 | (uint32_t)cc << 16 | (uint32_t)(v & 127) << 24, TO_USB | TO_BLE);
    }
}
static void quick_follow(void)
{
    static int prev_scene = -1;
    int sc = pf.morph >= 0.5f;
    if (prev_scene != sc) { prev_scene = sc; ui.redraw = 1; }
    for (int q = 0; q < 8; q++) {
        int v = clamp(fm1anx_perf_quick_pickup(&pf, q + 1, ui.m.target == FM1ANX_EDIT_S2), 0, 127);
        /* Preserve sub-step turns on the four-position fallback. */
        if (q == 4 && !pf.moved[45] && set.quick[q] / 32 == v / 32) {
            int param, depth;
            const char *name;
            if (!fm1anx_perf_knob_info(&pf, 5, &param, &depth, &name)) continue;
        }
        if (set.quick[q] != v) { set.quick[q] = (uint8_t)v; ui.redraw_k = 1; }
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
    /* The render thread recalls the scene and publishes its wheel position. */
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

static uint8_t refresh_pend;
static void edited(int flags)
{
    if ((flags & FM1ANX_UI_CHANGED) && !ui.vdirty) { ui.vdirty = 1; ui.redraw = 1; }   /* the title's mark */
    if (flags & FM1ANX_UI_REFRESH) refresh_pend = 1;   /* gathered: one re-decode per 20 ms, not per click */
    if (flags & ~FM1ANX_UI_CHANGED & ~FM1ANX_UI_REFRESH) ui.redraw = 1;   /* a view change: the whole screen */
    else if (flags) ui.redraw_k = 1;                    /* a value: the knobs */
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
                refresh_pend = 1;                        /* an editor's knob sweep: one re-decode per 20 ms */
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
    wheel_live = pf.cc_val[1];
    ui.wheel = (int)wheel_live;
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
        ui.rec_t = plat_ms() + 1u; break;           /* on release: hold; held 1 s: Bluetooth */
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

static int enc_step(const fm1anx_ui_t *m, int slot, int e)    /* a fast turn moves 4x; a long range (delay times
                                                                  * in 0.1 ms) moves in ms, fast in 40 ms */
{
    fm1anx_slot_info_t k;
    int a = e < 0 ? -e : e, big = ui.view == V_EDIT && fm1anx_ui_slot_info(m, slot, &k) && k.hi - k.lo > 2000;
    return a >= 3 ? e * (big ? 400 : 4) : e * (big ? 10 : 1);
}

static int key_meter(uint32_t now, uint32_t *bright, uint32_t *mid, uint32_t *dim);

/* FE DRAW: a drawn point goes out at once as the parameter's CC (the scene value plus the point, as a knob move would),
 * and once the drawing rests 400 ms the track goes out as the AN1x's Free EG block (10 12 00): AN1x Edit or an AN1x
 * on USB follows */
static uint32_t fd_at;
static void fd_drawn(uint32_t now, int which)
{
    fd_at = now | 1u;
    if (which != 1) return;
    int t = ui.m.fe_track & 3, off = fm1anx_perf_fe_offset(vbuf[vcur].common[0x60 + 2 * t]), cc;
    if (off < 0 || (cc = fm1anx_perf_cc_of(off)) <= 0) return;
    int v = (int)vbuf[vcur].scene[ui.m.target == FM1ANX_EDIT_S2 ? 1 : 0][off] + ui.m.fd.val[ui.m.fd.cur];
    v = v < 0 ? 0 : v > 127 ? 127 : v;
    plat_midi_send(0x0Bu | 0xB0u << 8 | (uint32_t)cc << 16 | (uint32_t)v << 24, TO_USB | TO_BLE);
}
static void fd_sysex_poll(uint32_t now)
{
    if (!fd_at || now - fd_at < 400u) return;
    fd_at = 0;
    for (uint32_t i = 0; i < sx_req_n; i++) if (sx_req[i] == 204) return;
    if (sx_req_n < sizeof sx_req / sizeof sx_req[0]) sx_req[sx_req_n++] = 204;
}

/* step SEQ: the first 16 keys are the 16 steps (as the AN1x's Knob Event view): a step with a note lit by its velocity
 * (loud bright, soft mid), a rest dim, past the pattern's length dark. Playback takes priority */
static void seq_lights(uint32_t *bright, uint32_t *mid, uint32_t *dim)
{
    const uint8_t *q = pf.cur_pat ? pf.cur_pat : vbuf[vcur].seq;
    int len = pf.seq_len >= 1 && pf.seq_len <= 16 ? pf.seq_len : 16;
    for (int i = 0; i < len; i++) {
        uint32_t b = 1u << i;
        int vel = q[22 + i];
        if (vel >= 90) *bright |= b; else if (vel > 0) *mid |= b; else *dim |= b;
    }
    *mid &= ~*bright; *dim &= ~(*bright | *mid);
}

#ifdef PLAT_HOST
static uint32_t lit_notes;
#endif
/* The radio runs asynchronously. Keep scanning and selection on the UI thread. */
static struct {
    int open, scan, index, count;
    uint32_t last;
    char name[21];
} host_ui;

static int host_controls(uint32_t btn, uint32_t now)
{
    uint32_t down = btn & ~ui.btn;
    if (!host_ui.open) {
        if (!FM1B_BLE_CENTRAL || ui.list || ui.view == V_STORE ||
            !(btn & (1u << B_REC)) || !(down & (1u << B_SEL))) return 0;
        ui.rec_t = 0;
        host_ui.open = 1;
        host_ui.scan = plat_ble_device() == BLE_DEV_OFF;
        if (set.ble_off) {
            set.ble_off = 0;
            settings_touch();
            plat_ble_enable(1);
        }
        if (plat_ble_state() == BLE_OFF) plat_ble_start();
        down = 0;
        ui.redraw = 1;
    }
    int e = plat_enc(EN_SELECT);
    int dev = plat_ble_device();
    if (down & (1u << B_HOME)) {
        if (dev == BLE_DEV_SCANNING) plat_ble_scan(0);
        host_ui.open = host_ui.scan = 0;
        ui.redraw = 1;
        return 1;
    }
    if (down & (1u << B_PLAY)) {
        host_ui.scan = 0;
        if (dev == BLE_DEV_SCANNING) plat_ble_scan(0);
        else if (dev != BLE_DEV_OFF) plat_ble_disconnect();
    } else if ((down & (1u << B_REC)) && dev <= BLE_DEV_SCANNING) {
        if (dev == BLE_DEV_SCANNING) plat_ble_scan(0);
        host_ui.scan = 1;
    }
    if (host_ui.scan && plat_ble_state() == BLE_READY && plat_ble_device() == BLE_DEV_OFF) {
        host_ui.index = host_ui.count = 0;
        plat_ble_scan(1);
        host_ui.scan = 0;
    }
    if (down || e || now - host_ui.last >= 200u) {
        host_ui.last = now;
        ui.redraw = 1;
        if (plat_ble_device() == BLE_DEV_SCANNING) {
            char name[21];
            int n = 0, rssi;
            while (n < 8 && plat_ble_found(n, name, &rssi)) ++n;
            int accept = host_ui.count && !e && (down & (1u << B_SEL));
            host_ui.count = n;
            if (n) {
                host_ui.index = clamp(host_ui.index + e, 0, n - 1);
                if (plat_ble_found(host_ui.index, name, &rssi)) {
                    name[20] = 0;
                    for (int i = 0; name[i]; ++i)
                        if ((unsigned char)name[i] < 32 || (unsigned char)name[i] > 126) name[i] = '?';
                    if (accept && !strcmp(host_ui.name, name)) plat_ble_connect(host_ui.index);
                    memcpy(host_ui.name, name, 21);
                }
            }
        }
    }
    return 1;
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
    if (!host_controls(btn, now)) {
        for (k = 0; k < NB; k++) {
            uint32_t bit = 1u << k;
            if ((btn & bit) && !(ui.btn & bit)) button(k);
        }
        if (ui.rec_t) {                      /* REC: held a second Bluetooth on / off, a press: arp hold */
            if (btn >> B_REC & 1u) {
                if (FM1B_BLE && now - (ui.rec_t - 1u) >= 1000u) {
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
    }
    if ((e = plat_enc(EN_ALGO)) != 0) {
        int v = clamp(ui.wheel + 2 * e, 0, 127);
        if (v != ui.wheel) {
            ui.wheel = v;
            post(AEV_CC, 1, v, 0.f);
            plat_midi_send(0x0Bu | 0xB0u << 8 | 1u << 16 | (uint32_t)v << 24, TO_USB | TO_BLE);
            ui.redraw = 1;
        }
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
            int fl = fm1anx_ui_set(&ui.m, slot, fm1anx_ui_get(&ui.m, slot) + enc_step(&ui.m, slot, e));
            edited(fl);
            if ((fl & FM1ANX_UI_CHANGED) && fm1anx_ui_fedraw_slot(&ui.m, slot) >= 0) fd_drawn(now, fm1anx_ui_fedraw_slot(&ui.m, slot));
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
            if (fm1anx_perf_quick_edit(&pf, &vbuf[vcur], ui.m.target == FM1ANX_EDIT_S2,
                                       q + 1, set.quick[q])) {
                ui.vdirty = 1;
                post(AEV_QUICK_EDIT, q, 0, 0.f);
            } else post(AEV_CC, 41 + q, set.quick[q], 0.f);
            qcc_pend[q] = set.quick[q];
            ui.redraw_k = 1;
        }
    }
    if (ui.list && ui.lp == LP_INIT && !ui.ask_init && now - ui.list_at > 150u && render_has_taken()) {
        if (ui.vdirty) { ui.ask_init = 1; app_say("RESET PATCH?", "REC yes, HOME no"); }   /* an edited voice: ask */
        else load_init();
    }
    if (ui.list && ui.lp >= 0 && now - ui.list_at > 2000u && ui.sel_pend < 0) list_close();
    static uint32_t last_load;
    if (ui.sel_pend >= 0 && now - last_load >= 40u && render_has_taken()) {   /* at once; a fast turn: every 40 ms */
        int idx = ui.sel_pend;
        last_load = now;
        ui.sel_pend = -1;
        voice_load((uint32_t)idx);
    }
    if (btn != ui.btn) ui.redraw = 1;                /* (keys: their lights only, the screen stays) */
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
        uint32_t playing = generated_keys;
        if (playing & PLAYING_KEYS) {
            kb = playing & ~PLAYING_KEYS;    /* rests go dark, held trigger keys stay dim */
            kd = keys & ~kb;
        } else if (key_meter(now, &kb, &km, &kd)) kb |= keys;    /* a knob just turned: its value on the keys (played keys stay lit) */
        else if ((vbuf[vcur].common[0x50] & 1u) && (vbuf[vcur].common[0x51] & 1u)) seq_lights(&kb, &km, &kd);   /* step SEQ */
#ifdef PLAT_HOST
        lit_notes = kb;
#endif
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

/* --- vector drawing: everything antialiased, blended into the canvas (RGB565, byte-swapped as gfx.c keeps it) --- */
static inline void px_mix(int32_t x, int32_t y, uint16_t c, float a)
{
    if (a <= 0.004f) return;
    y += cv_oy;
    if ((uint32_t)x >= cv_w || y < cv_y0 || y >= cv_y1) return;
    uint16_t *p = &cv_px[(uint32_t)y * cv_w + (uint32_t)x];
    if (a >= 0.996f) { *p = swap16(c); return; }
    uint32_t d = swap16(*p), k = (uint32_t)(a * 256.f);
    uint32_t r = (((d >> 11) & 31) * (256 - k) + ((c >> 11) & 31) * k) >> 8;
    uint32_t g = (((d >> 5) & 63) * (256 - k) + ((c >> 5) & 63) * k) >> 8;
    uint32_t b = ((d & 31) * (256 - k) + (c & 31) * k) >> 8;
    *p = swap16((r << 11) | (g << 5) | b);
}
static inline float cov(float x) { return x <= 0.f ? 0.f : x >= 1.f ? 1.f : x; }

/* a round-capped stroke from (x0,y0) to (x1,y1), w pixels wide */
static void aa_seg(float x0, float y0, float x1, float y1, float w, uint16_t c, float alpha)
{
    float hw = w * 0.5f, dx = x1 - x0, dy = y1 - y0, l2 = dx * dx + dy * dy;
    int32_t xa = (int32_t)((x0 < x1 ? x0 : x1) - hw - 1.f), xb = (int32_t)((x0 > x1 ? x0 : x1) + hw + 2.f);
    int32_t ya = (int32_t)((y0 < y1 ? y0 : y1) - hw - 1.f), yb = (int32_t)((y0 > y1 ? y0 : y1) + hw + 2.f);
    for (int32_t y = ya; y <= yb; y++)
        for (int32_t x = xa; x <= xb; x++) {
            float px = (float)x + 0.5f - x0, py = (float)y + 0.5f - y0;
            float t = l2 > 1e-6f ? fm_clampf((px * dx + py * dy) / l2, 0.f, 1.f) : 0.f;
            float ex = px - t * dx, ey = py - t * dy;
            px_mix(x, y, c, cov(hw + 0.5f - fm_sqrtf(ex * ex + ey * ey)) * alpha);
        }
}

static void aa_disc(float cx, float cy, float r, uint16_t c, float alpha)
{
    for (int32_t y = (int32_t)(cy - r - 1.f); y <= (int32_t)(cy + r + 1.f); y++)
        for (int32_t x = (int32_t)(cx - r - 1.f); x <= (int32_t)(cx + r + 1.f); x++) {
            float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy;
            px_mix(x, y, c, cov(r + 0.5f - fm_sqrtf(dx * dx + dy * dy)) * alpha);
        }
}

static void aa_rrect(float x0, float y0, float w, float h, float r, uint16_t c, float alpha)
{
    for (int32_t y = (int32_t)y0; y < (int32_t)(y0 + h + 1.f); y++)
        for (int32_t x = (int32_t)x0; x < (int32_t)(x0 + w + 1.f); x++) {
            float px = (float)x + 0.5f, py = (float)y + 0.5f;
            float qx = fm_clampf(px, x0 + r, x0 + w - r), qy = fm_clampf(py, y0 + r, y0 + h - r);
            float dx = px - qx, dy = py - qy;
            px_mix(x, y, c, cov(r + 0.5f - fm_sqrtf(dx * dx + dy * dy)) * alpha);
        }
}

static void dot(int32_t x, int32_t y, int32_t r, uint16_t c) { aa_disc((float)x + 0.5f, (float)y + 0.5f, (float)r + 0.3f, c, 1.f); }

static float fast_atan2(float y, float x)          /* |err| < 0.005 rad: plenty for a 4-pixel ring */
{
    float ax = x < 0.f ? -x : x, ay = y < 0.f ? -y : y, mx = ax > ay ? ax : ay, mn = ax > ay ? ay : ax;
    if (mx < 1e-9f) return 0.f;
    float a = mn / mx, s = a * a, r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax) r = 1.57079637f - r;
    if (x < 0.f) r = 3.14159274f - r;
    return y < 0.f ? -r : r;
}

/* an arc of the knob's 270-degree sweep, t0..t1 in 0..1 (0 = lower left, 1 = lower right), radius r, th pixels:
 * antialiased on both edges and at both ends */
static void arc(int32_t cx, int32_t cy, int32_t r, int32_t th, float t0, float t1, uint16_t c)
{
    if (t1 < t0) { float x = t0; t0 = t1; t1 = x; }
    t0 = fm_clampf(t0, 0.f, 1.f); t1 = fm_clampf(t1, 0.f, 1.f);
    float fcx = (float)cx + 0.5f, fcy = (float)cy + 0.5f, ri = (float)r - 0.5f, ro = (float)(r + th) - 0.5f;
    int32_t R = r + th + 1;
    float ro1 = (ro + 1.f) * (ro + 1.f), ri1 = ri > 1.f ? (ri - 1.f) * (ri - 1.f) : 0.f;
    for (int32_t y = cy - R; y <= cy + R; y++) {
        float dyc = (float)y + 0.5f - fcy, dy2 = dyc * dyc;
        if (dy2 > ro1) continue;
        int32_t xo = (int32_t)fm_sqrtf(ro1 - dy2) + 1, xi = dy2 < ri1 ? (int32_t)fm_sqrtf(ri1 - dy2) - 1 : -1;
        for (int32_t x = cx - xo; x <= cx + xo; x++) {
            if (xi > 0 && x > cx - xi && x < cx + xi) { x = cx + xi - 1; continue; }   /* the hole: skip it */
            float dx = (float)x + 0.5f - fcx, dy = dyc, d2 = dx * dx + dy * dy;
            if (d2 < ri1 || d2 > ro1) continue;
            float d = fm_sqrtf(d2), a = cov((d - ri) + 0.5f) * cov((ro - d) + 0.5f);
            if (a <= 0.f) continue;
            float an = fast_atan2(dy, dx) - 2.35619449f;
            if (an < 0.f) an += 6.28318531f;
            float t = an * (1.f / 4.71238898f);
            if (t > 1.16667f) t -= 1.33333f;           /* just before the start: negative */
            float len = 4.71238898f * d;
            a *= cov((t - t0) * len + 0.5f) * cov((t1 - t) * len + 0.5f);
            px_mix(x, y, c, a);
        }
    }
}

static void arc_pointf(int32_t cx, int32_t cy, float r, float t, float *x, float *y)
{
    float a = 2.356f + fm_clampf(t, 0.f, 1.f) * 4.712f;
    *x = (float)cx + 0.5f + r * fm_cosf(a);
    *y = (float)cy + 0.5f + r * fm_sinf(a);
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
            float x, y;                                                  /* the morph between them white */
            float a = knob_t(k, (float)k->s1), b = knob_t(k, (float)k->s2), m = ui.wheel / 127.f;
            arc(cx, cy, R + 6, 1, a < b ? a : b, a < b ? b : a, RGB(70, 92, 124));
            arc_pointf(cx, cy, R + 6.5f, a, &x, &y); aa_disc(x, y, 2.f, AN_LBLUE, 1.f);
            arc_pointf(cx, cy, R + 6.5f, b, &x, &y); aa_disc(x, y, 2.f, MOD_GRN, 1.f);
            arc_pointf(cx, cy, R + 6.5f, a + (b - a) * m, &x, &y); aa_disc(x, y, 1.4f, RGB(255, 255, 255), 1.f);
        }
        float live;
        if (quick_v < 0 && live_of(k, &live)) {         /* modulation: the ring and where it is now */
            if (kmod[n].slot != slot) { kmod[n].slot = slot; kmod[n].lo = kmod[n].hi = live; }
            kmod[n].lo = live < kmod[n].lo ? live : kmod[n].lo + (live - kmod[n].lo) * 0.03f;
            kmod[n].hi = live > kmod[n].hi ? live : kmod[n].hi + (live - kmod[n].hi) * 0.03f;
            if (kmod[n].hi - kmod[n].lo > 0.6f) arc(cx, cy, R + 8, 2, knob_t(k, kmod[n].lo), knob_t(k, kmod[n].hi), MOD_GRN);
            float x, y;
            arc_pointf(cx, cy, R + 2, knob_t(k, live), &x, &y);
            aa_disc(x, y, 2.3f, kmod[n].hi - kmod[n].lo > 0.6f ? MOD_GRN : TXT, 1.f);
        } else {
            float x, y;
            arc_pointf(cx, cy, R + 2, base, &x, &y);
            aa_disc(x, y, 2.3f, TXT, 1.f);
        }
        aa_disc((float)cx + 0.5f, (float)cy + 0.5f, 9.3f, RGB(24, 34, 52), 1.f);   /* the knob's cap */
        float x, y;
        arc_pointf(cx, cy, 7.5f, base, &x, &y);
        aa_seg((float)cx + 0.5f, (float)cy + 0.5f, x, y, 1.6f, AN_LBLUE, 1.f);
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
    if (host_ui.open) {
        int dev = plat_ble_device(), pin = plat_ble_passkey();
        const char *top = "BLE HOST", *hint = "REC scan   HOME exit";
        if (pin >= 0) {
            memcpy(t, "PIN 000000", 11);
            for (int i = 9; i >= 4; --i) { t[i] = (char)('0' + pin % 10); pin /= 10; }
            top = t;
            hint = "Type on device   PLAY cancel";
        } else if (dev == BLE_DEV_READY) {
            top = "HOST LINKED";
            hint = "PLAY unlink   HOME exit";
        } else if (dev == BLE_DEV_SCANNING) {
            top = "SCANNING...";
            hint = "REC scan   HOME exit";
            if (host_ui.count) {
                fm1anx_snprintf(t, sizeof t, "%d/%d %s", host_ui.index + 1, host_ui.count, host_ui.name);
                t[19] = 0;
                top = t;
                hint = "SEL link   REC scan   HOME exit";
            }
        } else if (dev != BLE_DEV_OFF) {
            top = "LINKING...";
            hint = "PLAY cancel   HOME exit";
        } else if (plat_ble_state() == BLE_FAILED) top = "BLE FAILED";
        else if (host_ui.scan) top = "STARTING BLE";
        cv_text(10, 6, &FONT_B, top, LCD_INK);
        cv_text(10, 24, &FONT_XS, hint, LCD_INK);
        cv_blit(0, 0);
        return;
    }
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
    if (FM1B_BLE) cv_text(208, 24, &FONT_XS, plat_ble_device() == BLE_DEV_READY ? "HST" : "BLE", (plat_ble_connected() || plat_ble_device() == BLE_DEV_READY) ? LCD_INK : LCD_DIM);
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
        int q = slot;
        fm1anx_snprintf(name, 24, "%s", fm1anx_perf_quick_name(&pf, q + 1));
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

/* --- the graphs: the pages that shape the sound draw it, as vectors (antialiased strokes, soft fills, live dots).
 * VCF: filter response + FEG, MIXER: filter, VCA: AEG, FX: one picture per effect type, FREE EG: the four tracks with
 * the playhead, SCENE SETUP: the morph (scene 1, scene 2 and where the morph is between them). */
extern float fm1anx_cut_range, fm1anx_cut_pivot;
static float cut_hz_ui(float v) { return 7.6f * fm_exp2f(fm1anx_cut_pivot * (10.5f / 127.f) + (v - fm1anx_cut_pivot) * (fm1anx_cut_range / 127.f)); }
static const uint8_t *edit_scene(void) { return vbuf[vcur].scene[ui.m.target == FM1ANX_EDIT_S2 ? 1 : 0]; }

static const fm1anx_voice_t *newest_voice(void)
{
    const fm1anx_voice_t *n = 0;
    for (int i = 0; i < eng.nvoices; i++) {
        const fm1anx_voice_t *v = &eng.voice[i];
        if (v->aeg.stage != 0 && (!n || v->age > n->age)) n = v;
    }
    return n;
}

#define G_BG    RGB(13, 19, 31)
#define G_GRID  RGB(30, 42, 60)
#define G_TXT   RGB(110, 130, 160)
#define G_WHITE RGB(255, 255, 255)
#define G_ORNG  RGB(232, 150, 64)
#define G_PINK  RGB(222, 112, 172)

static float gy[240];          /* a curve: one y per column (float: the stroke sits between pixels) */
static float gy2[240];

static void graph_frame(float x, float y, float w, float h) { aa_rrect(x, y, w, h, 4.f, G_BG, 1.f); }
static void gline_h(float x, float y, float w, uint16_t c) { aa_seg(x, y, x + w, y, 1.f, c, 0.7f); }
static void gline_v(float x, float y, float h, uint16_t c) { aa_seg(x, y, x, y + h, 1.f, c, 0.7f); }
static void glabel(int32_t x, int32_t y, const char *s, uint16_t c)
{
    int32_t w = cv_text(-400, y, &FONT_XS, s, c) + 400;   /* measure off-canvas */
    aa_rrect((float)x - 3.f, (float)y - 1.f, (float)w + 6.f, 11.f, 3.f, G_BG, 0.78f);
    cv_text(x, y, &FONT_XS, s, c);
}

static inline float seg_d2(float px, float py, float ax, float ay, float bx, float by)
{
    float dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy, t = 0.f;
    if (l2 > 1e-6f) t = fm_clampf(((px - ax) * dx + (py - ay) * dy) / l2, 0.f, 1.f);
    float ex = px - ax - t * dx, ey = py - ay - t * dy;
    return ex * ex + ey * ey;
}

/* the polyline through ys[0..n-1] (column i at x0+i+0.5) as one smooth stroke: every pixel takes its distance to the
 * nearest piece, so the joints have no beads */
static void aa_poly(const float *ys, int32_t x0, int n, float w, uint16_t c, float alpha)
{
    float hw = w * 0.5f, r = hw + 0.5f;
    for (int i = 0; i < n; i++) {
        float lo = ys[i], hi = ys[i];
        for (int j = i - 2; j <= i + 2; j++) if (j >= 0 && j < n) { if (ys[j] < lo) lo = ys[j]; if (ys[j] > hi) hi = ys[j]; }
        int32_t x = x0 + i;
        for (int32_t y = (int32_t)(lo - r - 1.f); y <= (int32_t)(hi + r + 1.f); y++) {
            float px = (float)x + 0.5f, py = (float)y + 0.5f, d2 = 1e9f;
            for (int j = i - 2; j < i + 2; j++) {
                if (j < 0 || j + 1 >= n) continue;
                float e = seg_d2(px, py, (float)(x0 + j) + 0.5f, ys[j], (float)(x0 + j + 1) + 0.5f, ys[j + 1]);
                if (e < d2) d2 = e;
            }
            if (n == 1) d2 = (py - ys[0]) * (py - ys[0]);
            px_mix(x, y, c, cov(r - fm_sqrtf(d2)) * alpha);
        }
    }
}

/* the area between ys and base (or ys2 when given), fading from `fill` at the curve to a third of it */
static void aa_fill(const float *ys, const float *ys2, float base, int32_t x0, int n, uint16_t c, float fill)
{
    for (int i = 0; i < n; i++) {
        float a = ys[i], b = ys2 ? ys2[i] : base, top = a < b ? a : b, bot = a < b ? b : a, span = bot - top + 1.f;
        for (int32_t y = (int32_t)top; y <= (int32_t)bot; y++) {
            float cv = cov((float)(y + 1) - top) * cov(bot - (float)y);
            float g = ys2 ? fill : fill * (1.f - 0.65f * ((float)y - top) / span);
            px_mix(x0 + i, y, c, cv * g);
        }
    }
}

static void graph_curve(int32_t x0, int n, float base, uint16_t col, float fill)
{
    if (fill > 0.f) aa_fill(gy, 0, base, x0, n, col, fill);
    aa_poly(gy, x0, n, 1.7f, col, 1.f);
}

static void live_dot(float x, float y, uint16_t c)
{
    aa_disc(x, y, 4.5f, c, 0.25f);
    aa_disc(x, y, 2.2f, G_WHITE, 1.f);
}

/* log frequency axis 20 Hz .. 20 kHz: column -> Hz, Hz -> x */
static inline float col_hz(int i, int n) { return 20.f * fm_exp2f((float)i / (float)(n - 1) * 9.9658f); }
static inline float hz_x(float x0, int n, float f) { return x0 + 0.5f + fm_log2f(fm_clampf(f, 20.f, 20000.f) / 20.f) / 9.9658f * (float)(n - 1); }
static inline float db_y(float y0, float h, float db, float top, float bot) { return y0 + 2.f + (top - fm_clampf(db, bot, top)) / (top - bot) * (h - 4.f); }
static inline float to_db(float m2) { return 3.0103f * fm_log2f(m2 + 1e-12f); }   /* power ratio -> dB */

static void freq_grid(float x0, float y0, int w, float h, float y0db)
{
    static const float fl[] = { 100.f, 1000.f, 10000.f };
    for (int i = 0; i < 3; i++) gline_v(hz_x(x0, w, fl[i]), y0 + 2.f, h - 4.f, G_GRID);
    if (y0db > y0 && y0db < y0 + h) gline_h(x0 + 2.f, y0db, (float)w - 4.f, G_GRID);
}

/* magnitude² of one of the FX biquads at f */
static float bq_mag2(const fx_biquad_t *b, float f, float sr)
{
    float w = 6.2831853f * f / sr, c1 = fm_cosf(w), s1 = fm_sinf(w), c2 = fm_cosf(2.f * w), s2 = fm_sinf(2.f * w);
    float nr = b->b0 + b->b1 * c1 + b->b2 * c2, ni = -(b->b1 * s1 + b->b2 * s2);
    float dr = 1.f + b->a1 * c1 + b->a2 * c2, di = -(b->a1 * s1 + b->a2 * s2);
    return (nr * nr + ni * ni) / (dr * dr + di * di + 1e-12f);
}

/* ---- VCF ---- */
static const char *const k_vcf_name[] = { "LPF24", "LPF18", "LPF12", "BPF", "HPF12", "BEF" };
static void filter_graph(int32_t x0, int32_t y0, int32_t w, int32_t h, uint16_t col)
{
    const uint8_t *sc = edit_scene();
    int type = sc[AN1X_S_VCF_TYPE] < 6 ? sc[AN1X_S_VCF_TYPE] : 0;
    float cut = eng.live_cutoff >= 0.f ? eng.live_cutoff : (float)sc[AN1X_S_VCF_CUTOFF];
    float fc = cut_hz_ui(cut), rr = ((float)sc[AN1X_S_RESONANCE] - 25.f) / 102.f;
    float q = rr > 0.f ? 0.7f + rr * rr * 14.f : 0.7f + rr * 1.5f;
    float hpf = sc[AN1X_S_HPF_CUTOFF] ? cut_hz_ui(sc[AN1X_S_HPF_CUTOFF]) : 0.f;
    graph_frame((float)x0, (float)y0, (float)w, (float)h);
    float base = (float)(y0 + h - 2), y0db = db_y((float)y0, (float)h, 0.f, 18.f, -42.f);
    freq_grid((float)x0, (float)y0, w, (float)h, y0db);
    for (int i = 0; i < w; i++) {
        float x = col_hz(i, w) / fc, x2 = x * x, d = (1.f - x2) * (1.f - x2) + x2 / (q * q), m2;
        switch (type) {
        case 0:  m2 = (1.f / d) / ((1.f - x2) * (1.f - x2) + x2 / 0.36f); break;
        case 1:  m2 = (1.f / d) / (1.f + x2); break;
        case 2:  m2 = 1.f / d; break;
        case 3:  m2 = (x2 / (q * q)) / d; break;
        case 4:  m2 = x2 * x2 / d; break;
        default: m2 = (1.f - x2) * (1.f - x2) / d + 1e-6f; break;
        }
        if (hpf > 0.f) { float xh = col_hz(i, w) / hpf; m2 *= xh * xh / (1.f + xh * xh); }
        gy[i] = db_y((float)y0, (float)h, to_db(m2), 18.f, -42.f);
    }
    graph_curve(x0, w, base, col, 0.42f);
    float xc = hz_x((float)x0, w, fc);
    int ic = (int)(xc - (float)x0); ic = ic < 0 ? 0 : ic >= w ? w - 1 : ic;
    live_dot(xc, gy[ic], col);
    glabel(x0 + 5, y0 + 2, k_vcf_name[type], G_TXT);
}

/* ---- envelopes: attack bowed, decay / release exponential, as they sound ---- */
static inline float eg_exp(float u) { return (fm_expf(-4.f * u) - 0.0183156f) * (1.f / 0.9816844f); }
static void env_graph(int32_t x0, int32_t y0, int32_t w, int32_t h, int a_off, int feg, uint16_t col)
{
    const uint8_t *sc = edit_scene();
    float A = sc[a_off], D = sc[a_off + 1], S = sc[a_off + 2] / 127.f, R = sc[a_off + 3];
    float wa = 3.f + A * 0.3f, wd = 3.f + D * 0.3f, wr = 3.f + R * 0.3f, ws = 16.f, tot = wa + wd + ws + wr;
    float k = (float)(w - 6) / tot, xa = 3.f, x1 = xa + wa * k, x2 = x1 + wd * k, x3 = x2 + ws * k, x4 = x3 + wr * k;
    float yb = (float)(y0 + h) - 3.f, yt = (float)y0 + 4.f, H = yb - yt;
    graph_frame((float)x0, (float)y0, (float)w, (float)h);
    gline_v((float)x0 + x1, (float)y0 + 3.f, (float)h - 6.f, G_GRID);
    gline_v((float)x0 + x2, (float)y0 + 3.f, (float)h - 6.f, G_GRID);
    gline_v((float)x0 + x3, (float)y0 + 3.f, (float)h - 6.f, G_GRID);
    for (int i = 0; i < w; i++) {
        float x = (float)i + 0.5f, l;
        if (x < xa) l = 0.f;
        else if (x < x1) { float u = (x - xa) / (x1 - xa); l = 1.f - (1.f - u) * (1.f - u); }
        else if (x < x2) l = S + (1.f - S) * eg_exp((x - x1) / (x2 - x1));
        else if (x < x3) l = S;
        else if (x < x4) l = S * eg_exp((x - x3) / (x4 - x3));
        else l = 0.f;
        gy[i] = yb - l * H;
    }
    graph_curve(x0, w, yb, col, 0.38f);
    glabel(x0 + w - (feg ? 26 : 27), y0 + 2, feg ? "FEG" : "AEG", col);   /* which envelope this is */
    const fm1anx_voice_t *v = newest_voice();
    if (!v) return;
    const fm1anx_env_t *g = feg ? &v->feg : &v->aeg;
    float l = fm_clampf(g->level, 0.f, 1.f), px;
    switch (g->stage) {
    case 1:  px = xa + (1.f - fm_sqrtf(1.f - l)) * (x1 - xa); break;
    case 2:  px = x1 + (S < 0.999f ? 1.f - fm_clampf((l - S) / (1.f - S), 0.f, 1.f) : 1.f) * (x2 - x1); break;
    case 3:  px = (x2 + x3) * 0.5f; break;
    case 4:  px = x3 + (S > 0.01f ? 1.f - fm_clampf(l / S, 0.f, 1.f) : 1.f) * (x4 - x3); break;
    default: return;
    }
    live_dot((float)x0 + px, yb - l * H, col);
}

/* ---- FX ---- */
static void say(int32_t x, int32_t y, const char *a, int v10, const char *unit)
{
    char b[24];
    if (v10 >= 0) fm1anx_snprintf(b, (int)sizeof b, "%s %d.%d%s", a, v10 / 10, v10 % 10, unit);
    else fm1anx_snprintf(b, (int)sizeof b, "%s", a);
    glabel(x, y, b, G_TXT);
}
static const char *const k_var_name[] = { "Chorus1", "Chorus2", "Flanger", "Symphonic", "Phaser", "AutoPan", "RotarySp",
                                          "PitchChng", "AuralExc", "Compress", "Wah", "Dist", "OverDrive", "AmpSim" };
static float shape_ui(float x, float edge)
{
    float c = fm_clampf(x, -3.f, 3.f), s = c * (27.f + c * c) / (27.f + 9.f * c * c), hh = fm_clampf(x, -1.f, 1.f);
    return s + (hh - s) * edge;
}

static void var_graph(int32_t x0, int32_t y0, int32_t w, int32_t h)
{
    int t = fx.s.var_type;
    float ph = (float)(fx.lfo_ph >> 8) * (1.f / 16777216.f), mid = (float)y0 + (float)h * 0.5f;
    uint16_t col = k_grp_col[FM1ANX_GRP_VCF].ring;
    graph_frame((float)x0, (float)y0, (float)w, (float)h);
    const char *nm = t >= 0 && t < 14 ? k_var_name[t] : "Var";
    switch (t) {
    case FX_VAR_CHORUS1: case FX_VAR_CHORUS2: case FX_VAR_FLANGER: case FX_VAR_SYMPHONIC:
    case FX_VAR_AUTOPAN: case FX_VAR_ROTARY: {                 /* the LFO over two seconds, now at the left */
        float cyc = fm_clampf(fx.v_rate * 2.f, 0.4f, 12.f), amp = fm_clampf(fx.v_depth, 0.05f, 1.f) * ((float)h * 0.36f);
        int two = t == FX_VAR_SYMPHONIC || t == FX_VAR_AUTOPAN || t == FX_VAR_ROTARY;
        gline_h((float)x0 + 3.f, mid, (float)w - 6.f, G_GRID);
        for (int i = 0; i < w; i++) {
            float u = (float)i / (float)w;
            gy[i] = mid - amp * fm_sinf(6.2831853f * (ph + u * cyc));
            gy2[i] = mid + amp * fm_sinf(6.2831853f * (ph + u * cyc));
        }
        if (two) { aa_fill(gy, gy2, 0.f, x0, w, col, 0.10f); aa_poly(gy2, x0, w, 1.4f, MOD_GRN, 0.9f); }
        else aa_fill(gy, 0, mid, x0, w, col, 0.32f);
        aa_poly(gy, x0, w, 1.7f, two ? AN_LBLUE : col, 1.f);
        live_dot((float)x0 + 0.5f, gy[0], col);
        say(x0 + 5, y0 + 2, nm, (int)(fx.v_rate * 10.f + 0.5f), "Hz");
        break; }
    case FX_VAR_PHASER: {                                       /* the notches, where the sweep has them now */
        float s0 = fm_sinf(6.2831853f * ph);
        float fp = 100.f * fm_exp2f(5.f * fm_clampf(fx.v_offset + 0.5f * fx.v_depth * s0, 0.f, 1.f));
        int nst = fx.v_stages > 0 ? fx.v_stages : 8;
        float y0db = db_y((float)y0, (float)h, 0.f, 3.f, -30.f);
        freq_grid((float)x0, (float)y0, w, (float)h, y0db);
        for (int i = 0; i < w; i++) {
            float m = fm_cosf((float)nst * 0.5f * fast_atan2(col_hz(i, w), fp));
            gy[i] = db_y((float)y0, (float)h, to_db(m * m), 3.f, -30.f);
        }
        graph_curve(x0, w, (float)(y0 + h - 2), col, 0.35f);
        say(x0 + 5, y0 + 2, nm, (int)(fx.v_rate * 10.f + 0.5f), "Hz");
        break; }
    case FX_VAR_PITCH: {
        float yz = mid, ys = mid - fm_clampf(fx.v_semis, -24.f, 24.f) * ((float)h * 0.4f / 24.f);
        gline_h((float)x0 + 3.f, yz, (float)w - 6.f, G_GRID);
        for (int i = 0; i < w; i++) { float u = fm_clampf(((float)i - 20.f) / 30.f, 0.f, 1.f); u = u * u * (3.f - 2.f * u); gy[i] = yz + (ys - yz) * u; }
        graph_curve(x0, w, yz, col, 0.3f);
        { char b[24]; fm1anx_snprintf(b, (int)sizeof b, "%s %s%d st", nm, fx.v_semis > 0.f ? "+" : "", (int)fx.v_semis); glabel(x0 + 5, y0 + 2, b, G_TXT); }
        break; }
    case FX_VAR_EXCITER: {
        float fh = -fm_logf(1.f - fm_clampf(fx.v_hpf_k, 1e-4f, 0.999f)) * fx.sr / 6.2831853f, mix = fx.v_mix;
        float y0db = db_y((float)y0, (float)h, 0.f, 12.f, -6.f);
        freq_grid((float)x0, (float)y0, w, (float)h, y0db);
        float gk = mix * 0.7f * fm_sqrtf(fx.v_ex_drv > 1.f ? fx.v_ex_drv : 1.f);   /* quiet signal: side chain HP2 x HP1 */
        for (int i = 0; i < w; i++) {
            float x = col_hz(i, w) / fh, x2 = x * x, hp2 = x2 / fm_sqrtf((1.f - x2) * (1.f - x2) + 2.f * x2), hp1 = x / fm_sqrtf(1.f + x2);
            float m = 1.f + gk * hp2 * hp1; gy[i] = db_y((float)y0, (float)h, to_db(m * m), 12.f, -6.f);
        }
        graph_curve(x0, w, y0db, col, 0.35f);
        say(x0 + 5, y0 + 2, nm, -1, "");
        break; }
    case FX_VAR_COMP: case FX_VAR_COMP_DIST: {                  /* in -> out (dB), the level going in now */
        float thr = 20.f * fm_log2f(fm_clampf(fx.v_thr, 1e-4f, 1.f)) * 0.30103f, ra = fx.v_ratio > 1.f ? fx.v_ratio : 1.f;
        float lo = -54.f;
        aa_seg((float)x0 + 3.f, (float)(y0 + h) - 3.f, (float)(x0 + w) - 3.f, (float)y0 + 3.f, 1.f, G_GRID, 0.8f);
        for (int i = 0; i < w; i++) {
            float in = lo + (float)i / (float)(w - 1) * -lo, out = in < thr ? in : thr + (in - thr) / ra;
            gy[i] = db_y((float)y0, (float)h, out, 0.f, lo);
        }
        graph_curve(x0, w, (float)(y0 + h - 2), col, 0.3f);
        float e = 20.f * fm_log2f(fm_clampf(fx.env, 1e-4f, 1.f)) * 0.30103f;
        int ie = (int)((e - lo) / -lo * (float)(w - 1)); ie = ie < 0 ? 0 : ie >= w ? w - 1 : ie;
        if (fx.env > 2e-3f) live_dot((float)(x0 + ie) + 0.5f, gy[ie], col);
        { char b[24]; fm1anx_snprintf(b, (int)sizeof b, "%s %d:1", nm, (int)(ra + 0.5f)); glabel(x0 + 5, y0 + 2, b, G_TXT); }
        break; }
    case FX_VAR_WAH: case FX_VAR_WAH_DIST: {
        float fc = fm_clampf(fx.bl_wah_f * fx.sr * 0.3183099f, 60.f, 12000.f), q = fx.v_q > 0.3f ? fx.v_q : 0.3f;
        float y0db = db_y((float)y0, (float)h, 0.f, 18.f, -30.f);
        freq_grid((float)x0, (float)y0, w, (float)h, y0db);
        for (int i = 0; i < w; i++) { float x = col_hz(i, w) / fc, x2 = x * x, d = (1.f - x2) * (1.f - x2) + x2 / (q * q); gy[i] = db_y((float)y0, (float)h, to_db(x2 / d), 18.f, -30.f); }
        graph_curve(x0, w, (float)(y0 + h - 2), col, 0.38f);
        float xc = hz_x((float)x0, w, fc); int ic = (int)(xc - (float)x0); ic = ic < 0 ? 0 : ic >= w ? w - 1 : ic;
        live_dot(xc, gy[ic], col);
        say(x0 + 5, y0 + 2, t == FX_VAR_WAH ? nm : "Wah+Dist", -1, "");
        break; }
    default: {                                                  /* distortion: the transfer curve */
        float dr = fx.v_drive, edge = fx.v_edge, cx = (float)x0 + (float)w * 0.5f, sx = (float)h * 0.42f;
        gline_h((float)x0 + 3.f, mid, (float)w - 6.f, G_GRID);
        gline_v(cx, (float)y0 + 3.f, (float)h - 6.f, G_GRID);
        aa_seg(cx - sx, mid + sx, cx + sx, mid - sx, 1.f, G_GRID, 0.8f);
        for (int i = 0; i < w; i++) {
            float x = ((float)i + 0.5f - (float)w * 0.5f) / ((float)w * 0.5f) * 1.25f;
            gy[i] = mid - shape_ui(dr * x * 0.6f, edge) * sx;
        }
        graph_curve(x0, w, mid, t == FX_VAR_DIST_ROT ? MOD_GRN : G_ORNG, 0.28f);
        { char b[24]; fm1anx_snprintf(b, (int)sizeof b, "%s x%d", nm, (int)(dr + 0.5f)); glabel(x0 + 5, y0 + 2, b, G_TXT); }
        break; }
    }
}

static void eq_graph(int32_t x0, int32_t y0, int32_t w, int32_t h)
{
    static const uint16_t bc[3] = { AN_LBLUE, RGB(46, 196, 132), G_ORNG };
    graph_frame((float)x0, (float)y0, (float)w, (float)h);
    float y0db = db_y((float)y0, (float)h, 0.f, 15.f, -15.f);
    freq_grid((float)x0, (float)y0, w, (float)h, y0db);
    for (int i = 0; i < w; i++) {
        float f = col_hz(i, w), m2 = 1.f;
        for (int b = 0; b < 3; b++) if (fx.eq_on[b]) m2 *= bq_mag2(&fx.eq[0][b], f, fx.sr);
        gy[i] = db_y((float)y0, (float)h, to_db(m2), 15.f, -15.f);
    }
    graph_curve(x0, w, y0db, k_grp_col[FM1ANX_GRP_VCF].ring, 0.35f);
    for (int b = 0; b < 3; b++) {
        float x = hz_x((float)x0, w, fx.s.eq_f[b]), y = db_y((float)y0, (float)h, fx.s.eq_g[b], 15.f, -15.f);
        aa_disc(x, y, 3.6f, bc[b], 0.35f); aa_disc(x, y, 2.f, bc[b], 1.f);
    }
    glabel(x0 + 5, y0 + 2, "EQ", G_TXT);
}

static const char *const k_dly_name[] = { "Dly LCR", "Dly LR", "Echo", "Cross Dly", "Tempo Dly", "EarlyRef1", "EarlyRef2", "Gate Rev", "Rev Gate" };
static void delay_graph(int32_t x0, int32_t y0, int32_t w, int32_t h)
{
    const fm1anx_fx_settings_t *s = &fx.s;
    int t = s->dly_type;
    float mid = (float)y0 + (float)h * 0.5f, hh = (float)h * 0.5f - 4.f, ms[4];
    for (int i = 0; i < 4; i++) ms[i] = s->dly_ms[i] > 0.f ? s->dly_ms[i] : 0.f;
    float mx = 1.f; for (int i = 0; i < 4; i++) if (ms[i] > mx) mx = ms[i];
    float W = fm_clampf(mx * 4.5f, 150.f, 2400.f), fb = s->dly_fb, fb2 = s->dly_fb2, sx = ((float)w - 8.f) / W;
    graph_frame((float)x0, (float)y0, (float)w, (float)h);
    gline_h((float)x0 + 3.f, mid, (float)w - 6.f, G_GRID);
#define TAP(MS, AMP, COL, DIR) do { float _m = (MS), _a = (AMP); if (_m >= 0.f && _m <= W && (_a > 0.03f || _a < -0.03f)) { \
        float _x = (float)x0 + 4.f + _m * sx, _l = fm_sqrtf(_a < 0.f ? -_a : _a) * hh; \
        if ((DIR) >= 0) aa_seg(_x, mid - 1.f, _x, mid - 1.f - _l, 2.f, COL, 1.f); \
        if ((DIR) <= 0) aa_seg(_x, mid + 1.f, _x, mid + 1.f + _l, 2.f, COL, 1.f); } } while (0)
    TAP(0.f, 1.f, G_GRID, 0);
    switch (t) {
    case 0: {                                                   /* LCR: three taps, then the FB delay's repeats */
        TAP(ms[0], 0.9f, AN_LBLUE, 1); TAP(ms[1], 0.9f, MOD_GRN, -1); TAP(ms[2], s->dly_clevel, G_WHITE, 0);
        float a = 0.9f; for (int k = 1; k < 24 && ms[3] > 1.f; k++) { a *= fb; TAP(ms[3] * (float)k, a, G_ORNG, 0); }
        break; }
    case 1: {
        TAP(ms[0], 0.9f, AN_LBLUE, 1); TAP(ms[1], 0.9f, MOD_GRN, -1);
        float a = 0.9f; for (int k = 1; k < 24 && ms[2] > 1.f; k++) { a *= fb; TAP(ms[0] + ms[2] * (float)k, a, AN_LBLUE, 1); TAP(ms[1] + (ms[3] > 1.f ? ms[3] : ms[2]) * (float)k, a, MOD_GRN, -1); }
        break; }
    case 2: case 3: {                                           /* echo / cross: L and R with their own feedback */
        float a = 0.9f, b = 0.9f;
        for (int k = 1; k < 24; k++) {
            if (t == 3) { TAP(ms[0] * (float)k, a, (k & 1) ? AN_LBLUE : MOD_GRN, (k & 1) ? 1 : -1); a *= fb; }
            else { TAP(ms[0] * (float)k, a, AN_LBLUE, 1); TAP(ms[2] * (float)k, b, MOD_GRN, -1); a *= fb; b *= fb2; }
        }
        break; }
    case 4: { float a = 0.9f; for (int k = 1; k < 24; k++) { TAP(ms[0] * (float)k, a, (k & 1) ? AN_LBLUE : MOD_GRN, 0); a *= fb; } break; }
    default: {                                                  /* early reflections / gate: a dense, short cluster */
        uint32_t r = 12345u; float len = t >= 7 ? 260.f : 120.f; W = len * 1.6f; sx = ((float)w - 8.f) / W;
        for (int k = 0; k < 28; k++) {
            r = r * 1664525u + 1013904223u; float u = (float)(r >> 8) / 16777216.f, m = len * ((float)k + u) / 28.f;
            float a = t == 8 ? 0.25f + 0.65f * (float)k / 28.f : t == 7 ? 0.85f : 0.9f * fm_expf(-2.5f * (float)k / 28.f);
            TAP(m, a, (k & 1) ? AN_LBLUE : MOD_GRN, (k & 1) ? 1 : -1);
        }
        break; }
    }
#undef TAP
    { char b[24]; int m = (int)(ms[0] + 0.5f); fm1anx_snprintf(b, (int)sizeof b, "%s %dms", t >= 0 && t < 9 ? k_dly_name[t] : "Delay", m); glabel(x0 + 5, y0 + 2, b, G_TXT); }
}

static const char *const k_rev_name[] = { "Hall1", "Hall2", "Hall3", "Room1", "Room2", "Stage1", "Stage2", "Plate", "WhiteRoom", "Tunnel", "Canyon", "Basement" };
static void reverb_graph(int32_t x0, int32_t y0, int32_t w, int32_t h)
{
    const fm1anx_fx_settings_t *s = &fx.s;
    float rt = fm_clampf(s->rev_time, 0.1f, 30.f), pd = s->rev_predelay_ms * 0.001f, W = fm_clampf(pd + rt * 1.15f, 0.3f, 32.f);
    float yb = (float)(y0 + h) - 3.f, H = (float)h - 9.f, er = s->rev_er, diff = s->rev_diffusion;
    float bt = 0.004f + (1.f - diff) * 0.05f;                    /* how fast the tail builds up */
    graph_frame((float)x0, (float)y0, (float)w, (float)h);
    for (int i = 0; i < w; i++) {
        float tt = (float)i / (float)(w - 1) * W - pd, a = 0.f;
        if (tt > 0.f) a = (1.f - 0.45f * er) * fm_exp2f(-9.966f * tt / rt) * (1.f - fm_expf(-tt / bt));
        gy[i] = yb - a * H;
    }
    uint16_t col = s->rev_lpf_hz < 6000.f ? RGB(120, 170, 220) : AN_LBLUE;
    graph_curve(x0, w, yb, col, 0.40f);
    uint32_t r = 777u;                                            /* the early reflections */
    for (int k = 0; k < 9 && er > 0.02f; k++) {
        r = r * 1664525u + 1013904223u;
        float tm = pd + 0.006f + 0.075f * ((float)k + (float)(r >> 8) / 16777216.f) / 9.f, a = er * (1.f - (float)k / 11.f);
        float x = (float)x0 + 0.5f + tm / W * (float)(w - 1);
        aa_seg(x, yb, x, yb - a * H * 0.9f, 1.4f, G_WHITE, 0.85f);
    }
    { char b[24]; int r10 = (int)(rt * 10.f + 0.5f); fm1anx_snprintf(b, (int)sizeof b, "%s %d.%ds", s->rev_type >= 0 && s->rev_type < 12 ? k_rev_name[s->rev_type] : "Reverb", r10 / 10, r10 % 10);
      glabel(x0 + 5, y0 + 2, b, G_TXT); }
}

static void revband_graph(int32_t x0, int32_t y0, int32_t w, int32_t h)
{
    const fm1anx_fx_settings_t *s = &fx.s;
    graph_frame((float)x0, (float)y0, (float)w, (float)h);
    float y0db = db_y((float)y0, (float)h, 0.f, 3.f, -30.f);
    freq_grid((float)x0, (float)y0, w, (float)h, y0db);
    for (int i = 0; i < w; i++) {
        float f = col_hz(i, w), xh = f / s->rev_hpf_hz, xl = f / s->rev_lpf_hz;
        float m2 = (xh * xh / (1.f + xh * xh)) / (1.f + xl * xl);
        gy[i] = db_y((float)y0, (float)h, to_db(m2), 3.f, -30.f);
    }
    graph_curve(x0, w, (float)(y0 + h - 2), AN_LBLUE, 0.35f);
    { char b[24]; fm1anx_snprintf(b, (int)sizeof b, "Rev %dHz-%dk", (int)s->rev_hpf_hz, (int)(s->rev_lpf_hz / 1000.f + 0.5f)); glabel(x0 + 5, y0 + 2, b, G_TXT); }
}

/* ---- FREE EG: the four tracks, the one being edited bold, the playhead ---- */
static void freeeg_graph(int32_t x0, int32_t y0, int32_t w, int32_t h, int draw)
{
    static const uint16_t tc[4] = { AN_LBLUE, RGB(46, 196, 132), G_ORNG, G_PINK };
    const uint8_t *c = vbuf[vcur].common, *fe = vbuf[vcur].free_eg;
    int sel = ui.m.fe_track & 3;
    float yb = (float)(y0 + h) - 3.f, H = (float)h - 6.f;
    graph_frame((float)x0, (float)y0, (float)w, (float)h);
    gline_h((float)x0 + 3.f, yb - H * 0.5f, (float)w - 6.f, G_GRID);
    for (int k = 1; k < 4; k++) gline_v((float)x0 + (float)w * (float)k / 4.f, (float)y0 + 3.f, (float)h - 6.f, G_GRID);
    for (int pass = 0; pass < 2; pass++)
        for (int t = 0; t < 4; t++) {
            if ((t == sel) != (pass == 1)) continue;
            int on = c[0x60 + 2 * t] != 0;
            const uint8_t *tr = fe + 192 * t;
            for (int i = 0; i < w; i++) {
                float fp = (float)i / (float)(w - 1) * 191.f; int i0 = (int)fp, i1 = i0 < 191 ? i0 + 1 : 191; float fr = fp - (float)i0;
                gy[i] = yb - ((float)tr[i0] + ((float)tr[i1] - (float)tr[i0]) * fr) / 255.f * H;
            }
            if (t == sel) { aa_fill(gy, 0, yb - H * 0.5f, x0, w, tc[t], 0.28f); aa_poly(gy, x0, w, 2.f, tc[t], 1.f); }
            else aa_poly(gy, x0, w, 1.2f, tc[t], on ? 0.55f : 0.2f);
        }
    {                                                  /* as AN1x Edit: where the edited scene's value clips (base + offset
                                                        * past 0 / 127), the track is cut there */
        int off = fm1anx_perf_fe_offset(c[0x60 + 2 * sel]);
        if (off >= 0) {
            float base = (float)edit_scene()[off];
            uint16_t lc = ui.m.target == FM1ANX_EDIT_S2 ? MOD_GRN : AN_LBLUE;
            float yh = yb - (128.f + (127.f - base)) / 255.f * H, yl = yb - (128.f - base) / 255.f * H;
            if (yh > (float)y0 + 2.f) aa_seg((float)x0 + 3.f, yh, (float)(x0 + w) - 3.f, yh, 1.f, lc, 0.75f);
            if (yl < yb + 1.f) aa_seg((float)x0 + 3.f, yl, (float)(x0 + w) - 3.f, yl, 1.f, lc, 0.75f);
        }
    }
    if ((newest_voice() || pf.fe_trig == 0) && !pf.fe_wait) {
        float pos = fm_clampf((float)pf.fe_pos, 0.f, 1.f), x = (float)x0 + 0.5f + pos * (float)(w - 1);
        aa_seg(x, (float)y0 + 3.f, x, (float)(y0 + h) - 3.f, 1.f, G_WHITE, 0.55f);
        const uint8_t *tr = fe + 192 * sel;
        float fp = pos * 191.f; int i0 = (int)fp, i1 = i0 < 191 ? i0 + 1 : 191;
        live_dot(x, yb - ((float)tr[i0] + ((float)tr[i1] - (float)tr[i0]) * (fp - (float)i0)) / 255.f * H, tc[sel]);
    }
    if (draw) {                                        /* FE DRAW: the points, the cursor */
        const fm1anx_fd_t *d = &ui.m.fd;
        int n = d->nseg ? d->nseg : 1;
        for (int k = 0; k <= n; k++) {
            float x = (float)x0 + 0.5f + (float)k / (float)n * (float)(w - 1), y = yb - (128.f + (float)d->val[k]) / 255.f * H;
            if (k == d->cur) {
                aa_seg(x, (float)y0 + 3.f, x, (float)(y0 + h) - 3.f, 1.2f, G_WHITE, 0.8f);
                aa_disc(x, y, 4.5f, tc[sel], 0.35f); aa_disc(x, y, 2.6f, G_WHITE, 1.f);
            } else if (n <= 64) aa_disc(x, y, n <= 32 ? 1.7f : 1.1f, G_WHITE, 0.85f);
        }
        { char b[24]; fm1anx_snprintf(b, (int)sizeof b, "%s %s", fm1anx_fd_grid_name(d->grid, c[0x5E]),
                                      fm1anx_fd_curve_name(d->curve[d->cur < n ? d->cur : n - 1]));
          int32_t tw = cv_text(-400, y0 + 2, &FONT_XS, b, G_TXT) + 400; glabel(x0 + w - tw - 6, y0 + 2, b, G_TXT); }
    }
    { char b[16]; fm1anx_snprintf(b, (int)sizeof b, "TRACK %d", sel + 1); glabel(x0 + 5, y0 + 2, b, tc[sel]); }
}

/* ---- MORPH: scene 1 (blue) and scene 2 (green) across the sound's main values, the morph white between ---- */
static const uint8_t k_morph_off[16] = {
    AN1X_S_VCO1 + AN1X_VCO_EDGE, AN1X_S_VCO2 + AN1X_VCO_EDGE, AN1X_S_VCO1 + AN1X_VCO_PW, AN1X_S_SYNC_DEPTH,
    AN1X_S_VCO1_LEVEL, AN1X_S_VCO2_LEVEL, AN1X_S_RING, AN1X_S_NOISE,
    AN1X_S_HPF_CUTOFF, AN1X_S_VCF_CUTOFF, AN1X_S_RESONANCE, AN1X_S_FEG_D,
    AN1X_S_AEG_A, AN1X_S_AEG_D, AN1X_S_AEG_R, AN1X_S_VCA_FEEDBACK };
static void morph_graph(int32_t x0, int32_t y0, int32_t w, int32_t h)
{
    const uint8_t *s1 = vbuf[vcur].scene[0], *s2 = vbuf[vcur].scene[1];
    float m = (float)ui.wheel / 127.f, yb = (float)(y0 + h) - 3.f, H = (float)h - 7.f, step = (float)(w - 1) / 15.f;
    static const struct { int a, b, g; } band[4] = { { 0, 3, FM1ANX_GRP_VCO }, { 4, 7, FM1ANX_GRP_VCF }, { 8, 11, FM1ANX_GRP_VCF }, { 12, 15, FM1ANX_GRP_VCA } };
    graph_frame((float)x0, (float)y0, (float)w, (float)h);
    for (int b = 0; b < 4; b++) {                                /* the panel sections behind */
        float xa = (float)x0 + (float)band[b].a * step - step * 0.45f + 2.f, xb = (float)x0 + (float)band[b].b * step + step * 0.45f;
        aa_rrect(xa < (float)x0 + 2.f ? (float)x0 + 2.f : xa, (float)y0 + 2.f, (xb > (float)(x0 + w) - 2.f ? (float)(x0 + w) - 2.f : xb) - xa, (float)h - 4.f, 3.f,
                 k_grp_col[band[b].g].ring, b == 2 ? 0.07f : 0.11f);
    }
    float v1[16], v2[16];
    for (int k = 0; k < 16; k++) { v1[k] = (float)s1[k_morph_off[k]] / 127.f; v2[k] = (float)s2[k_morph_off[k]] / 127.f; }
    for (int i = 0; i < w; i++) {
        float p = (float)i / step; int k = (int)p; if (k > 14) k = 14; float fr = p - (float)k;
        gy[i] = yb - (v1[k] + (v1[k + 1] - v1[k]) * fr) * H;
        gy2[i] = yb - (v2[k] + (v2[k + 1] - v2[k]) * fr) * H;
    }
    aa_fill(gy, gy2, 0.f, x0, w, G_WHITE, 0.08f);
    aa_poly(gy, x0, w, 1.3f, AN_LBLUE, 0.9f);
    aa_poly(gy2, x0, w, 1.3f, MOD_GRN, 0.9f);
    for (int i = 0; i < w; i++) gy[i] = gy[i] + (gy2[i] - gy[i]) * m;
    aa_poly(gy, x0, w, 2.2f, G_WHITE, 1.f);
    for (int k = 0; k < 16; k++) {
        float x = (float)x0 + 0.5f + (float)k * step, y = yb - (v1[k] + (v2[k] - v1[k]) * m) * H;
        aa_disc(x, y, 1.8f, G_WHITE, 1.f);
    }
    { char b[16]; fm1anx_snprintf(b, (int)sizeof b, "MW/MORPH %d%s", (ui.wheel * 100 + 63) / 127, "%"); glabel(x0 + 5, y0 + 2, b, G_TXT); }
}

/* the pages that draw a graph in the small knobs' row (the other half is a SELECT away) */
enum { GP_NONE, GP_VCF, GP_MIX, GP_VCA, GP_VAR, GP_EQ, GP_DLY, GP_REV, GP_REV2, GP_FEG, GP_MORPH, GP_FDRAW };
static int str_is(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int graph_page(void)
{
    if (ui.view != V_EDIT || ui.list) return GP_NONE;
    const char *n = fm1anx_ui_page_name(ui.m.btn, ui.m.page);
    if (str_is(n, "VCF")) return GP_VCF;
    if (str_is(n, "MIXER")) return GP_MIX;
    if (str_is(n, "VCA")) return GP_VCA;
    if (str_is(n, "VARI EF")) return GP_VAR;
    if (str_is(n, "EQ")) return GP_EQ;
    if (str_is(n, "DELAY")) return GP_DLY;
    if (str_is(n, "REVERB")) return GP_REV;
    if (str_is(n, "DLY/REV 2")) return GP_REV2;
    if (str_is(n, "FREE EG")) return GP_FEG;
    if (str_is(n, "FE DRAW")) return GP_FDRAW;
    if (str_is(n, "SCENE SETUP")) return GP_MORPH;
    return GP_NONE;
}

static void draw_graph(int gp)
{
    switch (gp) {
    case GP_VCF:   filter_graph(6, 3, 112, 36, k_grp_col[FM1ANX_GRP_VCF].ring); env_graph(122, 3, 112, 36, AN1X_S_FEG_A, 1, k_grp_col[FM1ANX_GRP_VCF].ring); break;
    case GP_MIX:   filter_graph(6, 3, 228, 36, k_grp_col[FM1ANX_GRP_VCF].ring); break;
    case GP_VCA:   env_graph(6, 3, 228, 36, AN1X_S_AEG_A, 0, k_grp_col[FM1ANX_GRP_VCA].ring); break;
    case GP_VAR:   var_graph(6, 3, 228, 36); break;
    case GP_EQ:    eq_graph(6, 3, 228, 36); break;
    case GP_DLY:   delay_graph(6, 3, 228, 36); break;
    case GP_REV:   reverb_graph(6, 3, 228, 36); break;
    case GP_REV2:  revband_graph(6, 3, 228, 36); break;
    case GP_FEG:   freeeg_graph(6, 3, 228, 36, 0); break;
    case GP_FDRAW: freeeg_graph(6, 3, 228, 36, 1); break;
    case GP_MORPH: morph_graph(6, 3, 228, 36); break;
    default: break;
    }
}

/* when to redraw: a moving graph at most every 50 ms, a still one when what it shows changed */
static uint32_t graph_sig(int gp, uint32_t now)
{
    uint32_t h = 2166136261u;
    const uint8_t *c = vbuf[vcur].common, *sc = edit_scene();
    for (int i = 0x1A; i < 0x68; i++) h = (h ^ c[i]) * 16777619u;
    for (int i = 0; i < 0x44; i++) h = (h ^ sc[i]) * 16777619u;
    h = (h ^ (uint32_t)ui.wheel) * 16777619u;
    h = (h ^ (uint32_t)ui.m.fe_track) * 16777619u;
    h = (h ^ (uint32_t)ui.m.target) * 16777619u;
    int moving = 0;
    switch (gp) {
    case GP_VCF: case GP_MIX: case GP_VCA: moving = newest_voice() != 0; break;
    case GP_VAR: { int t = fx.s.var_type; moving = t != FX_VAR_PITCH && t != FX_VAR_EXCITER && t < FX_VAR_DIST; break; }
    case GP_FEG: case GP_FDRAW:
        h = (h ^ ui.m.fd.cur) * 16777619u; h = (h ^ ui.m.fd.grid) * 16777619u;
        moving = newest_voice() != 0 || pf.fe_trig == 0;
        for (int i = 0; i < 0x300; i += 5) h = (h ^ vbuf[vcur].free_eg[i]) * 16777619u;
        break;
    default: break;
    }
    if (moving) h ^= (now / 50u) * 2654435761u;
    return h;
}
static void draw_lower(void)
{
    char name[24], val[24];
    fm1anx_slot_info_t k;
    int has, qv, half = (ui.view == V_EDIT ? ui.m.half : ui.qhalf) ^ 1;
    cv_begin(240, 76, PANEL);
    cv_rect(8, 0, 224, 1, TRACK);
    int gp = graph_page();
    if (gp) draw_graph(gp);
    else for (int i = 0; i < 4; i++) {                 /* the other half, small */
        knob_label(half * 4 + i, name, val, &has, &k, &qv);
        small_knob(30 + 60 * i, 13, name, has, &k, qv);
    }
    if (ui.view == V_EDIT) panel_strip(); else {
    /* SCENE: the morph as a macro slider, scene 1 blue to scene 2 green */
    {
        int32_t x0 = 34, w = 172, px = x0 + ui.wheel * w / 127;
        cv_text(6, 48, &FONT_XS, "S1", ui.wheel == 0 ? AN_LBLUE : TXT_DIM);
        cv_text(214, 48, &FONT_XS, "S2", ui.wheel == 127 ? MOD_GRN : TXT_DIM);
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
    uint32_t w = meter_word;
    for (int i = 0; i < 5; i++) {
        char label[2] = {"MFAIO"[i], 0};
        int xx = 5 + i * 36, level = (int)((w >> (4 * i)) & 15u);
        cv_text(xx, 1, &FONT_XS, label, TXT_DIM);
        cv_rect(xx + 10, 6, 22, 5, TRACK);
        if (level) cv_rect(xx + 10, 6, (level * 22 + 14) / 15, 5, level >= 14 ? RGB(255,172,60) : MOD_GRN);
    }
    fm1anx_snprintf(t, sizeof t, "%u/%u%s", (unsigned)((w >> 20) & 15u),
                   (unsigned)((w >> 24) & 15u), (w >> 28) ? "!" : "");
    cv_text(187, 1, &FONT_XS, t, (w >> 28) ? RGB(255,90,70) : TXT);
    t[0] = 'O'; t[1] = 'C'; t[2] = 'T'; t[3] = ' '; t[4] = set.octave < 0 ? '-' : '+';
    t[5] = (char)('0' + (set.octave < 0 ? -set.octave : set.octave)); t[6] = 0;
    x = cv_text(8, 18, &FONT_XS, t, TXT_DIM);
    uint32_t sync = clock_display;
    if (sync) {
        unsigned src = sync >> 16;
        fm1anx_snprintf(t, sizeof t, "%s%u", src == 1 ? "USB" : src == 2 ? "TRS" : src == 4 ? "HST" : "BLE", sync & 65535u);
    } else if (tempo >= 40 && tempo <= 240) fm1anx_snprintf(t, sizeof t, "%d BPM", tempo); else fm1anx_snprintf(t, sizeof t, "MIDI CLK");
    x = cv_text(x + 12, 18, &FONT_XS, t, sync ? MOD_GRN : TXT_DIM);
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

/* Hand-lettered FM1ANx. Each stroke is a trapezoid, in local pixel units.
 * The existing band canvas is reused, no full-screen bitmap or extra font. */
void app_splash(void)
{
    static const uint8_t strokes[][6] = { /* y0,y1, left/right at top and bottom */
        {0,46, 0,11, 0,11}, {0,9, 10,34, 10,34}, {18,26, 10,30, 10,30},
        {0,46, 37,47, 37,47}, {0,46, 72,82, 72,82},
        {0,31, 45,50, 56,64}, {0,31, 69,74, 55,63},
        {0,46, 99,105, 99,105}, {0,7, 99,101, 88,101}, {7,13, 88,100, 88,89},
        {0,46, 123,130, 108,114}, {0,46, 127,133, 142,148},
        {29,34, 116,140, 115,141},
        {0,46, 152,158, 152,158}, {0,46, 176,182, 176,182},
        {0,46, 153,159, 175,181},
        {16,46, 186,193, 206,213}, {16,46, 206,213, 186,193}
    };
    static const uint8_t signature[][9] = { /* plieuwski */
        {0,0,30,17,17,17,30,16,16}, {16,16,16,16,16,16,12}, {16,0,16,16,16,16,16},
        {0,0,14,17,31,16,14}, {0,0,17,17,17,17,15}, {0,0,17,17,21,21,10},
        {0,0,15,16,14,1,30}, {16,16,18,20,24,20,18}, {16,0,16,16,16,16,16}
    };
    const uint16_t ice = RGB(240,248,255), blue = RGB(87,182,255);
    lcd_fill(0, 0, 240, 240, C_BLACK);
    cv_begin(240, 64, C_BLACK);
    for (unsigned i = 0; i < sizeof strokes / sizeof strokes[0]; i++) {
        const uint8_t *s = strokes[i];
        for (int y = s[0]; y < s[1]; y++) {
            float t = (y + 0.5f - s[0]) / (s[1] - s[0]);
            float x = 9.f + (46.f - y - 0.5f) * 0.2f;
            float a = x + s[2] + t * (s[4] - s[2]);
            float b = x + s[3] + t * (s[5] - s[3]);
            uint16_t c = i < 7 ? ice : blue;
            int l = (int)a, r = (int)b;
            px_mix(l, y + 6, c, l + 1.f - a);
            if (r > l + 1) cv_rect(l + 1, y + 6, r - l - 1, 1, c);
            px_mix(r, y + 6, c, b - r);
        }
    }
    cv_blit(0, 80);
    cv_begin(240, 24, C_BLACK);
    {   /* the release's version (VERSION, without the build number) */
        char v[24] = "DSP "; int n = 4;
        for (const char *p = APP_VERSION; *p && *p != '-' && n < 23; p++) v[n++] = *p;
        v[n] = 0;
        cv_text(120 - text_w(&FONT_B, v) / 2, 3, &FONT_B, v, blue);
    }
    cv_blit(0, 148);
    cv_begin(240, 24, C_BLACK);
    int x = 73;
    for (int i = 0; i < 9; i++) {
        for (int y = 0; y < 9; y++)
            for (int k = 0; k < 5; k++)
                if (signature[i][y] & (16 >> k)) cv_rect(x + k * 2, 4 + y * 2, 2, 2, TXT);
        x += i == 1 ? 8 : i == 2 ? 6 : 13;
    }
    cv_blit(0, 192);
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
    if (render_has_taken()) {
        int v = (int)wheel_live;
        if (v != ui.wheel) { ui.wheel = v; ui.redraw = 1; }
    }
    input();
    sysex_poll();
    speak();
    if (render_has_taken() && (ui.qfollow || ui.view != V_EDIT)) {
        if (ui.qfollow) { ui.qfollow = 0; ui.redraw = 1; }
        quick_follow();
    }
    if (!(ui.view == V_EDIT && fm1anx_ui_is_fedraw(&ui.m))) ui.m.fd.track = -1;   /* FE DRAW reads the track afresh */
    fd_sysex_poll(now);
    quick_cc_flush();
    {
        static uint32_t refresh_at;
        if (refresh_pend && now - refresh_at >= 20u) { refresh_pend = 0; refresh_at = now; post(AEV_REFRESH, 0, 0, 0.f); }
    }
    sx_reply_next();
    sx_out_drain();
    if (pc_req && render_has_taken()) {                  /* program change */
        int idx = pc_req - 1;
        pc_req = 0;
        if (idx >= 0 && idx < (int)(BANK_A_N + BANK_B_N)) { if (ui.list) list_close(); voice_load((uint32_t)idx); }
    }
    {                                                /* the settings go to flash only in a pause: no key held, */
        static uint32_t busy_at;                     /* nothing sounding, for 2 s */
        int busy = ui.keys != 0;
        for (int i = 0; i < eng.nvoices && !busy; i++) busy = eng.voice[i].aeg.stage != 0;
        if (busy) busy_at = now;
        if (set_changed_at && now - busy_at < 2000u) set_changed_at = set_changed_at > now - 3000u ? set_changed_at : (now - 3000u) | 1u;
    }
    if (set_changed_at && now - set_changed_at > 3000u) {   /* settings kept a while after the last change */
        set_changed_at = 0;
        plat_store_save(OBJ_SETTINGS, &set, sizeof set);
    }
    {                                                /* the footer alone: level, CPU load, dropouts */
        static uint32_t last_cpu = 999u, last_xr, last_fd;
        uint32_t cpu = plat_cpu_pct() / 5u, xr = plat_xruns();
        static uint32_t shown, shown_clock;
        int fd = shown != meter_word || shown_clock != clock_display;
        if (fd && now - last_fd >= 40u) { shown = meter_word; shown_clock = clock_display; }
        if ((peak_q >> 5) != (last_peak >> 5)) { last_peak = peak_q; fd = 1; }
        if (cpu != last_cpu || xr != last_xr) { last_cpu = cpu; last_xr = xr; fd = 1; }
        if (fd && !ui.redraw && now - last_fd >= 40u) { last_fd = now; draw_footer(); }
    }
    uint32_t links = (uint32_t)plat_ble_connected() | ((uint32_t)plat_ble_device() << 1);
    if (links != last_ble) { last_ble = links; ui.redraw = 1; }
    if (ui.msg_until && now >= ui.msg_until) { ui.msg_until = 0; ui.redraw = 1; }
    /* drawing takes the main loop: at most ~33 full screens and ~50 knob redraws a second, so the keys, MIDI and
     * the knobs are read on time while a knob is turned or a chord is played */
    static uint32_t last_draw, last_kdraw;
    if (ui.redraw) {
        if (now - last_draw >= 30u) { ui.redraw = 0; ui.redraw_k = 0; last_draw = last_kdraw = now; draw(); }
    } else if (ui.redraw_k) {
        if (ui.list || ui.view == V_STORE) { ui.redraw_k = 0; ui.redraw = 1; }   /* (not over a list) */
        else if (now - last_kdraw >= 20u) {
            ui.redraw_k = 0; last_kdraw = now;
            draw_knobs();
            if (graph_page() || ui.view == V_HOME) draw_lower();
        }
    } else if (ui.view == V_EDIT && !ui.list) {        /* the knobs follow their modulation, ~30 times a second */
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
                static uint32_t last_g;
                uint32_t g = graph_sig(graph_page(), now);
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
    if (!strcmp(what, "lit_notes")) *got = (int)lit_notes;
    else if (!strcmp(what, "ext_bpm")) *got = clock_display & 65535u;
    else if (!strcmp(what, "ble_menu")) *got = host_ui.open;
    else if (!strcmp(what, "octave")) *got = set.octave;
    else if (!strcmp(what, "voice")) *got = set.voice;
    else if (!strcmp(what, "vdirty")) *got = ui.vdirty;
    else if (!strcmp(what, "view")) *got = ui.view;
    else if (!strcmp(what, "page")) *got = ui.m.btn * 100 + ui.m.page * 10 + ui.m.half;
    else if (!strcmp(what, "target")) *got = ui.m.target;
    else if (!strcmp(what, "morph")) *got = (ui.wheel * 64 + 63) / 127;
    else if (!strcmp(what, "meter_path")) {
        uint32_t w = meter_word;
        *got = 1;
        for (int j = 0; j < 5; j++) if (!((w >> (4 * j)) & 15u)) *got = 0;
    }
    else if (!strcmp(what, "sound")) *got = signal_present;
    else if (!strcmp(what, "output_sound")) *got = peak_q > 20;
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

/* fm1anx: menu model tests. plieuwski */
#include <stdio.h>
#include <string.h>
#include "fm1anx_ui.h"
#include "fm1anx_engine.h"
#include "fm1anx_fx.h"
#include "fm1anx_perf.h"

static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)

int main(void)
{
    static an1x_voice_t v; memset(&v, 0, sizeof v); v.have = 1;
    for (int sc = 0; sc < 2; sc++) { v.scene[sc][AN1X_S_VCF_CUTOFF] = 64; v.scene[sc][AN1X_S_RESONANCE] = 25; }
    {   /* Free EG drawing: grid on the tempo, rendered into the AN1x's 192 steps, read back the same */
        static fm1anx_fd_t d; uint8_t trk[192], back[192];
        fm1anx_fd_init(&d);
        CHECK(fm1anx_fd_segments(4, 3) == 16 && fm1anx_fd_segments(3, 2) == 6 && fm1anx_fd_segments(6, 9) == 128, "fe draw grid");
        memset(trk, 128, sizeof trk);
        fm1anx_fd_load(&d, trk, 16);
        fm1anx_fd_shape(&d, FM1ANX_FD_SH_UP);
        fm1anx_fd_render(&d, trk);
        CHECK(trk[0] == 64 && trk[191] == 192 && trk[96] > 126 && trk[96] < 131, "fe draw ramp");
        d.val[16] = 127; d.val[0] = -127; d.curve[0] = FM1ANX_FD_STEP; fm1anx_fd_render(&d, trk);
        int ok = 1; for (int i = 0; i < 192; i++) ok &= trk[i] >= 1 && trk[i] <= 255;
        CHECK(ok && trk[0] == 1 && trk[191] == 255 && trk[5] == 1, "fe draw range 1..255, step holds");
        static fm1anx_fd_t e; fm1anx_fd_init(&e); fm1anx_fd_load(&e, trk, 16); fm1anx_fd_render(&e, back);
        int same = 1; for (int k = 0; k <= 16; k++) same &= e.val[k] == d.val[k];
        CHECK(same, "fe draw points read back from the steps");
        d.slew = 127; fm1anx_fd_render(&d, back);
        CHECK(back[100] != trk[100] || back[13] != trk[13], "fe draw slew smooths");
    }
    v.common[0x10] = 120 >> 7; v.common[0x11] = 120 & 127;
    fm1anx_ui_t ui; fm1anx_ui_init(&ui, &v);
    char t[48], nm[16], val[16];

    /* every section: 8 settings per page, pages listed */
    int total = 0;
    for (int b = 0; b < FM1ANX_BTN_COUNT; b++) {
        printf("%-4s:", (const char *[]){ "FX", "OSC", "VCF", "MOD", "MTX", "UTL", "ARP" }[b]);
        for (int pg = 0; pg < fm1anx_ui_page_count(b); pg++) { printf(" %s", fm1anx_ui_page_name(b, pg)); total++; }
        printf("\n");
        CHECK(fm1anx_ui_page_count(b) > 0, "section has pages");
    }

    /* button: its place in the panel's list, again = next page; SELECT: A -> B -> next page */
    fm1anx_ui_button(&ui, FM1ANX_BTN_OSC);
    CHECK(ui.page == 0 && ui.half == 0 && !strcmp(fm1anx_ui_page_name(ui.btn, 0), "SYNC/FM"), "OSC opens SYNC/FM 1A");
    fm1anx_ui_button(&ui, FM1ANX_BTN_OSC); CHECK(!strcmp(fm1anx_ui_page_name(ui.btn, ui.page), "VCO1"), "SEL: SYNC/FM, VCO1");
    v.scene[0][AN1X_S_ALGORITHM] = 1;
    fm1anx_ui_set(&ui, 0, 2); fm1anx_ui_label(&ui, 0, nm, val, sizeof val);
    CHECK(!strcmp(val, "innr1"), "sync waveform 2");
    fm1anx_ui_set(&ui, 0, 4); fm1anx_ui_label(&ui, 0, nm, val, sizeof val);
    CHECK(!strcmp(val, "innr3"), "sync waveform 4");
    v.scene[0][AN1X_S_ALGORITHM] = 0;
    fm1anx_ui_set(&ui, 0, 2); fm1anx_ui_label(&ui, 0, nm, val, sizeof val);
    CHECK(!strcmp(val, "saw2"), "non-sync waveform 2");
    fm1anx_ui_set(&ui, 0, 0);
    fm1anx_ui_button(&ui, FM1ANX_BTN_VCF);
    CHECK(!strcmp(fm1anx_ui_page_name(ui.btn, ui.page), "VCF") && fm1anx_ui_group(&ui) == FM1ANX_GRP_VCF, "VCF opens VCF");
    int p0 = ui.page;
    fm1anx_ui_select(&ui, 1); CHECK(ui.page == p0 && ui.half == 1, "select -> B");
    fm1anx_ui_select(&ui, 1); CHECK(ui.page == p0 + 1 && ui.half == 0, "select -> next page A");
    CHECK(!strcmp(fm1anx_ui_page_name(ui.btn, ui.page), "MIXER"), "VCF then MIXER");
    fm1anx_ui_select(&ui, -1); CHECK(ui.page == p0 && ui.half == 1, "select back");
    fm1anx_ui_button(&ui, FM1ANX_BTN_VCF); CHECK(ui.page == p0 + 1 && ui.half == 0, "button again -> next page");
    fm1anx_ui_button(&ui, FM1ANX_BTN_MTX); CHECK(fm1anx_ui_is_matrix(&ui) && fm1anx_ui_row(&ui) == FM1ANX_ROW_SCENE, "EDIT: matrix row 1");
    fm1anx_ui_title(&ui, t, sizeof t); printf("title: %s\n", t);
    fm1anx_ui_button(&ui, FM1ANX_BTN_VCF); fm1anx_ui_button(&ui, FM1ANX_BTN_OSC);
    fm1anx_ui_select(&ui, -1); fm1anx_ui_title(&ui, t, sizeof t); printf("wrap back: %s\n", t);
    CHECK(ui.page == fm1anx_ui_page_count(FM1ANX_BTN_OSC) - 1 && ui.half == 1, "select wraps");

    /* VCF knob group, half B: K1 = VCF Cutoff (knob 5 on the AN1x), with pickup */
    fm1anx_ui_button(&ui, FM1ANX_BTN_OSC); fm1anx_ui_button(&ui, FM1ANX_BTN_VCF);
    fm1anx_ui_select(&ui, 1);
    int r = fm1anx_ui_pot(&ui, 0, 0.9f);
    CHECK(r == 0 && v.scene[0][AN1X_S_VCF_CUTOFF] == 64, "no jump before pickup");
    r = fm1anx_ui_pot(&ui, 0, 0.3f);              /* crosses 64/127 */
    CHECK(r & FM1ANX_UI_CHANGED, "picked up after crossing");
    printf("cutoff after pickup: %d (scene2 %d)\n", v.scene[0][AN1X_S_VCF_CUTOFF], v.scene[1][AN1X_S_VCF_CUTOFF]);
    CHECK(v.scene[1][AN1X_S_VCF_CUTOFF] == 64, "S1 edit leaves scene 2");
    fm1anx_ui_label(&ui, 5, nm, val, sizeof nm); printf("knob 6: %s = %s\n", nm, val);
    CHECK(!strcmp(val, "0"), "resonance shows offset 25 = 0");

    /* both scenes */
    fm1anx_ui_set_target(&ui, FM1ANX_EDIT_BOTH);
    fm1anx_ui_set(&ui, 4, 100);
    CHECK(v.scene[0][AN1X_S_VCF_CUTOFF] == 100 && v.scene[1][AN1X_S_VCF_CUTOFF] == 100, "S1+2 edits both");

    /* 2-byte value: FEG depth = knob 7 */
    fm1anx_ui_set(&ui, 6, 128 + 40);
    fm1anx_ui_label(&ui, 6, nm, val, sizeof nm); printf("%s = %s (bytes %d %d)\n", nm, val,
        v.scene[0][AN1X_S_FEG_DEPTH], v.scene[0][AN1X_S_FEG_DEPTH + 1]);
    CHECK(!strcmp(val, "40") && v.scene[0][AN1X_S_FEG_DEPTH] == 1 && v.scene[0][AN1X_S_FEG_DEPTH + 1] == 40, "2-byte FEG depth");

    /* Ctrl Matrix (MOD page 3): Set No cursor, then Param / Source / Depth of that set */
    fm1anx_ui_set_target(&ui, FM1ANX_EDIT_S1);
    fm1anx_ui_button(&ui, FM1ANX_BTN_UTL); fm1anx_ui_button(&ui, FM1ANX_BTN_MTX); fm1anx_ui_button(&ui, FM1ANX_BTN_MTX);
    CHECK(!strcmp(fm1anx_ui_page_name(ui.btn, ui.page), "CTRL MATRIX"), "EDIT twice: CTRL MATRIX");
    r = fm1anx_ui_set(&ui, 0, 4);                  /* Set No 5 */
    CHECK(r == FM1ANX_UI_VIEW, "Set No only changes the view");
    r = fm1anx_ui_set(&ui, 2, 111) | fm1anx_ui_set(&ui, 1, 34) | fm1anx_ui_set(&ui, 3, 64);
    CHECK(r & FM1ANX_UI_REFRESH, "matrix edit asks for refresh");
    CHECK(v.scene[0][AN1X_S_MATRIX + 12] == 111 && v.scene[0][AN1X_S_MATRIX + 13] == 34, "set 5 written");
    for (int s = 0; s < 8; s++) { fm1anx_ui_label(&ui, s, nm, val, sizeof nm); printf("MTX %s = %s%s", nm, val, s == 3 ? "\n" : s == 7 ? "\n" : " | "); }
    fm1anx_ui_set(&ui, 4, 16);                     /* half B cursor -> common C1 */
    fm1anx_ui_set(&ui, 5, 4);                      /* Dly Return */
    fm1anx_ui_label(&ui, 5, nm, val, sizeof nm); printf("C1 %s = %s\n", nm, val);
    CHECK(v.common[0x15] == 4 && !strcmp(val, "Dly Return"), "common matrix via Set No C1");

    /* live: engine + perf follow the edits */
    static fm1anx_engine_t E; static fm1anx_fx_t F; static fm1anx_perf_t P;
    fm1anx_init(&E, 48000, 8); fm1anx_fx_init(&F, 48000); fm1anx_perf_init(&P, &E, &F, 48000);
    fm1anx_perf_set_patch(&P, &v);
    int pp, dd; const char *kn; fm1anx_perf_knob_info(&P, 5, &pp, &dd, &kn);
    printf("knob 5 after load: %s\n", kn);
    CHECK(!strcmp(kn, "VCF Cutoff"), "matrix edit seen by perf");
    fm1anx_ui_button(&ui, FM1ANX_BTN_ARP);
    fm1anx_perf_note_on(&P, 60, 100);
    r = fm1anx_ui_set(&ui, 2, 19);                 /* arp type DAHouse */
    if (r & FM1ANX_UI_REFRESH) fm1anx_perf_refresh(&P);
    CHECK(P.arp_type == 19 && P.nheld == 1, "refresh keeps held notes");
    v.common[0x51] = 1; fm1anx_ui_set(&ui, 2, 24);
    fm1anx_ui_label(&ui, 2, nm, val, sizeof nm); printf("SEQ %s = %s\n", nm, val);
    CHECK(!strcmp(val, "C#1:Usr025"), "step SEQ C#1 assign label");
    v.common[0x51] = 0; fm1anx_ui_set(&ui, 2, 19);
    fm1anx_ui_label(&ui, 2, nm, val, sizeof nm); printf("ARP %s = %s\n", nm, val);
    fm1anx_ui_select(&ui, 1); fm1anx_ui_select(&ui, 1);       /* ARP B -> PLAY EF A */
    fm1anx_ui_label(&ui, 3, nm, val, sizeof nm); printf("PLAY EF %s = %s\n", nm, val);
    CHECK(!strcmp(val, "120 BPM"), "tempo label");

    /* Free EG: Track No cursor; track param names come from the menu entries */
    fm1anx_ui_button(&ui, FM1ANX_BTN_OSC); fm1anx_ui_button(&ui, FM1ANX_BTN_MOD); fm1anx_ui_button(&ui, FM1ANX_BTN_MOD);
    CHECK(!strcmp(fm1anx_ui_page_name(ui.btn, ui.page), "FREE EG"), "LFO: PEG/LFO, FREE EG");
    fm1anx_ui_set(&ui, 4, 2);                      /* Track No 3 */
    fm1anx_ui_set(&ui, 6, 3);
    CHECK((v.common[0x61 + 4] & 3) == 3, "track 3 scene sw written");
    for (int d = 1; d <= 56; d++) {
        fm1anx_ui_set(&ui, 5, d); fm1anx_ui_label(&ui, 5, nm, val, sizeof nm);
        if (d >= 2) CHECK(strcmp(val, "off"), "every Free EG param has a name");
        if (d == 44) printf("FE param 44 = %s\n", val);
    }

    printf("%d pages, 8 settings per page\n", total);
    {   /* RANDOMIZE: same seed same result, ranges kept, volume and coarse pitch untouched */
        static an1x_voice_t a, b;
        memcpy(&a, &v, sizeof a); a.scene[0][AN1X_S_VCA_VOLUME] = 100; a.scene[0][AN1X_S_VCO1 + AN1X_VCO_PITCH] = 64;
        memcpy(&b, &a, sizeof b);
        fm1anx_ui_randomize(&a, 42, 0.2f); fm1anx_ui_randomize(&b, 42, 0.2f);
        if (memcmp(&a, &b, sizeof a)) { printf("FAIL: randomize not repeatable\n"); fails++; }
        if (a.scene[0][AN1X_S_VCA_VOLUME] != 100 || a.scene[0][AN1X_S_VCO1 + AN1X_VCO_PITCH] != 64) { printf("FAIL: randomize moved volume/pitch\n"); fails++; }
        int moved = 0;
        for (int i = 0; i < AN1X_SCENE_SIZE; i++) moved += a.scene[0][i] != v.scene[0][i];
        if (moved < 10 || a.scene[0][AN1X_S_VCO1] > 6 || a.scene[0][AN1X_S_VCF_TYPE] > 5) { printf("FAIL: randomize moved %d\n", moved); fails++; }
        printf("randomize: %d scene-1 bytes moved, cutoff %d -> %d\n", moved, v.scene[0][AN1X_S_VCF_CUTOFF], a.scene[0][AN1X_S_VCF_CUTOFF]);
    }
    ui.btn = FM1ANX_BTN_FX;
    for (int i = 0; i < fm1anx_ui_page_count(ui.btn); i++) {
        ui.page = i;
        const char *page = fm1anx_ui_page_name(ui.btn, i);
        if (!strcmp(page, "DELAY")) {
            v.common[0x30] = 0;
            fm1anx_ui_set(&ui, 2, 2143);
            fm1anx_ui_label(&ui, 2, nm, val, sizeof val);
            CHECK(!strcmp(val, "214.4 ms"), "LCR nominal time");
            fm1anx_ui_label(&ui, 5, nm, val, sizeof val);
            CHECK(!strcmp(nm, "Cch Level"), "LCR P4");
            fm1anx_ui_set(&ui, 6, 160);
            fm1anx_ui_label(&ui, 6, nm, val, sizeof val);
            CHECK(!strcmp(val, "+61"), "delay feedback above 127");
        } else if (!strcmp(page, "REVERB")) {
            fm1anx_ui_set(&ui, 2, 25);
            fm1anx_ui_label(&ui, 2, nm, val, sizeof val);
            CHECK(!strcmp(val, "2.8 s"), "reverb time display");
        }
    }
    if (!fails) printf("all ui tests passed\n");
    return fails != 0;
}

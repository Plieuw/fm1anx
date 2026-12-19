/* fm1anx: every voice of a .syx played the way it is set up, into one WAV (a listening check):
 *   ./build/demo voices.syx out.wav [patterns.syx]
 * A voice with its arpeggio / step SEQ on: a C major chord held 5 s, so the pattern runs at the voice's tempo.
 * Any other voice: the chord (2 s), a short melody, then one note held while the SCENE knob morphs scene 1 -> 2
 * and the mod wheel comes up. Each voice starts fresh (its effects, Free EG, matrix as stored), 0.4 s apart.
 * plieuwski */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "an1x_sysex.h"
#include "fm1anx_engine.h"
#include "fm1anx_fx.h"
#include "fm1anx_perf.h"
#define SR 48000

static an1x_voice_t voices[128];
static int have[128];
static uint8_t upat[128 * AN1X_SEQ_SIZE];

static int load(const char *path, int patterns)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return 0; }
    static uint8_t buf[AN1X_SYSEX_MAX];
    an1x_sysex_rx_t rx; an1x_sysex_rx_init(&rx, buf, sizeof buf);
    static an1x_voice_t tmp; an1x_sysex_info_t in; int c, n = 0;
    while ((c = fgetc(f)) != EOF) {
        memset(&in, 0, sizeof in);
        if (!an1x_sysex_rx_byte(&rx, (uint8_t)c, &tmp, &in) || in.result != AN1X_OK) continue;
        if (!patterns && in.user_voice >= 0) { voices[in.user_voice] = tmp; have[in.user_voice] = 1; n++; }
        if (patterns && in.user_pattern >= 0) { memcpy(upat + AN1X_SEQ_SIZE * in.user_pattern, in.data, AN1X_SEQ_SIZE); n++; }
    }
    fclose(f);
    return n;
}

static void put16(FILE *f, int x) { fputc(x & 255, f); fputc((x >> 8) & 255, f); }
static void put32(FILE *f, long x) { put16(f, (int)(x & 0xFFFF)); put16(f, (int)((x >> 16) & 0xFFFF)); }

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: %s voices.syx out.wav [patterns.syx]\n", argv[0]); return 1; }
    int nv = load(argv[1], 0), np = argc > 3 ? load(argv[3], 1) : 0;
    printf("%d voices, %d patterns\n", nv, np);
    const int per = SR * 6, gap = SR * 2 / 5;
    long total = 0;
    for (int k = 0; k < 128; k++) if (have[k]) total += per + gap;
    int16_t *pcm = calloc((size_t)total * 2, sizeof(int16_t));
    static fm1anx_engine_t eng; static fm1anx_fx_t fx; static fm1anx_perf_t pf;
    static float l[FM1ANX_BLOCK], r[FM1ANX_BLOCK];
    long at = 0;
    for (int k = 0; k < 128; k++) {
        if (!have[k]) continue;
        fm1anx_init(&eng, SR, 8); fm1anx_fx_init(&fx, SR); fm1anx_perf_init(&pf, &eng, &fx, SR);
        if (np) fm1anx_perf_set_user_patterns(&pf, upat);
        fm1anx_perf_set_patch(&pf, &voices[k]);
        int arp = voices[k].common[0x50] & 1;
        struct { float t; int on, note, vel; } ev[32]; int ne = 0;
#define E(T, O, N, V) (ev[ne].t = (T), ev[ne].on = (O), ev[ne].note = (N), ev[ne].vel = (V), ne++)
        if (arp) { E(0.f, 1, 48, 100); E(0.f, 1, 52, 100); E(0.f, 1, 55, 100); E(5.f, 0, 48, 0); E(5.f, 0, 52, 0); E(5.f, 0, 55, 0); }
        else {
            E(0.f, 1, 48, 100); E(0.f, 1, 55, 90); E(0.f, 1, 60, 90); E(0.f, 1, 64, 85);
            E(1.8f, 0, 48, 0); E(1.8f, 0, 55, 0); E(1.8f, 0, 60, 0); E(1.8f, 0, 64, 0);
            static const int mel[6] = {60, 62, 64, 67, 64, 72};
            for (int i = 0; i < 6; i++) { E(2.1f + 0.26f * (float)i, 1, mel[i], 100); E(2.1f + 0.26f * (float)i + 0.22f, 0, mel[i], 0); }
            E(3.8f, 1, 60, 100); E(5.6f, 0, 60, 0);
        }
        int ei = 0;
        char nm[11]; an1x_voice_name(&voices[k], nm);
        for (int pos = 0; pos < per + gap; pos += FM1ANX_BLOCK) {
            float t = (float)pos / SR;
            while (ei < ne && ev[ei].t <= t) {
                if (ev[ei].on) fm1anx_perf_note_on(&pf, ev[ei].note, ev[ei].vel); else fm1anx_perf_note_off(&pf, ev[ei].note);
                ei++;
            }
            if (!arp && t >= 3.8f && t < 5.6f) {
                float m = (t - 3.8f) / 1.6f; if (m > 1.f) m = 1.f;
                fm1anx_perf_set_morph(&pf, m);
                fm1anx_perf_cc(&pf, 1, (int)(m * 100.f));
            }
            int m = per + gap - pos < FM1ANX_BLOCK ? per + gap - pos : FM1ANX_BLOCK;
            fm1anx_perf_process(&pf, l, r, m);
            for (int i = 0; i < m; i++) {
                float a = fmaxf(-1.f, fminf(1.f, isfinite(l[i]) ? l[i] : 0.f)), b = fmaxf(-1.f, fminf(1.f, isfinite(r[i]) ? r[i] : 0.f));
                if (pos + i >= per) { float g = 1.f - (float)(pos + i - per) / (float)gap; a *= g; b *= g; }
                pcm[2 * (at + pos + i)] = (int16_t)lrintf(a * 32767.f);
                pcm[2 * (at + pos + i) + 1] = (int16_t)lrintf(b * 32767.f);
            }
        }
        printf("%3d %-10s %s\n", k + 1, nm, arp ? (voices[k].common[0x51] & 1 ? "step SEQ" : "arpeggio") : "");
        at += per + gap;
    }
    FILE *f = fopen(argv[2], "wb");
    fwrite("RIFF", 1, 4, f); put32(f, 36 + total * 4); fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16); put16(f, 1); put16(f, 2); put32(f, SR); put32(f, SR * 4); put16(f, 4); put16(f, 16);
    fwrite("data", 1, 4, f); put32(f, total * 4);
    fwrite(pcm, sizeof(int16_t), (size_t)total * 2, f);
    fclose(f);
    return 0;
}

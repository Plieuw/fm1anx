/* Resonance listening test: one saw note, cutoff swept low->high->low (via scene
 * morph), repeated at resonance 0, 40, 80, 110, 127 for LPF24, then LPF12 and BPF.
 * Uses a voice from a .syx only as a carrier; scenes are overwritten.
 *   ./build/reso_demo file.syx out.wav
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "an1x_sysex.h"
#include "fm1anx_engine.h"

#define SR 48000

static void put16(FILE *f, int x) { fputc(x & 255, f); fputc((x >> 8) & 255, f); }
static void put32(FILE *f, long x) { put16(f, (int)(x & 0xFFFF)); put16(f, (int)((x >> 16) & 0xFFFF)); }

static void scene_init(uint8_t *s, int cutoff, int res, int type)
{
    s[AN1X_S_VOICE_MODE] = 1;                                     /* mono */
    s[AN1X_S_PEG_DEPTH] = 64; s[AN1X_S_PEG_DECAY] = 64; s[AN1X_S_ALGORITHM] = 0; s[AN1X_S_SYNC_PITCH] = 64; s[AN1X_S_SYNC_DEPTH] = 64;
    s[AN1X_S_FM_DEPTH] = 64; s[AN1X_S_PB_UP] = 66; s[AN1X_S_PB_DOWN] = 62; s[AN1X_S_SYNC_MODSW] = 3; s[AN1X_S_PEG_SW] = 3;
    s[AN1X_S_LFO1_SPEED + 1] = 32; s[AN1X_S_LFO2_SPEED + 1] = 88;
    for (int v = 0; v < 2; v++) {
        uint8_t *o = s + (v ? AN1X_S_VCO2 : AN1X_S_VCO1);
        o[AN1X_VCO_WAVE] = 0; o[AN1X_VCO_PITCH] = 64; o[AN1X_VCO_FINE] = 64; o[AN1X_VCO_EDGE] = 127;
        o[AN1X_VCO_PW] = 64; o[AN1X_VCO_PWM_DEPTH] = 64; o[AN1X_VCO_PMOD_MSB] = 1; o[AN1X_VCO_PMOD_LSB] = 0; o[AN1X_VCO_PWM_SRC] = 0; o[AN1X_VCO_PMOD_DEPTH] = 0;
    }
    s[AN1X_S_VCO1_LEVEL] = 127; s[AN1X_S_VCO2_LEVEL] = 0; s[AN1X_S_RING] = 0; s[AN1X_S_NOISE] = 0;
    s[AN1X_S_FEG_A] = 0; s[AN1X_S_FEG_D] = 64; s[AN1X_S_FEG_S] = 127; s[AN1X_S_FEG_R] = 30;
    s[AN1X_S_HPF_CUTOFF] = 0; s[AN1X_S_VCF_TYPE] = (uint8_t)type;
    s[AN1X_S_VCF_CUTOFF] = (uint8_t)cutoff; s[AN1X_S_RESONANCE] = (uint8_t)res;
    s[AN1X_S_FEG_DEPTH] = 1; s[AN1X_S_FEG_DEPTH + 1] = 0; s[AN1X_S_FEG_VEL] = 64; s[AN1X_S_VCF_KEYTRK] = 64; s[AN1X_S_VCF_MOD] = 64;
    s[AN1X_S_AEG_A] = 0; s[AN1X_S_AEG_D] = 64; s[AN1X_S_AEG_S] = 127; s[AN1X_S_AEG_R] = 20;
    s[AN1X_S_VCA_FEEDBACK] = 0; s[AN1X_S_VCA_VOLUME] = 110; s[AN1X_S_AEG_VEL] = 64; s[AN1X_S_VCA_MOD] = 64;
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: %s any.syx out.wav\n", argv[0]); return 1; }
    static an1x_voice_t patch;                     /* scenes are fully overwritten below */
    (void)argv[1];

    struct { int res, type; } runs[] = { {0,0},{40,0},{80,0},{110,0},{127,0},{90,2},{100,3} };
    const int nr = sizeof runs / sizeof runs[0], seg = SR * 4, total = seg * nr;
    float *out = calloc((size_t)total, sizeof(float));
    static fm1anx_engine_t eng;
    fm1anx_init(&eng, SR, 1);
    fm1anx_set_patch(&eng, &patch);
    for (int r = 0; r < nr; r++) {
        memset(&patch, 0, sizeof patch);
        scene_init(patch.scene[0], 15, runs[r].res, runs[r].type);
        scene_init(patch.scene[1], 120, runs[r].res, runs[r].type);
        fm1anx_note_on(&eng, 36, 100);
        for (int pos = 0; pos < seg; pos += FM1ANX_BLOCK) {
            float t = (float)pos / seg;                              /* 0..1 */
            fm1anx_set_morph(&eng, t < 0.5f ? t * 2.f : 2.f - t * 2.f);
            if (pos == seg - SR / 4) fm1anx_note_off(&eng, 36);
            fm1anx_render(&eng, out + r * seg + pos, FM1ANX_BLOCK);
        }
        float pk = 0; for (int i = r * seg; i < (r + 1) * seg; i++) pk = fmaxf(pk, fabsf(out[i]));
        printf("type %d res %3d peak %.2f\n", runs[r].type, runs[r].res, pk);
    }
    FILE *f = fopen(argv[2], "wb");
    fwrite("RIFF", 1, 4, f); put32(f, 36 + total * 2); fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16); put16(f, 1); put16(f, 1); put32(f, SR); put32(f, SR * 2); put16(f, 2); put16(f, 16);
    fwrite("data", 1, 4, f); put32(f, total * 2);
    for (int i = 0; i < total; i++) put16(f, (int)lrintf(fmaxf(-1.f, fminf(1.f, out[i])) * 32767.f));
    fclose(f);
    free(out);
    return 0;
}

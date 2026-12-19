/* Host renderer: play an AN1x voice from a .syx through the fm1anx engine.
 *   ./build/render file.syx VOICE out.wav [dry]   (VOICE = 1..128, stereo, with AN1x effects unless "dry")
 * Plays: a chord, a short melody, then one held note while morphing scene 1 -> 2.
 * Prints peak/RMS/NaN count and render speed.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "an1x_sysex.h"
#include "fm1anx_engine.h"
#include "fm1anx_fx.h"

#define SR 48000

static int load_voice(const char *path, int want, an1x_voice_t *v, char *name)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return 0; }
    static uint8_t buf[AN1X_SYSEX_MAX];
    an1x_sysex_rx_t rx; an1x_sysex_rx_init(&rx, buf, sizeof buf);
    an1x_voice_t tmp; an1x_sysex_info_t info; int c, found = 0;
    while ((c = fgetc(f)) != EOF) {
        memset(&info, 0, sizeof info);
        if (an1x_sysex_rx_byte(&rx, (uint8_t)c, &tmp, &info) && info.result == AN1X_OK
            && info.user_voice == want - 1) { *v = tmp; found = 1; break; }
    }
    fclose(f);
    if (found) an1x_voice_name(v, name);
    return found;
}

static void put16(FILE *f, int x) { fputc(x & 255, f); fputc((x >> 8) & 255, f); }
static void put32(FILE *f, long x) { put16(f, (int)(x & 0xFFFF)); put16(f, (int)((x >> 16) & 0xFFFF)); }

int main(int argc, char **argv)
{
    if (argc < 4) { fprintf(stderr, "usage: %s file.syx VOICE out.wav\n", argv[0]); return 1; }
    static an1x_voice_t patch; char name[11];
    if (!load_voice(argv[1], atoi(argv[2]), &patch, name)) { fprintf(stderr, "voice not found\n"); return 1; }

    static fm1anx_engine_t eng;
    fm1anx_init(&eng, SR, 8);
    fm1anx_set_patch(&eng, &patch);
    static fm1anx_fx_t fx;
    fm1anx_fx_init(&fx, SR);
    int use_fx = !(argc > 4 && strcmp(argv[4], "dry") == 0);
    if (use_fx) fm1anx_fx_from_patch(&fx, &patch);

    const int total = SR * 12;
    float *out = calloc((size_t)total, sizeof(float));
    float *outr = calloc((size_t)total, sizeof(float));
    struct { float t; int on, note, vel; } ev[] = {
        {0.0f,1,48,100},{0.0f,1,55,90},{0.0f,1,60,90},{0.0f,1,64,80},
        {2.0f,0,48,0},{2.0f,0,55,0},{2.0f,0,60,0},{2.0f,0,64,0},
        {3.0f,1,36,110},{3.4f,0,36,0},{3.5f,1,43,100},{3.9f,0,43,0},{4.0f,1,48,120},{4.4f,0,48,0},
        {4.5f,1,60,70},{4.9f,0,60,0},{5.0f,1,67,100},{5.4f,0,67,0},{5.5f,1,72,127},{6.2f,0,72,0},
        {7.0f,1,48,100},{10.5f,0,48,0},
    };
    int ne = sizeof ev / sizeof ev[0], ei = 0;
    clock_t t0 = clock();
    for (int pos = 0; pos < total; pos += FM1ANX_BLOCK) {
        float t = (float)pos / SR;
        while (ei < ne && ev[ei].t <= t) {
            if (ev[ei].on) fm1anx_note_on(&eng, ev[ei].note, ev[ei].vel); else fm1anx_note_off(&eng, ev[ei].note);
            ei++;
        }
        fm1anx_set_morph(&eng, t < 7.f ? 0.f : (t - 7.f) / 3.f);    /* morph sweep 7..10 s */
        int m = total - pos < FM1ANX_BLOCK ? total - pos : FM1ANX_BLOCK;
        fm1anx_render(&eng, out + pos, m);
        if (use_fx) {
            fm1anx_fx_set_var_drywet(&fx, eng.s.v[0x42]);    /* scene byte 0x42 = variation D:W */
            fm1anx_fx_process(&fx, out + pos, out + pos, outr + pos, m);
        } else memcpy(outr + pos, out + pos, sizeof(float) * (size_t)m);
    }
    double secs = (double)(clock() - t0) / CLOCKS_PER_SEC;

    double peak = 0, rms = 0; int nans = 0;
    for (int i = 0; i < total; i++) {
        if (!isfinite(out[i])) { nans++; out[i] = 0; }
        if (!isfinite(outr[i])) { nans++; outr[i] = 0; }
        double a = fmax(fabs(out[i]), fabs(outr[i])); if (a > peak) peak = a; rms += out[i] * out[i];
    }
    rms = sqrt(rms / total);

    FILE *f = fopen(argv[3], "wb");
    fwrite("RIFF", 1, 4, f); put32(f, 36 + total * 4); fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16); put16(f, 1); put16(f, 2); put32(f, SR); put32(f, SR * 4); put16(f, 4); put16(f, 16);
    fwrite("data", 1, 4, f); put32(f, total * 4);
    for (int i = 0; i < total; i++) {
        put16(f, (int)lrintf(fmaxf(-1.f, fminf(1.f, out[i])) * 32767.f));
        put16(f, (int)lrintf(fmaxf(-1.f, fminf(1.f, outr[i])) * 32767.f));
    }
    fclose(f);

    printf("%3s %-10s var %2d dly %d(%.2f) rev %2d(%.2f) peak %.2f rms %.3f nan %d  speed %.0fx realtime\n",
           argv[2], name, fx.s.var_type, fx.s.dly_type, fx.s.dly_return, fx.s.rev_type, fx.s.rev_return,
           peak, rms, nans, 12.0 / secs);
    free(out); free(outr);
    return nans != 0;
}

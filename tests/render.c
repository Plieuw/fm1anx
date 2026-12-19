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
#include "fm1anx_perf.h"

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
    if (argc < 4) { fprintf(stderr, "usage: %s file.syx VOICE out.wav [dry] [patterns.syx]\n", argv[0]); return 1; }
    static an1x_voice_t patch; char name[11];
    if (!load_voice(argv[1], atoi(argv[2]), &patch, name)) { fprintf(stderr, "voice not found\n"); return 1; }

    static fm1anx_engine_t eng;
    fm1anx_init(&eng, SR, 8);
    static fm1anx_fx_t fx;
    fm1anx_fx_init(&fx, SR);
    int use_fx = !(argc > 4 && strcmp(argv[4], "dry") == 0);
    static fm1anx_perf_t pf;
    fm1anx_perf_init(&pf, &eng, use_fx ? &fx : 0, SR);
    fm1anx_perf_set_patch(&pf, &patch);
    static uint8_t upat[128 * AN1X_SEQ_SIZE];               /* optional user patterns (01 nn 00) */
    for (int a = 4; a < argc; a++) {
        if (!strcmp(argv[a], "dry")) continue;
        FILE *pfp = fopen(argv[a], "rb");
        if (!pfp) continue;
        static uint8_t pbuf[AN1X_SYSEX_MAX]; an1x_sysex_rx_t prx; an1x_sysex_rx_init(&prx, pbuf, sizeof pbuf);
        static an1x_voice_t scratch; an1x_sysex_info_t pi; int c2, np = 0;
        while ((c2 = fgetc(pfp)) != EOF) {
            memset(&pi, 0, sizeof pi);
            if (an1x_sysex_rx_byte(&prx, (uint8_t)c2, &scratch, &pi) && pi.result == AN1X_OK && pi.user_pattern >= 0) {
                memcpy(upat + AN1X_SEQ_SIZE * pi.user_pattern, pi.data, AN1X_SEQ_SIZE); np++;
            }
        }
        fclose(pfp);
        if (np) { fm1anx_perf_set_user_patterns(&pf, upat); printf("user patterns: %d\n", np); }
    }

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
            if (ev[ei].on) fm1anx_perf_note_on(&pf, ev[ei].note, ev[ei].vel); else fm1anx_perf_note_off(&pf, ev[ei].note);
            ei++;
        }
        if (t >= 7.f) fm1anx_perf_set_morph(&pf, (t - 7.f) / 3.f);  /* morph sweep 7..10 s */
        int m = total - pos < FM1ANX_BLOCK ? total - pos : FM1ANX_BLOCK;
        fm1anx_perf_process(&pf, out + pos, outr + pos, m);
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

    static const char *lm[5] = { "single", "unison", "dual", "dual-uni", "split" };
    printf("%3s %-10s %-8s %s%s fe%d var %2d dly %d rev %2d peak %.2f rms %.3f nan %d  %.0fx rt\n",
           argv[2], name, lm[eng.layer_mode], pf.arp_on ? (pf.arp_seq ? "SEQ" : "ARP") : "---",
           pf.arp_on && !pf.arp_seq ? "" : "", (pf.fe_dest[0] >= 0) + (pf.fe_dest[1] >= 0) + (pf.fe_dest[2] >= 0) + (pf.fe_dest[3] >= 0),
           fx.s.var_type, fx.s.dly_type, fx.s.rev_type, peak, rms, nans, 12.0 / secs);
    free(out); free(outr);
    return nans != 0;
}

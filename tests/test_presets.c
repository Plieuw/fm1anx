/* fm1anx: the built-in voices match their SysEx export byte for byte (tools/make_presets.py --syx), every one
 * renders: sound, no NaN, no clipping far over full scale. plieuwski */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "an1x_sysex.h"
#include "an1x_presets.h"
#include "fm1anx_engine.h"
#include "fm1anx_fx.h"
#include "fm1anx_perf.h"
#include "fm1anx_dsp.h"
static fm1anx_engine_t eng; static fm1anx_fx_t fx; static fm1anx_perf_t pf;
int main(int argc, char **argv)
{
    int fails = 0;
    unsigned long over = 0, bent = 0;
    float master_peak = 0.f;
    static uint8_t buf[300000];
    FILE *f = argc > 1 ? fopen(argv[1], "rb") : 0;
    size_t n = f ? fread(buf, 1, sizeof buf, f) : 0;
    if (f) fclose(f);
    size_t i = 0;
    for (int k = 0; k < AN1X_PRESETS; k++) {
        an1x_voice_t a, b; memset(&b, 0, sizeof b);
        an1x_preset(k, &a);
        if (n) {
            size_t j = i; while (j < n && buf[j] != 0xF7) j++;
            an1x_sysex_info_t in = an1x_sysex_parse(buf + i, j - i + 1, &b); i = j + 1;
            if (in.result != AN1X_OK || in.user_voice != k ||
                memcmp(a.common, b.common, sizeof a.common) || memcmp(a.scene, b.scene, sizeof a.scene) || memcmp(a.seq, b.seq, sizeof a.seq)) {
                printf("FAIL: preset %d differs from its SysEx\n", k + 1); fails++;
            }
        }
        fm1anx_init(&eng, 44100.f, 8); fm1anx_fx_init(&fx, 44100.f); fm1anx_perf_init(&pf, &eng, &fx, 44100.f);
        fm1anx_perf_set_patch(&pf, &a);
        static float l[256], r[256];
        double sum = 0; float pk = 0; int nan = 0;
        int notes[3] = {48, 55, 64};
        for (int t = 0; t < 3; t++) fm1anx_perf_note_on(&pf, notes[t], 100);
        for (int blk = 0; blk < 172 * 2; blk++) {            /* 2 s held, then released */
            if (blk == 172) for (int t = 0; t < 3; t++) fm1anx_perf_note_off(&pf, notes[t]);
            fm1anx_perf_mix(&pf, l, r, 256);
            for (int s = 0; s < 256; s++) {
                if (!isfinite(l[s]) || !isfinite(r[s])) nan++;
                float x = fabsf(l[s]) > fabsf(r[s]) ? fabsf(l[s]) : fabsf(r[s]);
                if (x > pk) pk = x;
                /* The actual hardware-master stage, at maximum gain.
                 * The render above stays at the calibrated internal level. */
                float channel[2] = {l[s], r[s]};
                for (int c = 0; c < 2; c++) {
                    float hot = channel[c] * 2.f;
                    if (fabsf(hot) > 1.f) over++;
                    if (fabsf(hot) > 0.9f) bent++;
                    if (c) r[s] = hot; else l[s] = hot;
                }
                if (blk < 172) sum += (double)channel[0] * channel[0];
            }
            fm1anx_perf_dac(&pf, l, r, 256);
            for (int s = 0; s < 256; s++) for (int c = 0; c < 2; c++) {
                float raw = c ? r[s] : l[s];
                float y = fm1anx_output_sample(raw);
                if (fabsf(y) > master_peak) master_peak = fabsf(y);
                int32_t pcm = fm1anx_pcm24(y);
                if (!isfinite(raw) || !isfinite(y) || fabsf(y) > 1.f || pcm < -8388608 || pcm > 8388607) fails++;
            }
        }
        double rms = sqrt(sum / (172.0 * 256.0));
        char nm[11]; an1x_voice_name(&a, nm);
        printf("A%03d %-10s rms %6.1f dB  peak %6.1f dB%s\n", k + 1, nm, 20 * log10(rms + 1e-9), 20 * log10(pk + 1e-9), nan ? "  NaN!" : "");
        if (nan || rms < 1e-3 || pk > 4.f) { printf("FAIL: preset %d %s\n", k + 1, nan ? "NaN" : rms < 1e-3 ? "silent" : "too loud"); fails++; }
    }
    printf("max MASTER: %lu legacy over-range samples, %lu above output knee, new peak %.6f\n",
           over, bent, (double)master_peak);
    if (!fails) printf("all preset tests passed\n");
    return fails != 0;
}


/* fm1anx: loudness of each voice of a 128-voice SysEx bank, as tools/make_voltwerk.py levels them. A held chord
 * (C3 G3 E4) for 2 s; a voice with ARP or SEQ on plays from one held C4 for 4 s instead. Prints "N rms PEAK seq".
 * plieuwski */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "an1x_sysex.h"
#include "fm1anx_engine.h"
#include "fm1anx_fx.h"
#include "fm1anx_perf.h"
static fm1anx_engine_t eng; static fm1anx_fx_t fx; static fm1anx_perf_t pf;
int main(int argc, char **argv)
{
    static uint8_t buf[400000];
    FILE *f = argc > 1 ? fopen(argv[1], "rb") : 0;
    if (!f) { fprintf(stderr, "bank_levels BANK.syx [OUT.raw]\n"); return 2; }
    size_t n = fread(buf, 1, sizeof buf, f); fclose(f);
    FILE *raw = argc > 2 ? fopen(argv[2], "wb") : 0;
    size_t i = 0;
    for (int k = 0; k < 128 && i < n; k++) {
        size_t j = i; while (j < n && buf[j] != 0xF7) j++;
        an1x_voice_t a; memset(&a, 0, sizeof a);
        an1x_sysex_parse(buf + i, j - i + 1, &a); i = j + 1;
        fm1anx_init(&eng, 44100.f, 8); fm1anx_fx_init(&fx, 44100.f); fm1anx_perf_init(&pf, &eng, &fx, 44100.f);
        fm1anx_perf_set_patch(&pf, &a);
        int seq = a.common[0x50] & 1;
        int notes[3] = {48, 55, 64}, nn = seq ? 1 : 3;
        if (seq) notes[0] = 60;
        for (int t = 0; t < nn; t++) fm1anx_perf_note_on(&pf, notes[t], 100);
        int held = seq ? 172 * 4 : 172 * 2;
        static float l[256], r[256];
        double sum = 0; float pk = 0; int bad = 0;
        for (int blk = 0; blk < held + 86; blk++) {
            if (blk == held) for (int t = 0; t < nn; t++) fm1anx_perf_note_off(&pf, notes[t]);
            fm1anx_perf_mix(&pf, l, r, 256);
            for (int s = 0; s < 256; s++) {
                if (!isfinite(l[s]) || !isfinite(r[s])) bad = 1;
                float x = fabsf(l[s]) > fabsf(r[s]) ? fabsf(l[s]) : fabsf(r[s]);
                if (x > pk) pk = x;
                if (blk < held) sum += 0.5 * ((double)l[s] * l[s] + (double)r[s] * r[s]);
            }
            if (raw) { int16_t o[512]; for (int s = 0; s < 256; s++) for (int c = 0; c < 2; c++) {
                float y = (c ? r[s] : l[s]) * 2.f; y = y > 1.f ? 1.f : y < -1.f ? -1.f : y; o[2 * s + c] = (int16_t)(y * 32767.f); }
                fwrite(o, sizeof o, 1, raw); }
        }
        printf("%d %.2f %.2f %d%s\n", k, 20 * log10(sqrt(sum / (held * 256.0)) + 1e-9), 20 * log10(pk + 1e-9), seq, bad ? " NaN" : "");
    }
    if (raw) fclose(raw);
    return 0;
}

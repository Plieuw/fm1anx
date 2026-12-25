/* fm1anx: writes firmware/an1x/an1x_presets.c (bank A, the built-in voices) from a 128-voice SysEx bank, read
 * through the firmware's own parser, so a built-in voice is byte for byte the voice that bank loads over SysEx.
 *   build/gen_presets app/site/Voltwerk128.syx > firmware/an1x/an1x_presets.c        plieuwski */
#include <stdio.h>
#include <string.h>
#include "an1x_sysex.h"
#include "an1x_init.h"
int main(int argc, char **argv)
{
    static uint8_t buf[400000];
    FILE *f = argc > 1 ? fopen(argv[1], "rb") : 0;
    if (!f) { fprintf(stderr, "gen_presets BANK.syx\n"); return 2; }
    size_t n = fread(buf, 1, sizeof buf, f), i = 0; fclose(f);
    static unsigned at[129]; static unsigned short ao[200000]; static unsigned char val[200000]; unsigned cnt = 0;
    an1x_voice_t init; an1x_voice_init(&init);
    /* the Free EG baseline: its most common step value over the bank (a flat track), so only drawn steps are listed */
    static unsigned hist[256]; size_t i0 = 0;
    for (int k = 0; k < 128; k++) {
        size_t j = i0; while (j < n && buf[j] != 0xF7) j++;
        an1x_voice_t v; an1x_voice_init(&v); an1x_sysex_parse(buf + i0, j - i0 + 1, &v); i0 = j + 1;
        for (unsigned o = 0; o < AN1X_FREEEG_SIZE; o++) hist[v.free_eg[o]]++;
    }
    unsigned fe0 = 0; for (unsigned b = 1; b < 256; b++) if (hist[b] > hist[fe0]) fe0 = b;
    memset(init.free_eg, (int)fe0, AN1X_FREEEG_SIZE);
    for (int k = 0; k < 128; k++) {
        size_t j = i; while (j < n && buf[j] != 0xF7) j++;
        if (j >= n) { fprintf(stderr, "bank ends at voice %d\n", k + 1); return 1; }
        an1x_voice_t v; an1x_voice_init(&v);
        an1x_sysex_info_t in = an1x_sysex_parse(buf + i, j - i + 1, &v); i = j + 1;
        if (in.result != AN1X_OK || in.user_voice != k) { fprintf(stderr, "voice %d: not a user voice %d\n", k + 1, k + 1); return 1; }
        at[k] = cnt;
        const uint8_t *a[5] = { v.common, v.scene[0], v.scene[1], v.seq, v.free_eg }, *b[5] = { init.common, init.scene[0], init.scene[1], init.seq, init.free_eg };
        const unsigned sz[5] = { AN1X_COMMON_SIZE, AN1X_SCENE_SIZE, AN1X_SCENE_SIZE, AN1X_SEQ_SIZE, AN1X_FREEEG_SIZE };
        for (unsigned ar = 0; ar < 5; ar++) for (unsigned o = 0; o < sz[ar]; o++)
            if (a[ar][o] != b[ar][o]) { ao[cnt] = (unsigned short)(ar << 12 | o); val[cnt++] = a[ar][o]; }
    }
    at[128] = cnt;
    printf("/* fm1anx: the built-in voices, bank A 1-128 = Voltwerk 128 (app/site/Voltwerk128.syx, made by\n"
           " * tools/make_voltwerk.py). Written by build/gen_presets: edit those, not this file. Designed for fm1anx by\n"
           " * plieuwski; no Yamaha voice data. Each voice is fm1anx's init voice plus the bytes listed: area (top 4 bits)\n"
           " * 0 common, 1 scene 1, 2 scene 2, 3 step SEQ, 4 Free EG; offset (low 12 bits). */\n"
           "#include \"fm1anx_mem.h\"\n#include \"an1x_presets.h\"\n#include \"an1x_init.h\"\n\n");
    printf("static const uint16_t k_ao[%u] = {\n", cnt);
    for (unsigned k = 0; k < cnt; k++) printf("%s%u,%s", k % 16 ? "" : "    ", ao[k], k % 16 == 15 || k == cnt - 1 ? "\n" : " ");
    printf("};\nstatic const uint8_t k_v[%u] = {\n", cnt);
    for (unsigned k = 0; k < cnt; k++) printf("%s%u,%s", k % 20 ? "" : "    ", val[k], k % 20 == 19 || k == cnt - 1 ? "\n" : " ");
    printf("};\nstatic const uint32_t k_at[129] = {\n");
    for (int k = 0; k < 129; k++) printf("%s%u,%s", k % 12 ? "" : "    ", at[k], k % 12 == 11 || k == 128 ? "\n" : " ");
    printf("};\n\nint an1x_preset(int n, an1x_voice_t *v)\n{\n"
           "    if (n < 0 || n >= AN1X_PRESETS) return 0;\n"
           "    an1x_voice_init(v);\n"
           "    memset(v->free_eg, %u, sizeof v->free_eg);                  /* a flat Free EG */\n"
           "    uint8_t *area[5] = { v->common, v->scene[0], v->scene[1], v->seq, v->free_eg };\n"
           "    for (uint32_t i = k_at[n]; i < k_at[n + 1]; i++) area[k_ao[i] >> 12][k_ao[i] & 0xFFFu] = k_v[i];\n"
           "    v->have = AN1X_HAVE_COMMON | AN1X_HAVE_FREEEG | AN1X_HAVE_SCENE1 | AN1X_HAVE_SCENE2 | AN1X_HAVE_SEQ;\n"
           "    return 1;\n}\n", fe0);
    return 0;
}

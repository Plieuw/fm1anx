/* Host test for the AN1x SysEx receiver (synthetic data only).
 *   cc -std=c99 -Wall -Wextra -I firmware/an1x tests/test_sysex.c firmware/an1x/an1x_sysex.c -o test_sysex && ./test_sysex
 * Optional: ./test_sysex file.syx  -> parses every message in a real .syx and prints names.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "an1x_sysex.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void fill(uint8_t *p, size_t n, uint8_t seed) { for (size_t i = 0; i < n; i++) p[i] = (uint8_t)((i * 7 + seed) & 0x7F); }

static int parse_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return 1; }
    static uint8_t buf[AN1X_SYSEX_MAX];
    an1x_sysex_rx_t rx; an1x_sysex_rx_init(&rx, buf, sizeof buf);
    an1x_voice_t v; memset(&v, 0, sizeof v);
    an1x_sysex_info_t info; int c, msgs = 0;
    while ((c = fgetc(f)) != EOF) {
        if (an1x_sysex_rx_byte(&rx, (uint8_t)c, &v, &info)) {
            char name[11]; an1x_voice_name(&v, name);
            printf("msg %3d  addr %02X %02X %02X  count %4u  result %d  voice %4d  name '%s'\n",
                   ++msgs, info.addr_h, info.addr_m, info.addr_l, info.count, info.result, info.user_voice, name);
        }
    }
    fclose(f);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc > 1) return parse_file(argv[1]);

    static uint8_t msg[AN1X_SYSEX_MAX];
    an1x_voice_t v; memset(&v, 0, sizeof v);
    uint8_t scene[AN1X_SCENE_SIZE]; fill(scene, sizeof scene, 3);

    /* 1. scene 1 bulk */
    size_t n = an1x_sysex_build_bulk(0, 0x10, 0x10, 0x00, scene, AN1X_SCENE_SIZE, msg, sizeof msg);
    an1x_sysex_info_t r = an1x_sysex_parse(msg, n, &v);
    CHECK(r.result == AN1X_OK);
    CHECK(r.updated == AN1X_HAVE_SCENE1);
    CHECK(memcmp(v.scene[0], scene, AN1X_SCENE_SIZE) == 0);

    /* 2. bad checksum */
    msg[n - 2] ^= 1;
    CHECK(an1x_sysex_parse(msg, n, &v).result == AN1X_ERR_CHECKSUM);

    /* 3. wrong size for address */
    n = an1x_sysex_build_bulk(0, 0x10, 0x10, 0x00, scene, AN1X_SCENE_SIZE, msg, sizeof msg);
    uint8_t big[0x100]; fill(big, sizeof big, 1);
    n = an1x_sysex_build_bulk(0, 0x10, 0x11, 0x00, big, 0x100, msg, sizeof msg);
    CHECK(an1x_sysex_parse(msg, n, &v).result == AN1X_ERR_SIZE);

    /* 4. user voice 11 05 00, with name, streamed byte by byte with a clock byte inside */
    static uint8_t uv[AN1X_USER_VOICE_SYSEX_SIZE];
    fill(uv, sizeof uv, 9);
    memcpy(uv, "TestVoice ", 10);
    for (int i = 0; i < AN1X_FREEEG_SIZE; i++) {          /* Free EG: step 0 = 0x80 (empty), rest 0x23 */
        uv[AN1X_COMMON_SIZE + 2 * i] = i == 0 ? 0x01 : 0x00;
        uv[AN1X_COMMON_SIZE + 2 * i + 1] = i == 0 ? 0x00 : 0x23;
    }
    n = an1x_sysex_build_bulk(0, 0x11, 0x05, 0x00, uv, (uint16_t)sizeof uv, msg, sizeof msg);
    static uint8_t rxbuf[AN1X_SYSEX_MAX];
    an1x_sysex_rx_t rx; an1x_sysex_rx_init(&rx, rxbuf, sizeof rxbuf);
    memset(&v, 0, sizeof v);
    int got = 0;
    for (size_t i = 0; i < n; i++) {
        if (i == 20) an1x_sysex_rx_byte(&rx, 0xF8, &v, &r);
        got |= an1x_sysex_rx_byte(&rx, msg[i], &v, &r);
    }
    CHECK(got && r.result == AN1X_OK && r.user_voice == 5);
    CHECK(v.have == (AN1X_HAVE_COMMON | AN1X_HAVE_SEQ | AN1X_HAVE_SCENE1 | AN1X_HAVE_SCENE2 | AN1X_HAVE_FREEEG));
    char name[11]; an1x_voice_name(&v, name);
    CHECK(strcmp(name, "TestVoice") == 0);
    CHECK(v.scene[0][0] == uv[AN1X_COMMON_SIZE + AN1X_FREEEG_SYSEX_SIZE]);
    CHECK(v.scene[1][0] == uv[AN1X_COMMON_SIZE + AN1X_FREEEG_SYSEX_SIZE + AN1X_SCENE_SIZE]);
    CHECK(v.seq[0] == uv[AN1X_COMMON_SIZE + AN1X_FREEEG_SYSEX_SIZE + 2 * AN1X_SCENE_SIZE]);
    CHECK(v.free_eg[0] == 0x80 && v.free_eg[1] == 0x23);

    /* 5. parameter change: scene 2, VCF cutoff = 33 */
    uint8_t pc[] = { 0xF0, 0x43, 0x10, 0x5C, 0x10, 0x11, AN1X_S_VCF_CUTOFF, 33, 0xF7 };
    r = an1x_sysex_parse(pc, sizeof pc, &v);
    CHECK(r.result == AN1X_OK && v.scene[1][AN1X_S_VCF_CUTOFF] == 33);

    /* 6. other Yamaha model ignored */
    uint8_t other[] = { 0xF0, 0x43, 0x10, 0x4C, 0x00, 0x00, 0x7E, 0x00, 0xF7 };
    CHECK(an1x_sysex_parse(other, sizeof other, &v).result == AN1X_ERR_NOT_AN1X);

    /* user step-SEQ pattern 01 nn 00: reported, voice untouched */
    {
        uint8_t pat[AN1X_SEQ_SIZE], msg[AN1X_SEQ_SIZE + 16];
        for (int i = 0; i < AN1X_SEQ_SIZE; i++) pat[i] = (uint8_t)(i & 0x7F);
        size_t n = an1x_sysex_build_bulk(0, 0x01, 0x05, 0x00, pat, AN1X_SEQ_SIZE, msg, sizeof msg);
        uint8_t before = v.seq[10];
        an1x_sysex_info_t pr = an1x_sysex_parse(msg, n, &v);
        CHECK(pr.result == AN1X_OK && pr.user_pattern == 5 && pr.data && pr.data[10] == 10 && v.seq[10] == before);
    }
    printf(fails ? "%d FAILED\n" : "all sysex tests passed\n", fails);
    return fails != 0;
}

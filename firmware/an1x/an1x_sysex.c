/* an1x_sysex.c - see an1x_sysex.h. No malloc, no libc beyond memcpy.
 * plieuwski
 */
#include "fm1anx_mem.h"
#include "an1x_sysex.h"

static void decode_free_eg(uint8_t *dst, const uint8_t *src, size_t steps);

/* Map a current-voice address (10 mm ll) to a section buffer. */
static uint8_t *section(an1x_voice_t *v, uint8_t am, size_t *size, uint8_t *bit)
{
    switch (am) {
    case 0x00: *size = AN1X_COMMON_SIZE;  *bit = AN1X_HAVE_COMMON; return v->common;
    case 0x0E: *size = AN1X_SEQ_SIZE;     *bit = AN1X_HAVE_SEQ;    return v->seq;
    case 0x10: *size = AN1X_SCENE_SIZE;   *bit = AN1X_HAVE_SCENE1; return v->scene[0];
    case 0x11: *size = AN1X_SCENE_SIZE;   *bit = AN1X_HAVE_SCENE2; return v->scene[1];
    case 0x12: *size = AN1X_FREEEG_SIZE;  *bit = AN1X_HAVE_FREEEG; return v->free_eg;
    default:   return 0;
    }
}

/* Write `count` bytes at 7-bit-split address `al` (+ high part from count
 * overflow is not used by the AN1x: blocks are < 0x400 and addressed from 00). */
static an1x_result_t write_current(an1x_voice_t *v, uint8_t am, uint8_t al,
                                   const uint8_t *d, size_t count, uint8_t *updated)
{
    size_t size; uint8_t bit;
    if (am == 0x12) {                       /* Free EG, 2 bytes per step */
        if (al != 0 || count != AN1X_FREEEG_SYSEX_SIZE) return AN1X_ERR_SIZE;
        decode_free_eg(v->free_eg, d, AN1X_FREEEG_SIZE);
        v->have |= AN1X_HAVE_FREEEG; *updated |= AN1X_HAVE_FREEEG;
        return AN1X_OK;
    }
    uint8_t *dst = section(v, am, &size, &bit);
    if (!dst) return AN1X_ERR_ADDRESS;
    if ((size_t)al + count > size) return AN1X_ERR_SIZE;
    memcpy(dst + al, d, count);
    if (al == 0 && count == size) { v->have |= bit; *updated |= bit; }
    else *updated |= bit;      /* partial update of a section we already hold */
    return AN1X_OK;
}

/* Free EG over SysEx: 2 bytes per step (hi, lo; 7 bits each). 0x80 = empty = "01 00". */
static void decode_free_eg(uint8_t *dst, const uint8_t *src, size_t steps)
{
    for (size_t i = 0; i < steps; i++) {
        unsigned val = ((unsigned)src[2 * i] << 7) | src[2 * i + 1];
        dst[i] = (uint8_t)(val > 0xFF ? 0xFF : val);
    }
}

/* User voice 11 nn 00: one message, same order as the internal voice block:
 * common, Free EG (2 bytes/step), scene 1, scene 2, step seq = 0x796 bytes.
 * Confirmed with a real AN1x backup (128 voices). */
static an1x_result_t write_user_voice(an1x_voice_t *v, const uint8_t *d, size_t count, uint8_t *updated)
{
    if (count != AN1X_USER_VOICE_SYSEX_SIZE) return AN1X_ERR_SIZE;
    memcpy(v->common, d, AN1X_COMMON_SIZE);          d += AN1X_COMMON_SIZE;
    decode_free_eg(v->free_eg, d, AN1X_FREEEG_SIZE); d += AN1X_FREEEG_SYSEX_SIZE;
    memcpy(v->scene[0], d, AN1X_SCENE_SIZE);         d += AN1X_SCENE_SIZE;
    memcpy(v->scene[1], d, AN1X_SCENE_SIZE);         d += AN1X_SCENE_SIZE;
    memcpy(v->seq, d, AN1X_SEQ_SIZE);
    uint8_t got = AN1X_HAVE_COMMON | AN1X_HAVE_FREEEG | AN1X_HAVE_SCENE1 | AN1X_HAVE_SCENE2 | AN1X_HAVE_SEQ;
    v->have |= got; *updated |= got;
    return AN1X_OK;
}

an1x_sysex_info_t an1x_sysex_parse(const uint8_t *m, size_t len, an1x_voice_t *v)
{
    an1x_sysex_info_t r = { AN1X_ERR_NOT_AN1X, 0, 0, 0, 0, -1, 0, -1, 0 };
    if (len < 9 || m[0] != 0xF0 || m[1] != 0x43 || m[3] != AN1X_MODEL_ID || m[len - 1] != 0xF7)
        return r;
    uint8_t sub = m[2] & 0xF0;

    if (sub == 0x10) {                         /* parameter change */
        r.addr_h = m[4]; r.addr_m = m[5]; r.addr_l = m[6];
        r.count = (uint16_t)(len - 8);
        if (r.addr_h != 0x10) { r.result = AN1X_ERR_ADDRESS; return r; }
        r.result = write_current(v, r.addr_m, r.addr_l, m + 7, r.count, &r.updated);
        return r;
    }
    if (sub != 0x00) return r;

    if (len < 11) { r.result = AN1X_ERR_TRUNCATED; return r; }
    r.count  = (uint16_t)((m[4] << 7) | m[5]);
    r.addr_h = m[6]; r.addr_m = m[7]; r.addr_l = m[8];
    if (len != (size_t)r.count + 11) { r.result = AN1X_ERR_TRUNCATED; return r; }

    unsigned sum = 0;
    for (size_t i = 4; i < len - 1; i++) sum += m[i];   /* BH .. CS */
    if (sum & 0x7F) { r.result = AN1X_ERR_CHECKSUM; return r; }

    const uint8_t *d = m + 9;
    if (r.addr_h == 0x10)
        r.result = write_current(v, r.addr_m, r.addr_l, d, r.count, &r.updated);
    else if (r.addr_h == 0x11 && r.addr_l == 0x00) {
        r.user_voice = r.addr_m;
        r.result = write_user_voice(v, d, r.count, &r.updated);
    } else if (r.addr_h == 0x01 && r.addr_l == 0x00) {
        if (r.count != AN1X_SEQ_SIZE) { r.result = AN1X_ERR_SIZE; return r; }
        r.user_pattern = r.addr_m; r.data = d; r.result = AN1X_OK;
    } else
        r.result = AN1X_ERR_ADDRESS;
    return r;
}

void an1x_sysex_rx_init(an1x_sysex_rx_t *rx, uint8_t *buf, size_t cap)
{
    rx->buf = buf; rx->cap = cap; rx->len = 0; rx->active = 0;
}

int an1x_sysex_rx_byte(an1x_sysex_rx_t *rx, uint8_t b, an1x_voice_t *v, an1x_sysex_info_t *info)
{
    if (b >= 0xF8) return 0;                   /* realtime bytes may interleave */
    if (b == 0xF0) { rx->active = 1; rx->len = 0; }
    else if (!rx->active) return 0;
    else if (b & 0x80 && b != 0xF7) { rx->active = 0; return 0; }   /* aborted */

    if (rx->len >= rx->cap) { rx->active = 0; return 0; }           /* too big: drop */
    rx->buf[rx->len++] = b;
    if (b != 0xF7) return 0;

    rx->active = 0;
    *info = an1x_sysex_parse(rx->buf, rx->len, v);
    return info->result != AN1X_ERR_NOT_AN1X;
}

size_t an1x_sysex_build_bulk(uint8_t dev, uint8_t ah, uint8_t am, uint8_t al,
                             const uint8_t *data, uint16_t count, uint8_t *out, size_t cap)
{
    size_t n = (size_t)count + 11;
    if (n > cap || count > 0x3FFF) return 0;
    out[0] = 0xF0; out[1] = 0x43; out[2] = dev & 0x0F; out[3] = AN1X_MODEL_ID;
    out[4] = (uint8_t)(count >> 7); out[5] = count & 0x7F;
    out[6] = ah; out[7] = am; out[8] = al;
    unsigned sum = out[4] + out[5] + ah + am + al;
    for (uint16_t i = 0; i < count; i++) { out[9 + i] = data[i] & 0x7F; sum += out[9 + i]; }
    out[n - 2] = (uint8_t)((0x80 - (sum & 0x7F)) & 0x7F);
    out[n - 1] = 0xF7;
    return n;
}

void an1x_voice_name(const an1x_voice_t *v, char out[AN1X_NAME_LEN + 1])
{
    int n = AN1X_NAME_LEN;
    for (int i = 0; i < n; i++) {
        uint8_t c = v->common[i];
        out[i] = (c >= 32 && c < 127) ? (char)c : ' ';
    }
    while (n > 0 && out[n - 1] == ' ') n--;
    out[n] = 0;
}

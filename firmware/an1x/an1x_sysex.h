/* an1x_sysex.h - receive Yamaha AN1x SysEx (bulk dumps + parameter changes).
 *
 * Bulk:   F0 43 0n 5C BH BL AH AM AL <data...> CS F7
 *         count = BH<<7 | BL, (BH+BL+AH+AM+AL+data+CS) & 0x7F == 0
 * Param:  F0 43 1n 5C AH AM AL <data...> F7
 *
 * Addresses (from the AN1x v1.04 SysEx table):
 *   10 00 00 current common   10 0E 00 current step seq
 *   10 10 00 current scene 1  10 11 00 current scene 2   10 12 00 current Free EG (2 B/step)
 *   11 nn 00 user voice nn (0-127): common, Free EG, scene1, scene2, seq = 0x796 bytes
 *   01 nn 00 user step-SEQ pattern nn (0-127): 0x46 bytes, same layout as the voice pattern (10 0E 00)
 * plieuwski
 */
#ifndef AN1X_SYSEX_H
#define AN1X_SYSEX_H

#include <stddef.h>
#include "an1x_voice.h"

#define AN1X_MODEL_ID 0x5C

typedef enum {
    AN1X_OK = 0,
    AN1X_ERR_NOT_AN1X,     /* not F0 43 .. 5C ... F7 */
    AN1X_ERR_TRUNCATED,
    AN1X_ERR_CHECKSUM,
    AN1X_ERR_SIZE,         /* byte count does not fit the address */
    AN1X_ERR_ADDRESS,      /* address we do not handle */
} an1x_result_t;

typedef struct {
    an1x_result_t result;
    uint8_t  addr_h, addr_m, addr_l;
    uint16_t count;        /* data bytes */
    int      user_voice;   /* 0-127 for 11 nn 00, else -1 */
    uint8_t  updated;      /* AN1X_HAVE_* bits written into the voice */
    int      user_pattern; /* 0-127 for 01 nn 00 (the voice is not touched), else -1 */
    const uint8_t *data;   /* user pattern: its 0x46 bytes inside the message buffer (copy them right away) */
} an1x_sysex_info_t;

/* Parse one complete SysEx message (F0 ... F7) into *v. */
an1x_sysex_info_t an1x_sysex_parse(const uint8_t *msg, size_t len, an1x_voice_t *v);

/* Streaming receiver for MIDI input: feed every byte, get 1 when a message
 * was handled (check *info). buf must hold the largest message you accept
 * (AN1X_SYSEX_MAX for a full user voice). */
#define AN1X_SYSEX_MAX (AN1X_USER_VOICE_SYSEX_SIZE + 16)
typedef struct {
    uint8_t *buf;
    size_t   cap, len;
    uint8_t  active;
} an1x_sysex_rx_t;

void an1x_sysex_rx_init(an1x_sysex_rx_t *rx, uint8_t *buf, size_t cap);
int  an1x_sysex_rx_byte(an1x_sysex_rx_t *rx, uint8_t b, an1x_voice_t *v, an1x_sysex_info_t *info);

/* Build a bulk message (for sending / tests). Returns length or 0. */
size_t an1x_sysex_build_bulk(uint8_t dev, uint8_t ah, uint8_t am, uint8_t al,
                             const uint8_t *data, uint16_t count, uint8_t *out, size_t cap);

/* Copy the 10-char name, NUL-terminated, trailing spaces removed. */
void an1x_voice_name(const an1x_voice_t *v, char out[AN1X_NAME_LEN + 1]);

#endif

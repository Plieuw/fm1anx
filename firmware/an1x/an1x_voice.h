/* an1x_voice.h - AN1x voice data as stored/received (raw 7-bit parameters).
 * Layout from docs/VOICE_FORMAT.md. The engine reads parameters through the
 * AN1X_S_* offsets; anything still marked "?" in the docs is kept raw.
 * plieuwski
 */
#ifndef AN1X_VOICE_H
#define AN1X_VOICE_H

#include <stdint.h>

#define AN1X_NAME_LEN     10
#define AN1X_COMMON_SIZE  0x68   /* name + common   (SysEx 10 00 00) */
#define AN1X_SCENE_SIZE   0x74   /* one scene       (SysEx 10 10 00 / 10 11 00) */
#define AN1X_SEQ_SIZE     0x46   /* step seq        (SysEx 10 0E 00) */
#define AN1X_FREEEG_SIZE  0x300  /* 4 tracks x 192  (SysEx 10 12 00) */
#define AN1X_FREEEG_SYSEX_SIZE (2 * AN1X_FREEEG_SIZE)  /* 2 bytes per step over MIDI */
#define AN1X_USER_VOICE_SYSEX_SIZE (AN1X_COMMON_SIZE + AN1X_FREEEG_SYSEX_SIZE + 2 * AN1X_SCENE_SIZE + AN1X_SEQ_SIZE) /* 0x796 */
#define AN1X_VOICE_SIZE   (AN1X_COMMON_SIZE + AN1X_FREEEG_SIZE + 2 * AN1X_SCENE_SIZE + AN1X_SEQ_SIZE) /* 0x496 */

/* Scene parameter offsets (AN1x Data List, scene buffer). "2B" = 2-byte value MSB, LSB. */
enum {
    AN1X_S_VOICE_MODE   = 0x00,                     /* poly / mono / legato */
    AN1X_S_PB_UP        = 0x01, AN1X_S_PB_DOWN = 0x02,   /* pitch bend range, 64 = 0, +-24 */
    AN1X_S_PEG_DECAY    = 0x03, AN1X_S_PEG_DEPTH = 0x04, AN1X_S_PEG_SW = 0x05,
    AN1X_S_PORT_MODE    = 0x06, AN1X_S_PORT_TIME = 0x07,
    AN1X_S_LFO_RESET    = 0x08, AN1X_S_LFO1_WAVE = 0x09,
    AN1X_S_LFO1_SPEED   = 0x0A,                     /* 2B, 1..256 */
    AN1X_S_LFO1_DELAY   = 0x0C,
    AN1X_S_LFO2_SPEED   = 0x0D,                     /* 2B, 1..256 */
    AN1X_S_ALGORITHM    = 0x0F,
    AN1X_S_SYNC_PITCH   = 0x10, AN1X_S_SYNC_DEPTH = 0x11, AN1X_S_SYNC_SRC = 0x12, AN1X_S_SYNC_MODSW = 0x13,
    AN1X_S_FM_DEPTH     = 0x14, AN1X_S_FM_SRC1 = 0x15, AN1X_S_FM_SRC2 = 0x16,
    AN1X_S_VCO1         = 0x17, AN1X_S_VCO2 = 0x20,   /* + AN1X_VCO_* */
    AN1X_S_VCO1_LEVEL   = 0x29, AN1X_S_VCO2_LEVEL = 0x2A, AN1X_S_RING = 0x2B, AN1X_S_NOISE = 0x2C,
    AN1X_S_FEG_A        = 0x2D, AN1X_S_FEG_D = 0x2E, AN1X_S_FEG_S = 0x2F, AN1X_S_FEG_R = 0x30,
    AN1X_S_HPF_CUTOFF   = 0x31, AN1X_S_VCF_TYPE = 0x32, AN1X_S_VCF_CUTOFF = 0x33, AN1X_S_RESONANCE = 0x34,
    AN1X_S_FEG_DEPTH    = 0x35,                     /* 2B, -128..+127 */
    AN1X_S_FEG_VEL      = 0x37, AN1X_S_VCF_KEYTRK = 0x38, AN1X_S_VCF_MOD = 0x39,
    AN1X_S_AEG_A        = 0x3A, AN1X_S_AEG_D = 0x3B, AN1X_S_AEG_S = 0x3C, AN1X_S_AEG_R = 0x3D,
    AN1X_S_VCA_FEEDBACK = 0x3E, AN1X_S_VCA_VOLUME = 0x3F, AN1X_S_AEG_VEL = 0x40, AN1X_S_VCA_MOD = 0x41,
    AN1X_S_VAR_DRYWET   = 0x42,
    AN1X_S_MATRIX       = 0x44,   /* 16 x {source, param, depth(64=0)} */
};
/* VCO block: wave, coarse, fine (+-50 cents), edge, PW (0-99%), PWM depth, PWM source, pitch mod depth (2B) */
enum { AN1X_VCO_WAVE, AN1X_VCO_PITCH, AN1X_VCO_FINE, AN1X_VCO_EDGE, AN1X_VCO_PW,
       AN1X_VCO_PWM_DEPTH, AN1X_VCO_PWM_SRC, AN1X_VCO_PMOD_MSB, AN1X_VCO_PMOD_LSB };
#define AN1X_VCO_PMOD_DEPTH AN1X_VCO_PMOD_MSB

/* Which parts of an an1x_voice_t hold received data */
enum {
    AN1X_HAVE_COMMON = 1u << 0, AN1X_HAVE_SCENE1 = 1u << 1, AN1X_HAVE_SCENE2 = 1u << 2,
    AN1X_HAVE_SEQ    = 1u << 3, AN1X_HAVE_FREEEG = 1u << 4,
};

typedef struct {
    uint8_t common[AN1X_COMMON_SIZE];          /* name = common[0..9] */
    uint8_t scene[2][AN1X_SCENE_SIZE];
    uint8_t seq[AN1X_SEQ_SIZE];
    uint8_t free_eg[AN1X_FREEEG_SIZE];
    uint8_t have;                              /* AN1X_HAVE_* */
} an1x_voice_t;

#endif

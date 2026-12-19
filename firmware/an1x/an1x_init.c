/* fm1anx: a neutral starting voice, written from the parameter meanings in the AN1x Data List
 * (no Yamaha voice data): one saw through an open 24 dB lowpass, organ-like AEG, effects dry.
 * Used for empty bank slots and as the INIT job.
 * plieuwski */
#include "fm1anx_mem.h"
#include "an1x_voice.h"
#include "an1x_init.h"

static void scene_init(uint8_t *s)
{
    memset(s, 0, AN1X_SCENE_SIZE);
    s[AN1X_S_VOICE_MODE] = 0;                      /* poly */
    s[AN1X_S_PB_UP] = 64 + 2; s[AN1X_S_PB_DOWN] = 64 - 2;
    s[AN1X_S_PEG_DECAY] = 64; s[AN1X_S_PEG_DEPTH] = 64; s[AN1X_S_PEG_SW] = 3;
    s[AN1X_S_LFO1_SPEED] = 0; s[AN1X_S_LFO1_SPEED + 1] = 80;   /* about 1.5 Hz */
    s[AN1X_S_LFO2_SPEED] = 0; s[AN1X_S_LFO2_SPEED + 1] = 60;
    s[AN1X_S_SYNC_PITCH] = 64; s[AN1X_S_SYNC_DEPTH] = 64; s[AN1X_S_SYNC_MODSW] = 1;
    s[AN1X_S_FM_DEPTH] = 64;
    for (int b = 0; b < 2; b++) {
        uint8_t *v = s + (b ? AN1X_S_VCO2 : AN1X_S_VCO1);
        v[AN1X_VCO_WAVE] = 0; v[AN1X_VCO_PITCH] = 64; v[AN1X_VCO_FINE] = 64; v[AN1X_VCO_EDGE] = 127;
        v[AN1X_VCO_PW] = 64; v[AN1X_VCO_PWM_DEPTH] = 64; v[AN1X_VCO_PMOD_MSB] = 1; v[AN1X_VCO_PMOD_LSB] = 0;
    }
    s[AN1X_S_VCO1_LEVEL] = 100;
    s[AN1X_S_FEG_D] = 64; s[AN1X_S_FEG_R] = 30;
    s[AN1X_S_VCF_CUTOFF] = 110; s[AN1X_S_RESONANCE] = 25;      /* resonance shows 0 */
    s[AN1X_S_FEG_DEPTH] = 1; s[AN1X_S_FEG_DEPTH + 1] = 0;     /* 0 */
    s[AN1X_S_FEG_VEL] = 64; s[AN1X_S_VCF_KEYTRK] = 64; s[AN1X_S_VCF_MOD] = 64;
    s[AN1X_S_AEG_D] = 64; s[AN1X_S_AEG_S] = 127; s[AN1X_S_AEG_R] = 30;
    s[AN1X_S_VCA_VOLUME] = 100; s[AN1X_S_AEG_VEL] = 80; s[AN1X_S_VCA_MOD] = 64;
    s[AN1X_S_VAR_DRYWET] = 1;                      /* dry */
    for (int k = 0; k < 16; k++) s[AN1X_S_MATRIX + 3 * k + 2] = 64;   /* depth 0 */
}

void an1x_voice_init(an1x_voice_t *v)
{
    memset(v, 0, sizeof *v);
    uint8_t *c = v->common;
    memcpy(c, "Basic Saw ", AN1X_NAME_LEN);
    c[0x0B] = 3;                                   /* scene select: control (SCENE knob morphs) */
    c[0x10] = 120 >> 7; c[0x11] = 120 & 127;       /* tempo 120 */
    c[0x12] = 60;                                  /* split C3 */
    for (int k = 0; k < 2; k++) c[0x16 + 3 * k] = 64;
    c[0x28] = 30; c[0x29] = 64; c[0x2A] = 60; c[0x2B] = 64; c[0x2C] = 10; c[0x2D] = 90; c[0x2E] = 64;
    c[0x43] = 30; c[0x45] = 8; c[0x47] = 8; c[0x4B] = 64; c[0x4F] = 60;
    c[0x55] = 3; c[0x56] = 7; c[0x57] = 50; c[0x59] = 100; c[0x5B] = 100;
    c[0x5C] = 1; c[0x5E] = 20; c[0x5F] = 64;
    scene_init(v->scene[0]);
    scene_init(v->scene[1]);
    v->scene[1][AN1X_S_VCF_CUTOFF] = 70;           /* scene 2 darker, so the SCENE knob does something */
    v->seq[0] = 7; v->seq[1] = 16;                 /* 1/16, 16 steps */
    v->have = AN1X_HAVE_COMMON | AN1X_HAVE_SCENE1 | AN1X_HAVE_SCENE2 | AN1X_HAVE_SEQ | AN1X_HAVE_FREEEG;
}

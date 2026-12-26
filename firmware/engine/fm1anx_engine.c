/* fm1anx_engine.c - AN1x-style VA engine, from scratch. See docs/ENGINE.md
 * for how each AN1x parameter is mapped (and which mappings are estimates).
 * plieuwski
 */
#include "fm1anx_math.h"
#include "fm1anx_mem.h"
#include "fm1anx_engine.h"
#include "fm1anx_dsp.h"

#define PI_F 3.14159265f

/* --- helpers ------------------------------------------------------------ */
static inline float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
#define FC_MAX   18000.f                     /* top of the cutoff range */
#define FEG_OCT  16.1f                       /* FEG depth range over +-127 (0.127 oct/step, recorded) */
#define VOL_DB   0.3762875f                  /* VCA volume dB per step (calibration) */
#define CTRL_LOAD 0.5f                       /* the first core's control work, in voices */
/* VCA feedback reshapes the voice (into the mixer's symmetric saturation: odd harmonics up, even down) but on the
 * AN1x it doesn't make it louder: filter_max_decay_res102 against ..._fb105 have the same total (their noise floors
 * differ by the same 18 dB as the notes). So the voice output is trimmed by the mixer energy without the fed-back
 * part over the energy with it (~20 ms, only ever down, outside the loop: the sound in the loop is unchanged). */
#define LAD_K 4.2f                           /* ladder input headroom: a full-level sine (edge 0) passes clean, */
#define LAD_C 5.f                            /* hot stacks bend */
#define MIX_K 6.f                            /* mixer: clean up to 6 (~10x a saw's rms), ceiling 10 */
#define MIX_C 10.f
static inline float bip(float v)  { return (v - 64.f) * (1.f / 64.f); }   /* 64-centred -> -1..1 */
static inline float uni(float v)  { return v * (1.f / 127.f); }
static inline float semis(float s) { return s == 0.f ? 1.f : exp2f(s * (1.f / 12.f)); }
/* Factor the octave ROM into two 6-bit addresses. Generate from
 * 2^(i/64) and 2^(i/4096), retaining precision for slow beating. */
static const float pitch_hi[] = {
    1.000000000f, 1.010889286f, 1.021897149f, 1.033024879f, 1.044273782f, 1.055645178f,
    1.067140401f, 1.078760798f, 1.090507733f, 1.102382583f, 1.114386743f, 1.126521619f,
    1.138788635f, 1.151189230f, 1.163724859f, 1.176396992f, 1.189207115f, 1.202156731f,
    1.215247360f, 1.228480536f, 1.241857812f, 1.255380757f, 1.269050957f, 1.282870016f,
    1.296839555f, 1.310961212f, 1.325236643f, 1.339667524f, 1.354255547f, 1.369002423f,
    1.383909882f, 1.398979673f, 1.414213562f, 1.429613338f, 1.445180807f, 1.460917794f,
    1.476826146f, 1.492907728f, 1.509164428f, 1.525598151f, 1.542210825f, 1.559004400f,
    1.575980845f, 1.593142151f, 1.610490332f, 1.628027422f, 1.645755478f, 1.663676580f,
    1.681792831f, 1.700106354f, 1.718619298f, 1.737333835f, 1.756252160f, 1.775376493f,
    1.794709075f, 1.814252176f, 1.834008086f, 1.853979125f, 1.874167634f, 1.894575982f,
    1.915206561f, 1.936061793f, 1.957144124f, 1.978456026f,
};
static const float pitch_lo[] = {
    1.000000000f, 1.000169240f, 1.000338508f, 1.000507805f, 1.000677131f, 1.000846485f,
    1.001015868f, 1.001185280f, 1.001354720f, 1.001524189f, 1.001693687f, 1.001863213f,
    1.002032768f, 1.002202352f, 1.002371964f, 1.002541605f, 1.002711275f, 1.002880974f,
    1.003050701f, 1.003220457f, 1.003390242f, 1.003560055f, 1.003729897f, 1.003899768f,
    1.004069668f, 1.004239596f, 1.004409554f, 1.004579540f, 1.004749554f, 1.004919598f,
    1.005089670f, 1.005259771f, 1.005429901f, 1.005600060f, 1.005770247f, 1.005940463f,
    1.006110709f, 1.006280982f, 1.006451285f, 1.006621617f, 1.006791977f, 1.006962366f,
    1.007132784f, 1.007303231f, 1.007473707f, 1.007644211f, 1.007814745f, 1.007985307f,
    1.008155898f, 1.008326518f, 1.008497167f, 1.008667845f, 1.008838551f, 1.009009287f,
    1.009180051f, 1.009350845f, 1.009521667f, 1.009692518f, 1.009863398f, 1.010034307f,
    1.010205245f, 1.010376212f, 1.010547208f, 1.010718232f,
};
static inline float pitch_ratio(int steps)
{
    unsigned addr = (unsigned)steps & 4095u;
    int oct = (steps - (int)addr) / 4096;
    if (oct < -24 || oct > 24) return exp2f((float)steps / 4096.f);
    float scale = oct < 0 ? 1.f / (float)(1u << -oct) : (float)(1u << oct);
    return scale * pitch_hi[addr >> 6] * pitch_lo[addr & 63u];
}
/* VOP3 pitch target model: 4096 units/octave. Quantize the key once,
 * before glide, not the FM increment, tuning controls or phase. */
static inline float note_hz(float n)
{
    float target = (n - 69.f) * (4096.f / 12.f);
    int steps = (int)(target + (target < 0.f ? -0.5f : 0.5f));
    return 440.f * pitch_ratio(steps);
}

/* DSP 2.5. Independently reconstructed transfer functions from H8 v1.04.
 * Round each pitch destination separately before combining it with the key. */
static inline int grid(float x) { return (int)(x + (x < 0.f ? -0.5f : 0.5f)); }
/* H8 4B69A, CF1C0. Attenuation uses 1024 codes per octave.
 * Reuse the two pitch LUTs for the negative fractional octave. */
static inline float h8_vca(float volume, float sense, int velocity)
{
    if (volume <= 0.f) return 0.f;
    float touch = sense < 0.f ? -sense * velocity : sense * (127 - velocity);
    int code = grid(clampf((127.f - volume) * (VOL_DB * (1024.f / 6.0206f)) + touch, 0.f, 16384.f));
    if (!code) return 32767.f / 32768.f;
    int word = (int)(32768.f * pitch_ratio(-4 * (((code - 1) & 1023) + 1)));
    return (float)(word >> ((code - 1) >> 10)) / 32768.f;
}
static inline float osc_ratio(float pitch, float fine)
{
    int pc = grid((pitch - 64.f) * (4096.f / 12.f));
    int fc = grid(clampf(fine - 64.f, -50.f, 50.f) * (4096.f / 1200.f));
    return pitch_ratio(pc + fc);
}
static inline float sync_pitch(float raw)
{
    return grid((raw - 64.f) * (4096.f / 24.f)) * (24.f / 4096.f);
}
/* H8 477f4: signed square, scaled by 8. The index at full scale
 * remains calibrated to the FM1 oscillator increment domain. Whole depths
 * give the H8 word; the slew, morph, matrix and Free EG move between them
 * without rounding (a whole depth is up to 0.12 of index: an audible stair). */
static inline float fm_index(float raw)
{
    float d = clampf(raw, 0.f, 127.f) - 64.f;
    return d * fabsf(d) * (8.f * 4.f / 32768.f);
}
/* H8 5225E/5378x. The panel only uses rates 13..254.
 * This closed form matches every integer entry at 0xCF03E. */
static const uint8_t panel_rate[] = {
    13, 21, 26, 31, 34, 38, 41, 45, 48, 51, 54, 56, 59, 62, 64, 67,
    70, 72, 74, 77, 79, 81, 84, 86, 88, 90, 92, 95, 97, 99, 101, 103,
    105, 107, 109, 111, 113, 115, 117, 118, 120, 122, 124, 126, 128, 130, 131, 133,
    135, 137, 138, 140, 142, 144, 145, 147, 149, 151, 152, 154, 156, 157, 159, 161,
    162, 164, 165, 167, 169, 170, 172, 173, 175, 177, 178, 180, 181, 183, 184, 186,
    187, 189, 190, 192, 193, 195, 196, 198, 199, 201, 202, 204, 205, 207, 208, 210,
    211, 213, 214, 215, 217, 218, 220, 221, 223, 224, 225, 227, 228, 230, 231, 232,
    234, 235, 236, 238, 239, 241, 242, 243, 245, 246, 247, 249, 250, 251, 253, 254,
};
static inline int env_code(float x)
{
    x = clampf(x, 0.f, 127.f);
    if (x == (float)(int)x) return panel_rate[(int)x];
    return x > 0.f ? grid(13.f + 241.f * powf(x / 127.f, 0.7f)) : 13;
}
/* VOP3 rate fit measured on the FS1R. Time to cover 2/3 of the
 * distance to AIM is ln(3) time constants. See docs/EG_TIMING.md. */
#define EG_AIM (405.f / 256.f)
static inline float vop_seconds(int rate)
{
    return (0.000133f / 1.098612289f) * exp2f((float)rate / 15.5f);
}
static inline float env_seconds(float x) { return vop_seconds(env_code(x)); }

/* Log-time corrections to the VOP3 fit, in octaves. Attack 0 ~0.25 ms,
 * attack 127 reaches 69% in ~3 s (tau = -3/log(1-.69/EG_AIM)).
 * Decay 92 and 127 give .8 and 10.6 s. Release shares decay rates. */
static inline float segment_seconds(float x, int attack)
{
    int rate = env_code(x);
    float correction;
    if (attack) {
        correction = 0.207475f - 1.194156f * ((rate - 13.f) / 241.f);
    } else if (rate <= 205) {
        correction = -0.535766f * ((rate - 13.f) / 192.f);
    } else {
        correction = -0.535766f + 0.566630f * ((rate - 205.f) / 49.f);
    }
    return vop_seconds(rate) * exp2f(correction);
}
static inline float eg_gain(float seconds, float sr)
{
    float z = 1.f / (sr * seconds);
    /* Avoid subtracting close floats for long releases. */
    return z < 0.01f ? z * (1.f - z * (0.5f - z / 6.f)) : 1.f - expf(-z);
}
static inline float eg_logq(float gain)
{
    return gain < 0.01f ? -1.442695041f * gain * (1.f + gain * (0.5f + gain / 3.f))
                        : log2f(1.f - gain);
}
static inline float eg_remaining(float gain, int n)
{
    return gain >= 1.f ? 0.f : exp2f((float)n * eg_logq(gain));
}
/* LFO delay has a separate H8 lookup. Keep its old calibration. */
static inline float lfo_delay(float v) { return 0.001f * exp2f(v * (13.3f / 127.f)); }
/* CADB0: map the signed control word to the measured octave span.
 * CAEB0: HPF one-pole coefficient corresponds to 16 steps per octave. */
static inline int cutoff_word(float v) { return grid(v * (256.f / 3.f)) - 2594; }
static inline float cut_hz(float v)
{
    float delta = (cutoff_word(v) - cutoff_word(FM1ANX_CUT_PIVOT)) * (3.f / 256.f);
    return 7.6f * exp2f(FM1ANX_CUT_PIVOT * (10.5f / 127.f) + delta * (FM1ANX_CUT_RANGE / 127.f));
}
static float hpf_hz(float v)
{
    if (v < 0.5f) return 0.f;
    float hz = 1000.f * exp2f((grid(v * 2.f) - 184.f) / 16.f);
    int q = grid(32768.f * (1.f - expf(-2.f * PI_F * hz / 44100.f)));
    if (q < 2) q = 2;
    return -44100.f * log2f(1.f - q / 32768.f) * (0.69314718f / (2.f * PI_F));
}
/* Piecewise approximation of C8208. The H8 clamps to index 1020.
 * Nominal scaling of the 10-bit rate is fitted to Init at speed 88. */
static uint32_t lfo_step(float v, float sr)
{
    static const int rates[] = {1,9,17,25,33,42,53,67,85,103,120,138,154,174,196,222,252,
        272,293,319,350,389,435,493,539,584,638,704,776,824,882,952,1023};
    float x = clampf((v - 1.f) * 4.f, 0.f, 1020.f);
    int i = (int)x / 32;
    float f = (x - 32.f * i) / (i == 31 ? 28.f : 32.f);
    uint32_t rate = (uint32_t)clampf((rates[i] + (rates[i + 1] - rates[i]) * f) / 3.f + 0.5f, 1.f, 1023.f);
    return (uint32_t)((float)(rate << 12) * (44100.f / sr) + 0.5f);
}
/* 2-byte scene value (MSB*128 + LSB) */
static inline float w2(const float *s, int o) { return s[o] * 128.f + s[o + 1]; }

/* two uniforms from one xorshift step (16 bits each): half the work of two LCG draws */
static inline __attribute__((always_inline)) float white2(uint32_t *s)
{
    uint32_t x = *s ? *s : 0x9E3779B9u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5; *s = x;
    return (float)((int32_t)(int16_t)x + (int32_t)(int16_t)(x >> 16)) * (1.f / 32768.f);
}
static inline __attribute__((always_inline)) float white(uint32_t *s)
{
    *s = *s * 1664525u + 1013904223u;
    return (float)(int32_t)*s * (1.f / 2147483648.f);
}

/* Scene bytes that are switches/indices: jump at morph 0.5 instead of blending */
static const uint8_t k_switch[] = {
    AN1X_S_VOICE_MODE, AN1X_S_PEG_SW, AN1X_S_PORT_MODE, AN1X_S_LFO_RESET, AN1X_S_LFO1_WAVE, AN1X_S_ALGORITHM,
    AN1X_S_SYNC_SRC, AN1X_S_SYNC_MODSW, AN1X_S_FM_SRC1, AN1X_S_FM_SRC2,
    AN1X_S_VCO1 + AN1X_VCO_WAVE, AN1X_S_VCO1 + AN1X_VCO_PWM_SRC,
    AN1X_S_VCO2 + AN1X_VCO_WAVE, AN1X_S_VCO2 + AN1X_VCO_PWM_SRC,
    AN1X_S_VCF_TYPE, 0x43,
};
/* low bytes of 2-byte values: not clamped per byte (the combined value is clamped) */
#define SCN_USED AN1X_S_MATRIX                    /* the scene's sound part (the matrix is perf's) */
static const uint8_t k_lsb2[] = { AN1X_S_LFO1_SPEED + 1, AN1X_S_LFO2_SPEED + 1,
    AN1X_S_VCO1 + AN1X_VCO_PMOD_LSB, AN1X_S_VCO2 + AN1X_VCO_PMOD_LSB, AN1X_S_FEG_DEPTH + 1 };

/* --- envelope ----------------------------------------------------------- */
typedef struct { float ca, cd, sus, cr; } eg_coef_t;

static eg_coef_t eg_coefs(const float *s, int a, float sr)
{
    eg_coef_t c;
    c.ca = eg_gain(segment_seconds(s[a], 1), sr);
    c.cd = eg_gain(segment_seconds(s[a + 1], 0), sr);
    c.sus = uni(s[a + 2]);
    c.cr = eg_gain(segment_seconds(s[a + 3], 0), sr);
    return c;
}

static inline __attribute__((always_inline)) float eg_tick(fm1anx_env_t *g, const eg_coef_t *c)
{
    switch (g->stage) {
    case 1: g->level += (EG_AIM - g->level) * c->ca;
            if (g->level >= 1.f) { g->level = 1.f; g->stage = 2; }
            break;
    case 2: g->level += (c->sus - g->level) * c->cd;
            if (fabsf(g->level - c->sus) < 1e-4f) g->stage = 3;
            break;
    case 3: g->level = c->sus; break;
    case 4: g->level -= g->level * c->cr;
            if (g->level < 1e-3f) { g->level = 0.f; g->stage = 0; }
            break;
    default: break;
    }
    return g->level;
}

/* x^n for 0 < x < 1 (a one-pole's decay over n samples) */
static inline float pow_n(float x, int n) { return x <= 0.f ? 0.f : exp2f((float)n * log2f(x)); }

/* n samples of eg_tick at once (control rate): the same exponential segments, the stage changes inside the block
 * placed to the sample. Returns the level at the block's end. */
static float eg_block(fm1anx_env_t *g, const eg_coef_t *c, int n)
{
    while (n > 0) {
        switch (g->stage) {
        case 1: {
            float q = 1.f - c->ca, gap = EG_AIM - g->level;
            if (q <= 0.f) { g->level = 1.f; g->stage = 2; n -= 1; break; }
            float lq = eg_logq(c->ca);
            int k = (int)(log2f((EG_AIM - 1.f) / gap) / lq) + 1;  /* samples until the level passes 1 */
            if (k < 1) k = 1;
            if (k > n) { g->level = EG_AIM - gap * exp2f((float)n * lq); n = 0; }
            else { g->level = 1.f; g->stage = 2; n -= k; }
            break; }
        case 2:
            g->level = c->sus + (g->level - c->sus) * eg_remaining(c->cd, n); n = 0;
            if (fabsf(g->level - c->sus) < 1e-4f) g->stage = 3;
            break;
        case 3: g->level = c->sus; n = 0; break;
        case 4:
            g->level *= eg_remaining(c->cr, n); n = 0;
            if (g->level < 1e-3f) { g->level = 0.f; g->stage = 0; }   /* -60 dB: a tail under the others, freed (CPU) */
            break;
        default: n = 0; break;
        }
    }
    return g->level;
}

/* --- per-block parameter set (derived from the blended scene) ----------- */
typedef struct {
    int   wave, pwm_src;
    float pitch_mul, pw, pwm_depth, pmod;   /* pmod in semitones at full LFO1 */
    int   edge_i;
    float level;
} vco_p_t;

typedef struct {
    vco_p_t v1, v2;
    int   alg, sync_src, sync_modsw, fm_src1, fm_src2, vcf_type, mode, peg_target, port_mode, lfo_reset, lfo1_wave;
    float sync_semis, sync_depth, fm_depth;
    float ring, noise, feedback;
    float hpf_g, cutoff_oct, res, feg_oct, feg_vel, keytrk, vcf_mod_oct;
    float volume, aeg_vel, vca_mod;
    int peg_reverse;
    float peg_depth, peg_coef, port_s, lfo1_delay_s, pb_up, pb_down;
    eg_coef_t aeg, feg;
    uint32_t inc_lfo1, inc_lfo2;
} block_p_t;

/* --- edge: 1997-DSP style -------------------------------------------------------------
 * Owner's manual: higher values are harsher, "a value of 0 results in a sine wave".
 * Built as a DSP of the time would: a 2-pole lowpass that tracks the note (coefficient from a
 * 128-entry table), the fundamental kept at its level, and below edge ~34 a crossfade into a sine
 * from a 4096-position sine table, reaching a pure sine at 0. The darker the wave, the louder the
 * fundamental (+8.8 dB at the sine end, as on the instrument). */
static float edge_kc[128], edge_gn[128], edge_sg[128], edge_sine_w[128];
static int16_t sine_rom[1025]; /* one quadrant + endpoint, generated locally */
static uint32_t edge_ph[128];
static int edge_ready;

#define EDGE_KC_MIN 0.8f
static void edge_init(void)
{
    if (edge_ready) return;
    for (int i = 0; i <= 1024; i++) {
        float v = sinf(PI_F * (float)i / 2048.f);
        sine_rom[i] = (int16_t)(clampf(v, 0.f, 1.f) * 32767.f + 0.5f);
    }
    for (int v = 0; v < 128; v++) {
        /* Edge uses twice the panel value. Fit CA640 and CA840 to
         * harmonic loss and high-edge gain in the existing oscillator. */
        float n = 2.f * v;
        float shape = (float)(int)(0.2403f * n * (n + 100.f));
        float bend = shape / 14418.f;
        float edge = v + 10.f * (bend - v / 100.f);
        /* 0x0CA840 (the second word) holds 13762 to n = 200, then falls: 1 / (1 + a d + b d^2), d = n - 200, follows
         * it within 0.001 dB (60000 / (n (n + 100)) was up to 0.8 dB under it at edge 127) */
        float dn = n - 200.f, trim = n > 200.f ? 1.f / (1.f + 0.006119f * dn + 0.00001227f * dn * dn) : 1.f;
        float db = fmaxf(-0.05f * exp2f((100.f - edge) * (1.f / 9.6f)), -80.f);   /* dB per harmonic */
        float target = -3.f * db;                    /* loss at harmonic 4 relative to the fundamental */
        float kc = 1e9f;
        if (target > 0.05f) {
            float lo = 0.05f, hi = 200.f;
            for (int it = 0; it < 24; it++) {
                float k = sqrtf(lo * hi), l = 20.f * log10f((1.f + 16.f / (k * k)) / (1.f + 1.f / (k * k)));
                if (l > target) lo = k; else hi = k;
            }
            kc = sqrtf(lo * hi);
        }
        /* The 2-pole can't lose more than 24 dB at harmonic 4: below the floor it would sit at its search bound and
         * boost the fundamental (and every onset transient) up to x401. Stop at kc 0.8 (x2.6) and carry the darker
         * values on as the crossfade into the sine (below). */
        if (kc < EDGE_KC_MIN) kc = EDGE_KC_MIN;
        edge_kc[v] = kc;
        /* fundamental gain vs r = 10^(db/20) (+8.8 dB towards the sine), linear interpolation */
        static const float rr[8] = { 0.f, 0.386f, 0.605f, 0.753f, 0.867f, 0.92f, 0.947f, 1.f };
        static const float gd[8] = { 8.8f, 8.7f, 8.4f, 7.9f, 6.9f, 5.6f, 4.3f, 0.f };
        float r = exp2f(db * 0.16609640f);
        int j = 0; while (j < 6 && r > rr[j + 1]) j++;
        float g = exp2f((gd[j] + (gd[j + 1] - gd[j]) * clampf((r - rr[j]) / (rr[j + 1] - rr[j]), 0.f, 1.f)) * 0.16609640f);
        g *= trim;
        edge_sg[v] = 2.f / PI_F * g;                  /* sine level: a saw fundamental at this edge */
        edge_gn[v] = g * (1.f + (kc < 1e8f ? 1.f / (kc * kc) : 0.f));   /* + undo the 2-pole loss at f0 */
    }
    int vth = 0;                                  /* the lowest edge the 2-pole reaches by itself */
    while (vth < 127 && edge_kc[vth] <= EDGE_KC_MIN) vth++;
    for (int v = 0; v < 128; v++) {               /* below it the filter stays there and fades into the sine */
        edge_sine_w[v] = v >= vth ? 0.f : (float)(vth - v) / (float)vth;
        if (v < vth) { edge_kc[v] = edge_kc[vth]; edge_gn[v] = edge_gn[vth]; edge_sg[v] = edge_sg[vth]; }
        float th = edge_kc[v] < 1e8f ? -2.f * atanf(1.f / edge_kc[v]) : 0.f;   /* 2-pole phase at f0 */
        edge_ph[v] = (uint32_t)(int32_t)(th / (2.f * PI_F) * 4294967296.f);
    }
    edge_ready = 1;
}

typedef struct { float lp, g, sw, sg; uint32_t ph; } edge_t;
static edge_t edge_setup(const vco_p_t *p, float f, float sr)
{
    edge_t e; int v = p->edge_i;
    float fc = edge_kc[v] * fabsf(f);
    e.lp = fc < 0.45f * sr ? clampf(1.f - expf(-2.f * PI_F * fc / sr), 0.f, 1.f) : 1.f;
    e.g = edge_gn[v]; e.sw = edge_sine_w[v]; e.sg = edge_sg[v]; e.ph = edge_ph[v];
    return e;
}

static inline __attribute__((always_inline)) float rom_sine(uint32_t ph)
{
    /* VOP3-style 12-bit address and linear interpolation. Mirror the
     * indices, not the phase fraction, so quadrant endpoints are exact. */
    uint32_t i = (ph >> 20) & 1023u;
    int a = (ph & 0x40000000u) ? 1024 - (int)i : (int)i;
    int b = (ph & 0x40000000u) ? a - 1 : a + 1;
    float u = (float)(ph & 0xfffffu) * (1.f / 1048576.f);
    float v = sine_rom[a] + (sine_rom[b] - sine_rom[a]) * u;
    return v * ((ph >> 31) ? -1.f / 32767.f : 1.f / 32767.f);
}

/* Signed LFO1 peak excursion in semitones. Estimate the fine range
 * at one cent per step, capped by the previous curve near zero.
 * Rejoin the wide sweep smoothly at the recorded +64 anchor. */
static float pitch_mod_depth(float depth)
{
    float d = clampf(depth, -127.f, 127.f);
    float pm = d / 127.f;
    float wide = (pm < 0.f ? -pm * pm : pm * pm) * 96.f;
    if (fabsf(d) >= 64.f || fabsf(wide) <= fabsf(d) * 0.01f) return wide;
    float t = clampf((fabsf(d) - 4.f) / 60.f, 0.f, 1.f);
    return d * 0.01f + (wide - d * 0.01f) * t * t * (3.f - 2.f * t);
}

static void vco_params(vco_p_t *p, const float *s, int base, float lvl)
{
    p->wave      = (int)s[base + AN1X_VCO_WAVE];
    p->pitch_mul = osc_ratio(s[base + AN1X_VCO_PITCH], s[base + AN1X_VCO_FINE]);
    p->edge_i    = (int)clampf(s[base + AN1X_VCO_EDGE] + 0.5f, 0.f, 127.f);
    p->pw        = clampf(s[base + AN1X_VCO_PW] / 128.f, 0.002f, 0.998f); /* 64 = 50 %, extremes ~silent (recorded) */
    p->pwm_depth = bip(s[base + AN1X_VCO_PWM_DEPTH]) * 0.45f;
    p->pwm_src   = (int)s[base + AN1X_VCO_PWM_SRC];
    p->pmod      = pitch_mod_depth(w2(s, base + AN1X_VCO_PMOD_MSB) - 128.f);
    p->level     = lvl > 0.f ? lvl : 0.f;
}

/* Parameter groups, as the H8 converts them: a moved byte reworks only the coefficients that read it. Each
 * group reads only its own bytes (VCO1 also reads the algorithm, for the Inner waves). */
enum { G_MISC = 1, G_LFO = 2, G_SYNC = 4, G_VCO1 = 8, G_VCO2 = 16, G_MIX = 32, G_FEG = 64, G_VCF = 128,
       G_AEG = 256, G_VCA = 512, G_ALL = 1023 };
static uint16_t g_grp[SCN_USED];
static void groups_init(void)
{
    static int done; if (done) return; done = 1;
    for (int i = 0; i < SCN_USED; i++) {
        uint16_t g = 0;
        if (i <= 0x08) g = G_MISC; else if (i <= 0x0E) g = G_LFO;
        else if (i <= 0x16) g = G_SYNC | G_VCO1;                   /* the algorithm picks VCO1's Inner waves */
        else if (i <= 0x1F || i == AN1X_S_VCO1_LEVEL) g = G_VCO1;
        else if (i <= 0x28 || i == AN1X_S_VCO2_LEVEL) g = G_VCO2;
        else if (i == AN1X_S_RING || i == AN1X_S_NOISE || i == AN1X_S_VCA_FEEDBACK) g = G_MIX;
        else if (i >= AN1X_S_FEG_A && i <= AN1X_S_FEG_R) g = G_FEG;
        else if (i >= AN1X_S_HPF_CUTOFF && i <= AN1X_S_VCF_MOD) g = G_VCF;
        else if (i >= AN1X_S_AEG_A && i <= AN1X_S_AEG_R) g = G_AEG;
        else if (i >= AN1X_S_VCA_VOLUME && i <= AN1X_S_VCA_MOD) g = G_VCA;
        g_grp[i] = g;
    }
}

static void derive_groups(block_p_t *b, const float *s, float sr, unsigned m);
static inline void derive(block_p_t *b, const float *s, float sr) { derive_groups(b, s, sr, G_ALL); }   /* the whole set */
static void derive_groups(block_p_t *b, const float *s, float sr, unsigned m)
{
    if (m & G_MISC) {
    b->mode       = (int)s[AN1X_S_VOICE_MODE];          /* 0 poly 1 mono 2 legato */
    b->pb_up      = s[AN1X_S_PB_UP] - 64.f;              /* semitones */
    b->pb_down    = s[AN1X_S_PB_DOWN] - 64.f;
    b->peg_target = (int)s[AN1X_S_PEG_SW];               /* 1 VCO1 2 VCO2 3 both */
    b->peg_depth  = s[AN1X_S_PEG_DEPTH] - 64.f;          /* -64..+63 semitones */
    b->peg_reverse = s[AN1X_S_PEG_DECAY] < 64.f;
    float pd = fabsf(s[AN1X_S_PEG_DECAY] - 64.f) * 2.f;  /* -64..+63 */
    b->peg_coef   = pd > 0.5f ? eg_gain(env_seconds(pd), sr) : 1.f;
    b->port_mode  = (int)s[AN1X_S_PORT_MODE];
    /* ROM 0x04D2DC: the time is clamped to 8..126 and halved before the chip gets it, so the AN1x glides in 60
     * steps and anything below 8 is 8 (the Porta switch, not time 0, turns it off). */
    {
        int pt = (int)(s[AN1X_S_PORT_TIME] + 0.5f);
        pt = (pt < 8 ? 8 : pt > 126 ? 126 : pt) & ~1;
        b->port_s = 0.0015f * exp2f((float)pt * (12.f / 127.f));
    }
    b->lfo_reset  = (int)s[AN1X_S_LFO_RESET];
    }
    if (m & G_LFO) {
    b->lfo1_wave  = (int)s[AN1X_S_LFO1_WAVE];
    b->inc_lfo1   = lfo_step(w2(s, AN1X_S_LFO1_SPEED) + 1.f, sr);
    b->lfo1_delay_s = s[AN1X_S_LFO1_DELAY] > 0.5f ? lfo_delay(s[AN1X_S_LFO1_DELAY]) : 0.f;
    b->inc_lfo2   = lfo_step(w2(s, AN1X_S_LFO2_SPEED) + 1.f, sr);
    }
    if (m & G_SYNC) {
    b->alg        = (int)s[AN1X_S_ALGORITHM];            /* 0 sync off, 1 sync + FM both, 2 FM master, 3 FM slave */
    b->sync_semis = sync_pitch(s[AN1X_S_SYNC_PITCH]);
    b->sync_depth = bip(s[AN1X_S_SYNC_DEPTH]) * 48.f;
    b->sync_src   = (int)s[AN1X_S_SYNC_SRC];
    b->sync_modsw = (int)s[AN1X_S_SYNC_MODSW];           /* pitch mod to 1 master, 2 slave, 3 both */
    b->fm_depth   = fm_index(s[AN1X_S_FM_DEPTH]);
    b->fm_src1    = (int)s[AN1X_S_FM_SRC1];              /* depth source: fixed, PEG, FEG, LFO1, LFO2 */
    b->fm_src2    = (int)s[AN1X_S_FM_SRC2];              /* modulator: VCO2, VCO1, VCO1-sub, PEG, FEG, LFO1, LFO2 */
    }
    if (m & G_VCO1) {
    vco_params(&b->v1, s, AN1X_S_VCO1, uni(s[AN1X_S_VCO1_LEVEL]));
    /* SysEx wave numbers 2..4 select Inner 1..3 on sync VCO1 only.
     * Keep internal waveform IDs 4..6 and legacy extended IDs 5/6. */
    if ((int)s[AN1X_S_ALGORITHM] >= 1 && b->v1.wave >= 2 && b->v1.wave <= 4) b->v1.wave += 2;
    }
    if (m & G_VCO2) vco_params(&b->v2, s, AN1X_S_VCO2, uni(s[AN1X_S_VCO2_LEVEL]));
    if (m & G_MIX) {
    b->ring       = uni(s[AN1X_S_RING]);
    b->noise      = uni(s[AN1X_S_NOISE]) * uni(s[AN1X_S_NOISE]) * 2.9f;   /* x sum of 4 uniforms: noise 127 ~13 dB over a saw */
    /* ROM 0x04B4BA writes feedback x 171 and 0x04ABA0 each VCO level x 103 into the same voice mixer (VOP3 steps
     * 0x146..0x149): 171 v / (103 x 127) against a full VCO. The fed-back register (post VCA) sits ~3.2 dB under a
     * VCO output: 19000 fits the demos (Hardcore 5 dB too loud and duller at 13081). */
    b->feedback   = grid(s[AN1X_S_VCA_FEEDBACK] * 171.f) / 19000.f;
    }
    if (m & G_FEG) b->feg = eg_coefs(s, AN1X_S_FEG_A, sr);
    if (m & G_VCF) {
    float hp = hpf_hz(s[AN1X_S_HPF_CUTOFF]);
    b->hpf_g = hp > 0.f ? 1.f - expf(-2.f * PI_F * hp * (1.f / sr)) : 0.f;
    b->vcf_type   = (int)s[AN1X_S_VCF_TYPE];
    b->cutoff_oct = log2f(cut_hz(s[AN1X_S_VCF_CUTOFF]));
    b->res        = clampf((s[AN1X_S_RESONANCE] - 25.f) / 102.f, -0.12f, 1.f);   /* 0x0D..0x7F = -12..+102 */
    b->feg_oct    = clampf(w2(s, AN1X_S_FEG_DEPTH) - 128.f, -128.f, 127.f) * (FEG_OCT / 127.f);  /* linear: +24, +32, +127 recorded (0.127 oct per step) */
    b->feg_vel    = bip(s[AN1X_S_FEG_VEL]);
    b->keytrk     = bip(s[AN1X_S_VCF_KEYTRK]);
    b->vcf_mod_oct= bip(s[AN1X_S_VCF_MOD]) * 4.f;
    }
    if (m & G_AEG) {
    b->aeg        = eg_coefs(s, AN1X_S_AEG_A, sr);
    b->aeg.sus    = b->aeg.sus > 0.f ? powf(b->aeg.sus, 1.8f) : 0.f;   /* AEG sustain 64 (from Init) recorded ~10.7 dB below the peak: level^1.8 */
    }
    if (m & G_VCA) {
    b->volume     = s[AN1X_S_VCA_VOLUME];
    b->aeg_vel    = s[AN1X_S_AEG_VEL] - 64.f;
    b->vca_mod    = bip(s[AN1X_S_VCA_MOD]);
    }
}

/* LFO1: 21 waves (sine/tri families with offset and 180 deg variants, square, saws, S/H, smooth S/H).
 * "up" variants shift the wave upwards (estimate: +0.5 and +1.0). */
static float lfo1_shape(int w, float ph, float sh, float sh2)
{
    static const signed char fam[21] = { 0,0,0,0,0, 1,1,1,1,1, 2,2,2, 3,3, 4,4, 5,5, 6,6 };
    static const signed char off[21] = { 0,1,2,1,2, 0,1,2,1,2, 0,2,2, 0,2, 0,2, 0,2, 0,2 };
    static const signed char inv[21] = { 0,0,0,1,1, 0,0,0,1,1, 0,0,1, 0,0, 0,0, 0,0, 0,0 };
    if (w < 0 || w > 20) w = 0;
    float p = ph + (inv[w] ? 0.5f : 0.f); p -= floorf(p);
    float b;
    switch (fam[w]) {
    case 0:  b = sinf(2.f * PI_F * p); break;
    case 1:  b = 1.f - 4.f * fabsf(p - 0.5f); b = -b; break;          /* triangle, starts at -1 */
    case 2:  b = p < 0.5f ? 1.f : -1.f; break;
    case 3:  b = 1.f - 2.f * p; break;                                 /* saw down */
    case 4:  b = 2.f * p - 1.f; break;                                 /* saw up */
    case 5:  b = sh; break;
    default: b = sh2; break;
    }
    return b + 0.5f * (float)off[w];
}

static float rnd_bip(uint32_t *r) { *r = *r * 1664525u + 1013904223u; return (float)(int32_t)*r * (1.f / 2147483648.f); }

/* --- oscillator: bounded 1997-style aliasing --------------------------------
 * Original implementation: 32-bit phase, piecewise-linear waveforms and a
 * short polynomial correction at ordinary edges. Saw keeps its four-sample
 * correction. Narrow pulse edges blend in a shorter, two-sample correction;
 * hard sync deliberately retains part of its discontinuity. No oversampling,
 * injected noise, or attempt to remove every foldback product.
 */
static void bl_init(void) { }

/* waveform as slope (per full cycle) + up to two jumps at phase positions, plus an optional slope change at
 * phase tw: slope + a1 before tw, slope + a2 after (a1*tw + a2*(1-tw) = 0). The slope is integrated, so the
 * corner is naive (1/k^2 harmonics), the jumps are band-limited impulses.
 * Shapes from AN1x recordings (Dec 2026, magnitude spectra; the recording chain sags square tops):
 *   saw    falls (ramp down, jump up)
 *   pulse  width runs all the way to silence at the PW extremes (rms follows 2*sqrt(d(1-d)))
 *   saw2   saw plus a second jump 0.4x the size, at (PW - 50 %): plain saw at PW 50 %, an octave-up
 *          double saw at the extremes (-3.8 dB); fits within 0.7 dB over a full PW sweep
 *   mix    saw + 0.65 x pulse(PW), +1.9 dB over the saw at PW 50 %; fits a full PWM sweep within 0.6 dB */
typedef struct { float slope; int n; uint32_t pos[2]; float jump[2]; uint32_t tw; float a1, a2, twf; float mean; int tri; float pulse_blep; } wave_desc_t;

/* the waveform's mean (constant for a block: wave_desc sets it once) */
static float wave_mean(const wave_desc_t *w)
{
    float mean = w->slope * 0.5f;
    for (int i = 0; i < w->n; i++) {
        if (w->pos[i] == 0) continue;
        mean += w->jump[i] * (1.f - (float)w->pos[i] * (1.f / 4294967296.f));
    }
    if (w->tri) {
        float t = w->twf;
        mean += w->a1 * t * t * 0.5f + w->a1 * t * (1.f - t) + w->a2 * (1.f - t) * (1.f - t) * 0.5f;
    }
    return mean;
}

static wave_desc_t wave_desc(int wave, float pw)
{
    wave_desc_t w; uint32_t pwp = (uint32_t)(pw * 4294967295.f);
    memset(&w, 0, sizeof w);
    switch (wave) {
    case 0:  w.slope = -2.f; w.n = 1; w.jump[0] = 2.f; break;                        /* saw (falling) */
    case 1:  /* Keep some two-point residual at 50% duty. Increase it smoothly towards narrow PWM. */
             w.pulse_blep = 0.22f + 0.13f * clampf((0.5f - fminf(pw, 1.f - pw)) * 2.5f, 0.f, 1.f);
             w.slope = 0.f; w.n = 2; w.pos[1] = pwp; w.jump[0] = 2.f; w.jump[1] = -2.f; break;   /* pulse */
    case 2:  w.slope = -2.f; w.n = 2; w.jump[0] = 2.f / 1.4f; w.jump[1] = 0.8f / 1.4f;  /* saw2 */
             w.pos[1] = pwp - 0x80000000u; break;
    case 3: { const float G = 0.606f, c = 0.65f;                                      /* mix */
             w.slope = -2.f * G; w.n = 2; w.pos[1] = pwp; w.jump[0] = 2.f * (1.f + c) * G; w.jump[1] = -2.f * c * G; break; }
    default: {                                                                      /* innr1-3 */
             /* Provisional inner edges: keep their centre positions at PW 64.
              * Move the secondary edge with PW, within the cycle. */
             float centre = 0.25f * (float)(wave < 6 ? wave - 3 : 3);
             float pos = pw < 0.5f ? 2.f * pw * centre : centre + (2.f * pw - 1.f) * (1.f - centre);
             uint32_t k = (uint32_t)(clampf(pos, 0.0001f, 0.9999f) * 4294967296.f);
             w.slope = 1.2f; w.n = 2; w.pos[1] = k; w.jump[0] = -0.6f; w.jump[1] = -0.6f; }
    }
    w.tri = w.a1 != 0.f || w.a2 != 0.f;
    w.mean = wave_mean(&w);
    return w;
}

/* a wave's fundamental relative to a saw's: |sum of jumps J e^(-i 2 pi pos)| / 2 (a saw: one jump of 2 at 0).
 * The AN1x's edge 0 is a sine at that wave's fundamental: a square's sine is 2 dB over a saw's (recorded). */
static float wave_fund(const wave_desc_t *w)
{
    float re = 0.f, im = 0.f;
    for (int i = 0; i < w->n; i++) {
        uint32_t ph = w->pos[i];
        re += w->jump[i] * rom_sine(ph + 0x40000000u); im -= w->jump[i] * rom_sine(ph);
    }
    return sqrtf(re * re + im * im) * 0.5f;
}

/* zero-mean waveform value at a phase (sync jumps, integrator start value).
 * Raw shape: r(x) = slope*x + slope change + jumps already passed (pos > 0); slope + all jumps = 0. */
static inline __attribute__((always_inline)) float wave_value(const wave_desc_t *w, uint32_t ph)
{
    float x = (float)ph * (1.f / 4294967296.f);
    float r = w->slope * x - w->mean;
    if (w->pos[0] && ph >= w->pos[0]) r += w->jump[0];
    if (w->n > 1 && w->pos[1] && ph >= w->pos[1]) r += w->jump[1];
    if (w->tri) {                                          /* triangle part of the slope change */
        float t = w->twf;
        r += x < t ? w->a1 * x : w->a1 * t + w->a2 * (x - t);
    }
    return r;
}

/* A step J crossed d of a sample ago. The four-point integrated cubic
 * B-spline residual keeps a two-sample delay. For narrow pulses blend
 * the triangular (two-point) residual at the same alignment. */
static inline __attribute__((always_inline)) void pb_jump(fm1anx_osc_t *o, float J, float d, float *cur, float short_mix)
{
    float e = 1.f - d, d2 = d * d, e2 = e * e, x = d - 1.f, x2 = x * x;
    float j2 = 0.f;
    if (short_mix > 0.f) { j2 = J * short_mix; J *= 1.f - short_mix; }
    o->p2   += J * (d2 * d2 * (1.f / 24.f));
    o->prev += J * (0.5f + x * (2.f / 3.f) - x2 * x * (1.f / 3.f) - x2 * x2 * 0.125f);
    *cur    += J * (-0.5f + d * (2.f / 3.f) - d2 * d * (1.f / 3.f) + d2 * d2 * 0.125f);
    o->nxt  -= J * (e2 * e2 * (1.f / 24.f));
    if (short_mix > 0.f) {
        o->prev += j2 * (0.5f * d2);
        *cur    -= j2 * (0.5f * e2);
    }
}

/* Natural jumps in a full sample or either subspan of a sync reset. Offset
 * is how long ago that span ended; signed increments also support reverse FM. */
static inline __attribute__((always_inline)) void pb_events(fm1anx_osc_t *o, const wave_desc_t *w, uint32_t old, int32_t inc, float inv, float offset, float *cur)
{
    if (inc > 0) {
        uint32_t ainc = (uint32_t)inc;
        for (int i = 0; i < w->n; i++) {
            uint32_t d = w->pos[i] - old - 1u;
            if (d < ainc) {
                float frac = (float)(ainc - 1u - d) * inv;
                if (offset > 0.f) frac = fminf(offset + frac, 1.f);
                pb_jump(o, w->jump[i], frac, cur, w->pulse_blep);
            }
        }
    } else if (inc < 0) {
        uint32_t ainc = 0u - (uint32_t)inc;
        for (int i = 0; i < w->n; i++) {
            uint32_t d = old - w->pos[i];
            if (d < ainc) {
                float frac = (float)(ainc - d) * inv;
                if (offset > 0.f) frac = fminf(offset + frac, 1.f);
                pb_jump(o, -w->jump[i], frac, cur, w->pulse_blep);
            }
        }
    }
}

/* the output: the held sample; cur (this sample, corrected) is held for the next */
static inline __attribute__((always_inline)) float pb_out(fm1anx_osc_t *o, float cur)
{
    float y = o->p2;
    o->p2 = o->prev;
    o->prev = cur;
    return y;
}

/* one sample of an oscillator: increment inc (inv = 1/|inc|); sync_inc > 0: hard sync to a master at that
 * increment (its phase in o->phase_m) */
static inline __attribute__((always_inline)) float osc_tick(fm1anx_osc_t *o, const wave_desc_t *w, int32_t inc, float inv, int32_t sync_inc)
{
    uint32_t old = o->phase;
    float c;
    if (sync_inc > 0) {
        uint32_t om = o->phase_m;
        o->phase_m += (uint32_t)sync_inc;
        if (o->phase_m < om) {                         /* the master wrapped: reset */
            float fa = (float)o->phase_m / (float)(uint32_t)sync_inc;   /* fraction of a sample ago */
            /* Model a 12-bit reset timestamp, keeping master phase intact. */
            fa = (float)(int)(fa * 4096.f + 0.5f) * (1.f / 4096.f);
            int32_t after = (int32_t)((float)inc * fa), before = inc - after;
            uint32_t pre = old + (uint32_t)before;
            o->phase = (uint32_t)after;
            c = wave_value(w, o->phase) + o->nxt; o->nxt = 0.f;
            if (inv == 0.f && inc) inv = 1.f / fabsf((float)inc);
            pb_events(o, w, old, before, inv, fa, &c);

            /* A hard-sync reset is not an ordinary band-limited edge.
             * Keep most of the raw jump at musical slave rates; increase
             * correction near Nyquist to avoid an abrupt alias-dominated top.
             * Provisional calibration, not Yamaha microcode. */
            float rate = fabsf((float)inc) * (1.f / 4294967296.f);
            float correction = 0.25f + 0.5f * clampf((rate - 0.10f) * 4.f, 0.f, 1.f);
            pb_jump(o, (wave_value(w, 0) - wave_value(w, pre)) * correction, fa, &c, w->pulse_blep);
            pb_events(o, w, 0u, after, inv, 0.f, &c);
            return pb_out(o, c);
        }
    }
    o->phase += (uint32_t)inc;
    c = wave_value(w, o->phase) + o->nxt; o->nxt = 0.f;
    /* All waves have one wrap edge and at most one extra edge.
     * With FM defer the reciprocal until an edge actually needs it. */
    if (inc > 0 && o->phase >= old &&
        (w->n == 1 || w->pos[1] - old - 1u >= (uint32_t)inc))
        return pb_out(o, c);
    if (inv == 0.f && inc) inv = 1.f / fabsf((float)inc);
    pb_events(o, w, old, inc, inv, 0.f, &c);
    return pb_out(o, c);
}

/* the per-sample oscillator section of a voice for one pair (VCO2 the FM source, VCO1 with sync/FM, edge) */
typedef struct {
    wave_desc_t w1, w2; edge_t ed1, ed2;
    int32_t inc1, inc2, incm; float inv1, inv2, fm_k, fm_slow, sub_inc, fm_norm;
    int fm_src2, fm_to_slave, fm_to_master, sync;
    float wide_sync; /* unclamped slave distance, zero on ordinary path */
} pair_p_t;
/* Edge is a loudness/shape control, not a second FM depth control. Keep the
 * audio tap untouched; use the bounded oscillator control tap for FM. */
static inline float fm_tap_norm(float nominal_peak) { return 1.f / fmaxf(1.f, nominal_peak); }
static inline __attribute__((always_inline)) float fm_control(float sample, float norm)
{
    /* Bipolar FM tap on a fixed grid, with an exact zero crossing. */
    float x = clampf(sample * norm, -1.f, 1.f);
    return (float)(int)((x + 1.f) * 8192.f + 0.5f) * (1.f / 16384.f);
}
/* For downward slave-only sync, scale VCO2 deviation with the slave
 * ratio. Otherwise a high modulator can overwhelm the low carrier and
 * the sync pitch envelope barely changes the spectrum. Estimated law. */
static inline float slave_fm_scale(int alg, int source, float sync_mul)
{
    return alg == 3 && source == 0 && sync_mul < 1.f ? sync_mul : 1.f;
}

/* For extreme FM, keep the full phase distance until AFTER sync.
 * At these rates sample the raw wave, letting partials fold. Drain the
 * pending two-sample residual. The exact chip boundary is unknown. */
static inline uint32_t wrap_distance(float distance)
{
    float cycles = distance * (1.f / 4294967296.f);
    float frac = cycles - (float)(int)cycles;
    if (frac < 0.f) return 0u - (uint32_t)(-frac * 4294967296.f);
    return (uint32_t)(frac * 4294967296.f);
}
static inline float overrate_tick(fm1anx_osc_t *o, const wave_desc_t *w, float distance, int32_t master)
{
    uint32_t start = o->phase;
    if (master > 0) {
        o->phase_m += (uint32_t)master;
        if (o->phase_m < (uint32_t)master) {
            float frac = (float)o->phase_m / (float)master;
            distance *= (float)grid(frac * 4096.f) / 4096.f;
            start = 0;
        }
    }
    o->phase = start + wrap_distance(distance);
    float cur = wave_value(w, o->phase) + o->nxt;
    o->nxt = 0.f;
    return pb_out(o, cur);
}

static inline void fm_route(pair_p_t *p, int alg)
{
    p->sync = alg != 0;
    p->fm_to_master = alg == 1 || alg == 2;
    p->fm_to_slave = alg == 0 || alg == 1 || alg == 3;
}

/* Experimental direct 12-bit voice lookup. Keep all phase bits in
 * the accumulator, including those below the table address. */
static inline float voice_sine(uint32_t phase)
{
    return rom_sine(phase & 0xfff00000u);
}

static inline __attribute__((always_inline)) void osc_pair(const pair_p_t *p, fm1anx_osc_t *o1, fm1anx_osc_t *o2, uint32_t *subph, float *s1o, float *s2o)
{
    /* Read the phase that produced p2, including past sync wraps and FM.
     * Subtracting twice the current increment would only work at fixed pitch. */
    uint32_t ph1 = o1->previous_phase, ph2 = o2->previous_phase;
    o1->previous_phase = o1->phase;
    o2->previous_phase = o2->phase;
    float s2 = osc_tick(o2, &p->w2, p->inc2, p->inv2, 0);
    if (p->ed2.lp < 1.f) { o2->lp += (s2 - o2->lp) * p->ed2.lp; o2->lp2 += (o2->lp - o2->lp2) * p->ed2.lp; s2 = o2->lp2; }
    s2 *= p->ed2.g;
    if (p->ed2.sw > 0.f) s2 += (voice_sine(ph2 + p->ed2.ph) * p->ed2.sg - s2) * p->ed2.sw;
    /* FM modulator (source 2): VCO2, VCO1 (self), VCO1 sub-octave, or a slow source. Oscillator modulators are
     * unipolar (0..1) on the AN1x: FM depth also raises the carrier pitch (recorded: 264 -> 538 Hz over a sweep) */
    /* The sub oscillator must keep phase even at zero depth. */
    if (p->fm_src2 == 2) *subph += wrap_distance(p->sub_inc);
    float fmod = 0.f;
    if (p->fm_k != 0.f) switch (p->fm_src2) {
    case 0:  fmod = fm_control(o2->last, p->fm_norm); break;
    case 1:  /* Model the self-FM feedback filter with two delayed samples.
              * Unity at DC and a zero at Nyquist. No filtering of VCO2. */
        fmod = fm_control(0.5f * (o1->last + o1->prior), p->fm_norm); break;
    case 2:  fmod = (*subph & 0x80000000u) ? 0.f : 1.f; break;
    default: fmod = p->fm_slow; break;
    }
    /* VCO1: linear FM on the integer phase increment (can go through zero) */
    int32_t i1 = p->inc1, im = p->incm;
    float wide = p->wide_sync;
    if (p->fm_k != 0.f) {
        float d = p->fm_k * fmod;
        if (p->fm_to_slave) {
            float distance = (wide != 0.f ? wide : (float)p->inc1) + d;
            if (fabsf(distance) >= 2147483648.f) wide = distance;
            else { i1 = (int32_t)distance; wide = 0.f; }
        }
        if (p->fm_to_master) im = (int32_t)clampf((float)p->incm + d, 1.f, 1932735283.f);
    }
    float in1 = i1 == p->inc1 ? p->inv1 : 0.f;   /* FM moves the increment */
    float s1 = wide != 0.f ? overrate_tick(o1, &p->w1, wide, p->sync ? im : 0) : osc_tick(o1, &p->w1, i1, in1, p->sync ? im : 0);
    if (p->ed1.lp < 1.f) { o1->lp += (s1 - o1->lp) * p->ed1.lp; o1->lp2 += (o1->lp - o1->lp2) * p->ed1.lp; s1 = o1->lp2; }
    s1 *= p->ed1.g;
    if (p->ed1.sw > 0.f) s1 += (voice_sine(ph1 + p->ed1.ph) * p->ed1.sg - s1) * p->ed1.sw;
    o2->last = s2; o1->prior = o1->last; o1->last = s1;
    *s1o = s1; *s2o = s2;
}

static inline int32_t hz_inc(float hz, float isr)
{
    float x = clampf(hz * isr, -0.45f, 0.45f);
    return (int32_t)(x * 4294967296.f);
}

/* --- multimode VCF, built the way mid-90s DSP synths did it -------------------
 * LPF24 / LPF18: digital Moog ladder after Stilson & Smith (CCRMA, ICMC 1996):
 *   four one-pole sections  y = g(x + 0.3 x[n-1]) + (1 - 1.3 g) y   (pole + zero at -0.3),
 *   global feedback taken from the PREVIOUS output sample (no zero-delay solve),
 *   feedback clamped at the calibrated loop ceiling,
 *   with passband compensation: the AN1x recordings keep the fundamental level at any resonance.
 * LPF12 / BPF / HPF12 / BEF: Chamberlin state-variable filter (1985), 2x oversampled,
 *   band state clipped for the same saturating-DSP edge.
 */
typedef struct { float g, k, f, q, hp_mix; } vcf_coef_t;

/* one-pole g for the Stilson/Smith section y = g(x + 0.3x1) + (1 - 1.3g)y with exactly -3 dB at fc,
 * so the 4-pole ladder is -12 dB at the nominal cutoff, as measured on the AN1x */
static float ladder_g(float fc, float sr)
{
    /* Precompute the previous ladder solution at x=i*0.272/256.
     * Interpolate in normalized frequency, keeping resonance independent. */
    static const float lut[257] = {
        0.000000000f, 0.005118214f, 0.010202500f, 0.015253210f, 0.020270690f, 0.025255280f, 0.030207318f, 0.035127135f,
        0.040015059f, 0.044871414f, 0.049696517f, 0.054490683f, 0.059254223f, 0.063987442f, 0.068690643f, 0.073364123f,
        0.078008177f, 0.082623094f, 0.087209162f, 0.091766662f, 0.096295873f, 0.100797071f, 0.105270527f, 0.109716509f,
        0.114135281f, 0.118527105f, 0.122892239f, 0.127230937f, 0.131543450f, 0.135830026f, 0.140090910f, 0.144326343f,
        0.148536564f, 0.152721809f, 0.156882310f, 0.161018297f, 0.165129996f, 0.169217631f, 0.173281424f, 0.177321592f,
        0.181338352f, 0.185331916f, 0.189302494f, 0.193250294f, 0.197175521f, 0.201078377f, 0.204959063f, 0.208817776f,
        0.212654712f, 0.216470062f, 0.220264018f, 0.224036767f, 0.227788496f, 0.231519387f, 0.235229623f, 0.238919381f,
        0.242588840f, 0.246238174f, 0.249867556f, 0.253477156f, 0.257067143f, 0.260637684f, 0.264188943f, 0.267721083f,
        0.271234264f, 0.274728646f, 0.278204385f, 0.281661636f, 0.285100554f, 0.288521288f, 0.291923989f, 0.295308805f,
        0.298675881f, 0.302025363f, 0.305357393f, 0.308672112f, 0.311969660f, 0.315250174f, 0.318513791f, 0.321760645f,
        0.324990870f, 0.328204597f, 0.331401956f, 0.334583076f, 0.337748083f, 0.340897104f, 0.344030262f, 0.347147680f,
        0.350249480f, 0.353335782f, 0.356406703f, 0.359462362f, 0.362502875f, 0.365528354f, 0.368538915f, 0.371534669f,
        0.374515727f, 0.377482198f, 0.380434190f, 0.383371811f, 0.386295165f, 0.389204359f, 0.392099494f, 0.394980674f,
        0.397848000f, 0.400701570f, 0.403541485f, 0.406367841f, 0.409180737f, 0.411980266f, 0.414766523f, 0.417539602f,
        0.420299595f, 0.423046594f, 0.425780688f, 0.428501968f, 0.431210520f, 0.433906433f, 0.436589793f, 0.439260684f,
        0.441919193f, 0.444565401f, 0.447199391f, 0.449821245f, 0.452431044f, 0.455028867f, 0.457614793f, 0.460188900f,
        0.462751266f, 0.465301965f, 0.467841075f, 0.470368669f, 0.472884821f, 0.475389604f, 0.477883090f, 0.480365350f,
        0.482836454f, 0.485296473f, 0.487745474f, 0.490183527f, 0.492610699f, 0.495027055f, 0.497432662f, 0.499827585f,
        0.502211888f, 0.504585635f, 0.506948889f, 0.509301711f, 0.511644163f, 0.513976307f, 0.516298201f, 0.518609906f,
        0.520911480f, 0.523202981f, 0.525484466f, 0.527755993f, 0.530017616f, 0.532269392f, 0.534511376f, 0.536743620f,
        0.538966180f, 0.541179107f, 0.543382454f, 0.545576273f, 0.547760615f, 0.549935529f, 0.552101067f, 0.554257276f,
        0.556404207f, 0.558541906f, 0.560670422f, 0.562789801f, 0.564900090f, 0.567001335f, 0.569093581f, 0.571176872f,
        0.573251253f, 0.575316768f, 0.577373459f, 0.579421370f, 0.581460542f, 0.583491017f, 0.585512836f, 0.587526040f,
        0.589530668f, 0.591526760f, 0.593514355f, 0.595493493f, 0.597464210f, 0.599426544f, 0.601380533f, 0.603326213f,
        0.605263620f, 0.607192791f, 0.609113759f, 0.611026561f, 0.612931230f, 0.614827800f, 0.616716305f, 0.618596777f,
        0.620469250f, 0.622333754f, 0.624190323f, 0.626038986f, 0.627879776f, 0.629712722f, 0.631537854f, 0.633355202f,
        0.635164795f, 0.636966661f, 0.638760830f, 0.640547328f, 0.642326184f, 0.644097424f, 0.645861075f, 0.647617164f,
        0.649365716f, 0.651106758f, 0.652840313f, 0.654566408f, 0.656285066f, 0.657996311f, 0.659700168f, 0.661396658f,
        0.663085806f, 0.664767634f, 0.666442164f, 0.668109418f, 0.669769417f, 0.671422183f, 0.673067736f, 0.674706097f,
        0.676337285f, 0.677961321f, 0.679578225f, 0.681188014f, 0.682790708f, 0.684386325f, 0.685974884f, 0.687556402f,
        0.689130896f, 0.690698383f, 0.692258881f, 0.693812406f, 0.695358973f, 0.696898600f, 0.698431300f, 0.699957090f,
        0.701475985f, 0.702987998f, 0.704493145f, 0.705991438f, 0.707482893f, 0.708967522f, 0.710445338f, 0.711916355f,
        0.713380584f,
    };
    float x = fc / sr;
    float pos = clampf(x * (256.f / 0.272f), 0.f, 256.f);
    int i = pos < 256.f ? (int)pos : 255;
    float g = lut[i] + (lut[i + 1] - lut[i]) * (pos - (float)i);
    if (x > 0.272f) g += (x - 0.272f) * 1.077f;   /* above ~12 kHz @44.1: extend so the top reaches ~18 kHz */
    return clampf(g, 0.f, 0.87f);
}

static float ladder_curve(float res)
{
    static const float kd[5] = { -12.f, 0.f, 50.f, 90.f, 102.f }, kk[5] = { -0.32f, 0.45f, 2.8f, 3.87f, 4.15f };
    /* H8 resonance operand (CB0C2). Keep measured ladder anchors
     * and interpolate in coefficient space up to raw 125. */
    float d = res * 102.f;
    int i = 0; while (i < 3 && d > kd[i + 1]) i++;
    float f = clampf((d - kd[i]) / (kd[i + 1] - kd[i]), 0.f, 1.f);
    if (i < 3) {
        float a = exp2f(-kd[i] / 25.f), b = exp2f(-kd[i + 1] / 25.f);
        float q = grid(clampf(d, -12.f, 100.f) * 64.f) / 64.f;
        float h8 = clampf((exp2f(-q / 25.f) - a) / (b - a), 0.f, 1.f);
        f += 0.35f * (h8 - f); /* blend into the measured ladder response */
    }
    return kk[i] + (kk[i + 1] - kk[i]) * f;
}

static vcf_coef_t vcf_coefs(float fc, float res, float sr, int type)
{
    vcf_coef_t c = {0};
    /* Each filter is its own DSP block. Compute only the active family's
     * coefficients. */
    if (type <= 1) {
        /* ladder feedback per displayed resonance (-12..+102), fitted to AN1x LPF24 recordings:
         * 0 -> slight bump (+0.5 dB), +50 -> +13 dB, +90 -> ~+30 dB, +102 -> near oscillation,
         * -12 -> negative feedback, -12 dB point ~0.65 oct lower than at 0 */
        c.k = ladder_curve(res);
        /* resonance pulls the ladder frequency down: on the AN1x the res-0 cutoff sits ~0.8 oct above the
         * res-102 ringing pitch for the same setting */
        c.g = ladder_g(fc * exp2f(0.28f * (1.f - fmaxf(c.k, 0.f) * (1.f / 4.15f))), sr);
        /* Leave a margin below the four-pole loop's unity-gain boundary.
         * The extra sample of delay lowers that boundary at high cutoff. */
        float limit = 3.985f + c.g * (0.45f - 1.16f * c.g);
        /* Compress only the top of the measured curve. Avoid a dead zone
         * at +100..102 and keep the original pitch compensation above. */
        float start = fminf(3.87f, limit - 0.05f);
        if (c.k > start) c.k = start + (c.k - start) * ((limit - start) / (4.15f - start));
        return c;
    }
    float rp = res > 0.f ? powf(res, 1.3f) : 0.f;
    c.f = 2.f * sinf(PI_F * clampf(fc, 20.f, sr * 0.45f) / (2.f * sr));   /* SVF at 2x rate */
    c.q = 2.f * (1.f - 0.995f * rp) - (res < 0.f ? res * 4.f : 0.f);      /* negative resonance: extra damping */
    if (c.q < 0.01f) c.q = 0.01f;
    /* Chamberlin stability limit (f < 2 - q): cap the top cutoff, as old digital filters did */
    float fmax = 1.9f - c.q;
    if (fmax < 0.35f) fmax = 0.35f;
    if (c.f > fmax) c.f = fmax;
    /* HPF12 sees the same held sample twice. The second high tap loses
     * treble as damping increases. Blend back part of the first tap,
     * fading out at low cutoff or high resonance. */
    if (type == 4) c.hp_mix = 0.5f * c.f * c.q;
    return c;
}

/* Original measured ladder curve and feedback ceiling (pre-build 59). */
static inline __attribute__((always_inline)) float ladder_feedback(float x)
{
    return clampf(x, -8.3f, 8.3f);
}

static inline __attribute__((always_inline)) float vcf_tick(fm1anx_vcf_t *f, float x, const vcf_coef_t *c, int type)
{
    if (type <= 1) {                                       /* ladder */
        /* compensated; the feedback term saturates at the old ceiling (k 4.15 x 2), so at
         * low resonance a full-level wave passes clean (the AN1x keeps a sine a sine) */
        float in = fm1anx_dsp_knee(x * (1.f + c->k) - ladder_feedback(c->k * f->y[3]), LAD_K, LAD_C);
        float a = 1.f - 1.3f * c->g;
        for (int i = 0; i < 4; i++) {
            float y = c->g * (in + 0.3f * f->x[i]) + a * f->y[i];
            f->x[i] = in; f->y[i] = y; in = y;
        }
        return type == 0 ? f->y[3] : f->y[2];              /* 24 dB : 18 dB tap */
    }
    float first = 0.f, high = 0.f, notch = 0.f;                          /* Chamberlin, two passes */
    for (int p = 0; p < 2; p++) {
        f->low += c->f * f->band;
        high = x - f->low - c->q * f->band;
        if (!p) first = high;
        f->band = fm1anx_dsp_sat(f->band + c->f * high);
        notch = high + f->low;
    }
    switch (type) {
    case 3:  return f->band;                               /* BPF */
    case 4:  return high + c->hp_mix * (first - high);                                  /* HPF12 */
    case 5:  return notch;                                 /* BEF */
    default: return f->low;                                /* LPF12 */
    }
}

/* --- voice allocation ----------------------------------------------------- */
static void tune_stack_voice(fm1anx_voice_t *v, float spread)
{
    float d = v->detune_pos * spread;
    v->vco1_ratio = d == 0.f ? 1.f : semis(d);
}

void fm1anx_set_spread(fm1anx_engine_t *e, float semitones, float width)
{
    e->layer_pan = width;
    if (e->separation == semitones) return;
    e->separation = semitones;
    for (int i = 0; i < e->nvoices; i++)
        if (e->voice[i].aeg.stage) tune_stack_voice(&e->voice[i], semitones);
}

static int mode_of(const fm1anx_engine_t *e);

static void voice_start(fm1anx_engine_t *e, fm1anx_voice_t *v, int note, int vel, int retrig,
                        int layer, float detune, float pan)
{
    /* A pending overload fade belongs to the previous allocation. A
     * legato note can also land on a slot that has already faded out. */
    /* Approximate equal power when overload forces both mono banks
     * below five voices. Cap at +4 dB even for a single survivor. */
    static const float power[6] = {1.f, 1.581139f, 1.581139f, 1.290994f, 1.118034f, 1.f};
    v->stack_target = 1.f;
    if (e->layer_mode == FM1ANX_LAYER_DUAL_UNISON && e->layer_only < 0 &&
        e->cap >= 2 && e->cap < e->nvoices && e->cap < 10 && mode_of(e) != 0)
        v->stack_target = power[e->cap / 2];
    if (!v->aeg.stage) v->stack_trim = v->stack_target;
    v->kill = 0;
    v->vb_age = 0; v->vb_idx = -1;                   /* its own parameter set: derived at once */
    if (v->aeg.stage == 0) { v->fe_in = v->fe_mix = 0.f; v->fbc = 1.f; }   /* a fresh voice: feedback hold from 1 */
    float target = note_hz((float)note);
    int glide = e->porta_on && e->porta_s > 0.f && e->last_hz > 0.f;
    if (glide && e->patch) {                              /* mono/legato "fingered": glide only when legato */
        const uint8_t *sc = e->patch->scene[e->morph < 0.5f ? 0 : 1];
        if (sc[AN1X_S_VOICE_MODE] != 0 && sc[AN1X_S_PORT_MODE] == 1 && e->nheld <= 1) glide = 0;
    }
    if (!glide && !(v->gate && !retrig)) v->glide_freq = target;     /* no portamento: jump */
    else if (!v->gate || retrig) v->glide_freq = glide ? e->last_hz : target;
    v->note = (int8_t)note; v->velocity = (uint8_t)vel; v->gate = 1; v->age = ++e->age;
    v->freq = target; v->layer = (int8_t)layer; v->detune_pos = detune; v->pan = pan;
    tune_stack_voice(v, e->separation);
    if (retrig) {
        v->rnd = rnd_bip(&e->rng);
        v->lfo_t = 0.f;
        if (e->patch && e->patch->scene[layer < 0 ? (int)(e->morph >= 0.5f) : layer][AN1X_S_LFO_RESET])
        {
            e->lfo[layer + 1].p1 = 0;
            e->lfo[layer + 1].valid = 0;
        }
        v->aeg.stage = 1; v->feg.stage = 1; v->peg = 1.f;
        if (v->aeg.level < 1e-4f) {
            /* Approximate free-running detuned VCOs while idle, without
             * rendering a silent voice. Carry only phase, never audio state. */
            if (!v->o1.fresh) {
                uint32_t idle = e->frame - v->end_frame;
                v->coast1 = v->o1.phase + idle * v->last_inc1;
                v->coast2 = v->o2.phase + idle * v->last_inc2;
            }
            memset(&v->o1, 0, sizeof v->o1); memset(&v->o2, 0, sizeof v->o2);
            v->subph = 0u;   /* VCO1s starts with VCO1 on a cold attack */
            v->o1.fresh = v->o2.fresh = 1; v->cz1 = v->cz2 = 0.f; v->vb_age = 0; v->vb_idx = -1;   /* the held sample from the wave at the phase */
            /* Idle voices are not ticked. A stale resonant filter or coupling
             * capacitor would otherwise be frozen and re-excited by the next
             * attack, even with every mixer source off. Reset only on a cold
             * retrigger; keep the state of audible/legato voices. */
            memset(&v->vcf, 0, sizeof v->vcf);
            v->hpf = v->dc_x = v->dc_y = v->fb = 0.f;
            v->glide_freq = glide ? e->last_hz : target;
        }
    }
}

void fm1anx_init(fm1anx_engine_t *e, float sample_rate, int voices)
{
    memset(e, 0, sizeof *e);
    e->sr = sample_rate; e->inv_sr = 1.f / sample_rate;
    e->nvoices = voices < 1 ? 1 : voices > FM1ANX_MAX_VOICES ? FM1ANX_MAX_VOICES : voices;
    e->noise = 0x12345678u; e->rng = 0x9E3779B9u;
    for (int i = 0; i < FM1ANX_MAX_VOICES; i++) e->voice[i].noise = 0x12345678u + 0x9E3779B9u * (uint32_t)i;
    e->part_gain[0] = e->part_gain[1] = 1.f;
    e->out_gain = 0.077f; e->vol = 1.f;   /* AN1x gain staging: saw peak ~0.12, mixer ceiling ~1.0 (recordings) */
    e->split_note = 60;
    for (int i = 0; i < AN1X_SCENE_SIZE; i++) e->over[i] = -1;
    bl_init();
    edge_init();
    for (int i = 0; i < FM1ANX_MAX_VOICES; i++) e->voice[i].note = -1;
    e->layer_only = -1;
}

void fm1anx_set_patch(fm1anx_engine_t *e, const an1x_voice_t *patch)
{
    e->patch = patch; e->cap = e->nvoices;
    for (int i = 0; i < e->nvoices; i++)
        e->voice[i].last_inc1 = e->voice[i].last_inc2 = 0;
}

void fm1anx_shed(fm1anx_engine_t *e, int floor)
{
    int cap = e->cap > 0 && e->cap < e->nvoices ? e->cap : e->nvoices;
    if (floor < 1) floor = 1;
    if (cap > floor) --cap;
    e->cap = cap;

    /* Count actual work. Repeated CPU warnings used to kill another
     * voice even after the stack was already below the budget. */
    int count = 0, balance = 0;
    for (int i = 0; i < e->nvoices; ++i) {
        const fm1anx_voice_t *v = &e->voice[i];
        if (!v->aeg.stage || v->kill) continue;
        ++count;
        if (v->gate) balance += v->layer == 0 ? 1 : v->layer == 1 ? -1 : 0;
    }
    if (count <= cap) return;

    /* Fade one tail first, then the quietest voice from the larger
     * scene. The cap limits future allocation, not physical slot IDs. */
    fm1anx_voice_t *q = 0;
    int larger = balance > 0 ? 0 : 1;
    int best = 3;
    for (int i = 0; i < e->nvoices; ++i) {
        fm1anx_voice_t *v = &e->voice[i];
        if (!v->aeg.stage || v->kill) continue;
        int rank = !v->gate ? 0 : balance && v->layer != larger ? 2 : 1;
        if (!q || rank < best || (rank == best && v->aeg.level < q->aeg.level)) {
            q = v;
            best = rank;
        }
    }
    if (q) q->kill = 1;
}
void fm1anx_set_morph(fm1anx_engine_t *e, float m) { e->morph = clampf(m, 0.f, 1.f); }

static int mode_of(const fm1anx_engine_t *e)
{
    if (!e->patch) return 0;
    const uint8_t *s = e->patch->scene[e->morph < 0.5f ? 0 : 1];
    return s[AN1X_S_VOICE_MODE];
}

/* voices a note expands to, by layer mode, as the AN1x divides its 10 voices: layer (-1 morph / 0 / 1), detune,
 * pan. Unison in poly mode: 2 voices a note (5-note polyphony), in mono / legato: 5 voices a note. Dual / split
 * unison stack only in mono / legato (5 voices a scene); in poly they are dual / split. Separate spreads them in
 * the stereo field, Unison Detune detunes them (owner's manual, Layer parameters). */
#define STACK_MAX 10
typedef struct { int n; int8_t layer[STACK_MAX]; float det[STACK_MAX], pan[STACK_MAX]; } stack_t_;
static void stack_uni(stack_t_ *st, int layer, int count, float d, float p0, float p1)
{
    for (int k = 0; k < count && st->n < STACK_MAX; k++) {
        float t = count > 1 ? (float)k / (float)(count - 1) : 0.5f;   /* 0..1 across the stack */
        st->layer[st->n] = (int8_t)layer;
        st->det[st->n] = d * (2.f * t - 1.f);
        st->pan[st->n] = p0 + (p1 - p0) * t;
        st->n++;
    }
}
static stack_t_ note_stack(const fm1anx_engine_t *e, int note, int mono)
{
    stack_t_ st; st.n = 0;
    /* Store positions so a live edit can widen even a zero-width stack. */
    const float d = 0.5f, p = 1.f;
    float zone = note < e->split_note ? -p : p;
    int budget = e->cap > 0 && e->cap < e->nvoices ? e->cap : e->nvoices;
    /* Reduced polyphony must not truncate just the sharp end or scene 2.
     * Reserve equal banks when both five-voice groups play together. */
    int count = budget < 5 ? budget : 5;
    int pair = e->layer_only >= 0 ? count : budget < 2 ? 1 : budget / 2;
    if (pair > 5) pair = 5;
    int side = note < e->split_note ? 0 : 1;
    int m = e->layer_mode;
    if (!mono && m == FM1ANX_LAYER_DUAL_UNISON) m = FM1ANX_LAYER_DUAL;     /* poly: no unison stack */
    if (!mono && m == FM1ANX_LAYER_SPLIT_UNISON) m = FM1ANX_LAYER_SPLIT;
    switch (m) {
    case FM1ANX_LAYER_UNISON:
        stack_uni(&st, -1, mono ? count : 2, d, -p, p); break;
    case FM1ANX_LAYER_DUAL_UNISON:
        stack_uni(&st, 0, pair, d, -p, -p); stack_uni(&st, 1, pair, d, p, p); break;
    case FM1ANX_LAYER_DUAL:
        stack_uni(&st, 0, 1, 0.f, -p, -p);
        stack_uni(&st, 1, 1, 0.f, p, p); break;
    case FM1ANX_LAYER_SPLIT_UNISON:
        stack_uni(&st, side, count, d, zone, zone); break;
    case FM1ANX_LAYER_SPLIT:
        stack_uni(&st, side, 1, 0.f, zone, zone); break;
    default:
        stack_uni(&st, -1, 1, 0.f, 0.f, 0.f); break;
    }
    return st;
}

static void release(fm1anx_voice_t *v)
{
    v->gate = 0;
    if (v->aeg.stage) v->aeg.stage = v->feg.stage = 4;
}

/* Alternate and Random move the note as a whole (AN1x manual p.76). */
static void pan_mode_apply(fm1anx_engine_t *e, stack_t_ *st)
{
    if (!e->pan_mode) return;
    float pos;
    if (e->pan_mode == 1) {
        pos = e->pan_flip == 0 ? -1.f : e->pan_flip == 1 ? 1.f : 0.f;
        e->pan_flip = (e->pan_flip + 1) % 3;
    } else pos = rnd_bip(&e->rng);
    for (int i = 0; i < st->n; i++) st->pan[i] = pos;
}

void fm1anx_note_on(fm1anx_engine_t *e, int note, int vel)
{
    if (vel == 0) { fm1anx_note_off(e, note); return; }
    stack_t_ st = note_stack(e, note, mode_of(e) != 0);
    if (e->layer_only >= 0) {                           /* one receive channel: its layer only */
        int j = 0;
        for (int k = 0; k < st.n; k++)
            if (st.layer[k] < 0 || st.layer[k] == e->layer_only) { st.layer[j] = st.layer[k]; st.det[j] = st.det[k]; st.pan[j] = st.pan[k]; j++; }
        if (!j) return;
        st.n = j;
    }
    pan_mode_apply(e, &st);
    int mode = mode_of(e);
    if (mode != 0) {                                    /* mono / legato: voices 0..n-1 */
        int legato = (mode == 2) && e->nheld > 0;
        if (e->nheld < 16) e->held[e->nheld++] = (int8_t)note;
        int k = st.n < e->nvoices ? st.n : e->nvoices;
        for (int i = k; i < e->nvoices; i++) if (e->voice[i].gate) release(&e->voice[i]);
        for (int i = 0; i < k; i++) voice_start(e, &e->voice[i], note, vel, !legato || !e->voice[i].aeg.stage, st.layer[i], st.det[i], st.pan[i]);
        e->last_hz = note_hz((float)note);
        return;
    }
    for (int i = 0; i < e->nvoices; i++)                 /* same note again: release the old stack (on this */
        if (e->voice[i].note == note && e->voice[i].gate      /* layer only, when a receive channel picks one) */
            && (e->layer_only < 0 || e->voice[i].layer < 0 || e->voice[i].layer == e->layer_only)) release(&e->voice[i]);
    uint32_t stack_age = ++e->age;
    for (int k = 0; k < st.n; k++) {
        fm1anx_voice_t *pick = 0;
        int cap = e->cap > 0 && e->cap < e->nvoices ? e->cap : e->nvoices;
        /* Survivors can occupy high slots after a balanced fade. Limit
         * simultaneous allocations by count, not by their array index. */
        int busy = 0;
        for (int i = 0; i < e->nvoices; i++) {
            if (e->voice[i].aeg.stage && !e->voice[i].kill) ++busy;
            else if (!pick) pick = &e->voice[i];
        }
        if (busy >= cap) pick = 0;
        if (!pick) for (int i = 0; i < e->nvoices; i++) {      /* steal: released first, then oldest */
            fm1anx_voice_t *v = &e->voice[i];
            if (!v->aeg.stage || v->kill) continue;
            if (v->age == stack_age && v->gate) continue;   /* never steal from this same stack */
            if (!pick || (!v->gate && pick->gate) || (v->gate == pick->gate && v->age < pick->age)) pick = v;
        }
        if (!pick) break;
        voice_start(e, pick, note, vel, 1, st.layer[k], st.det[k], st.pan[k]);
        pick->age = stack_age; e->age = stack_age;          /* whole stack shares one age */
    }
    e->last_hz = note_hz((float)note);
}

void fm1anx_note_off(fm1anx_engine_t *e, int note)
{
    if (mode_of(e) != 0) {
        int j = 0;
        for (int i = 0; i < e->nheld; i++) if (e->held[i] != note) e->held[j++] = e->held[i];
        e->nheld = j;
        stack_t_ s2 = note_stack(e, j ? e->held[j - 1] : note, 1);
        for (int i = 0; i < e->nvoices; i++) {
            fm1anx_voice_t *v = &e->voice[i];
            if (j > 0 && i < s2.n && v->gate) {
                if (v->note != e->held[j - 1]) {
                    voice_start(e, v, e->held[j - 1], v->velocity, 0, s2.layer[i], s2.det[i], e->pan_mode ? v->pan : s2.pan[i]);
                }
            } else if (v->gate) release(v);
        }
        if (j > 0) e->last_hz = note_hz((float)e->held[j - 1]);
        return;
    }
    for (int i = 0; i < e->nvoices; i++) {
        fm1anx_voice_t *v = &e->voice[i];
        if (v->note == note && v->gate && (e->layer_only < 0 || v->layer < 0 || v->layer == e->layer_only)) release(v);
    }
}

void fm1anx_all_off(fm1anx_engine_t *e)
{
    e->nheld = 0;
    for (int i = 0; i < FM1ANX_MAX_VOICES; i++) release(&e->voice[i]);
}

/* --- render ----------------------------------------------------------------- */
/* is scene byte i a continuous setting that may slew (not a switch / list, not part of a 2-byte value)? */
static uint8_t k_slew[AN1X_SCENE_SIZE];
static void slew_init(void)
{
    static int done; if (done) return; done = 1;
    for (int i = 0; i < AN1X_SCENE_SIZE; i++) k_slew[i] = i < AN1X_S_MATRIX;
    for (unsigned i = 0; i < sizeof k_switch; i++) k_slew[k_switch[i]] = 0;
    for (unsigned k = 0; k < sizeof k_lsb2; k++) { k_slew[k_lsb2[k]] = 0; if (k_lsb2[k]) k_slew[k_lsb2[k] - 1] = 0; }
    static const uint8_t no[] = { AN1X_S_VCO1 + AN1X_VCO_PITCH, AN1X_S_VCO2 + AN1X_VCO_PITCH, AN1X_S_PB_UP, AN1X_S_PB_DOWN };
    for (unsigned i = 0; i < sizeof no; i++) k_slew[no[i]] = 0;   /* tuning steps stay steps */
}

/* continuous settings follow their target over ~3 ms (one-pole per 32-sample block) */
static int g_settled[3];                               /* the slew has reached its target (to 1e-4) */
static void slew(fm1anx_engine_t *e, int set, float *v, float k, int same)
{
    float *sm = e->sm[set];
    if (!e->sm_on[set]) { for (int i = 0; i < SCN_USED; i++) sm[i] = v[i]; e->sm_on[set] = 1; g_settled[set] = 1; return; }
    if (same && g_settled[set]) { memcpy(v, sm, sizeof(float) * SCN_USED); return; }   /* nothing moves */
    float dmax = 0.f;
    for (int i = 0; i < SCN_USED; i++) { float d = fabsf(v[i] - sm[i]); if (k_slew[i] && d > dmax) dmax = d; }
    /* Treat each two-byte continuous target as one number. The low
     * byte can include a signed matrix offset. Preserve that carry. */
    for (unsigned j = 0; j < sizeof k_lsb2; j++) {
        int i = k_lsb2[j];
        float from = w2(sm, i - 1), to = w2(v, i - 1);
        if (fabsf(to - from) > dmax) dmax = fabsf(to - from);   /* a two-byte value still on its way: not settled */
        if (to == from) continue;
        float value = fabsf(to - from) < 0.0001f ? to : from + (to - from) * k;
        v[i] = value - v[i - 1] * 128.f;
    }
    for (int i = 0; i < SCN_USED; i++)
        if (k_slew[i]) {                               /* arrived: exactly (no endless subnormal approach) */
            float d = v[i] - sm[i];
            sm[i] = d > -1e-5f && d < 1e-5f ? v[i] : sm[i] + d * k; v[i] = sm[i];
        } else sm[i] = v[i];
    g_settled[set] = dmax < 1e-4f;
}

/* scene for a morph position, plus global offsets and overrides */
/* the scene the voices hear: morph, modulation, direct overrides, clipped. Only the sound part (below the matrix,
 * which perf decodes from the patch itself) */
/* the last inputs and result per set (global, layer 1, layer 2): most blocks repeat them, so the build is a compare */
static struct { const void *patch; uint8_t a[SCN_USED], b[SCN_USED]; float m; float md[SCN_USED]; int16_t ov[SCN_USED];
                float out[SCN_USED]; int valid; } g_bsc[3];
static int g_bsame[3];                                 /* this block's build repeated the last one (slew may rest) */

/* PEG Decay is signed: its sign picks the mode (negative: Depth is the end pitch, AN1x manual p.55), its size the time.
 * A matrix or knob offset changes the time only: it keeps the side the voice's own value is on and stops at the
 * shortest time, rather than crossing 0 (no decay at all) into the reverse mode. Without that, DX E.Piano's key ->
 * PEG Decay turned every note under F#2 into a reversed PEG: its PEG-driven FM rose and held, a harsh tone instead
 * of the bell attack. */
static inline float peg_decay_offset(float base, float v)
{
    if (base == 64.f) return v;
    float side = base > 64.f ? 1.f : -1.f, mag = (v - 64.f) * side;
    return 64.f + side * (mag < 1.f ? 1.f : mag);
}

static void build_scene(const fm1anx_engine_t *e, float m, int layer, int set, float *out)
{   /* set: 0 global, 1 / 2 the layers (the cache slot) */
    const uint8_t *a = e->patch->scene[0], *b = e->patch->scene[1];
    const float *md = layer >= 0 ? e->layer_mod[layer] : e->mod;
    const int16_t *ov = layer >= 0 ? e->layer_over[layer] : e->over;
    if (g_bsc[set].valid && g_bsc[set].patch == e->patch && g_bsc[set].m == m &&
        !memcmp(g_bsc[set].a, a, SCN_USED) && !memcmp(g_bsc[set].b, b, SCN_USED) &&
        !memcmp(g_bsc[set].md, md, sizeof(float) * SCN_USED) && !memcmp(g_bsc[set].ov, ov, sizeof(int16_t) * SCN_USED)) {
        memcpy(out, g_bsc[set].out, sizeof(float) * SCN_USED);
        g_bsame[set] = 1;
        return;
    }
    g_bsame[set] = 0;
    /* An override (a received CC, the seq's CC lane, a Dirct knob) replaces the scene's value. Free EG and matrix
     * offsets still move from there, as they do from the scene's own. */
    for (int i = 0; i < SCN_USED; i++) {
        float v = (ov[i] >= 0 ? (float)ov[i] : (float)a[i] + (float)(b[i] - a[i]) * m) + md[i];
        out[i] = v < 0.f ? 0.f : v > 127.f ? 127.f : v;
    }
    if (md[AN1X_S_PEG_DECAY] != 0.f) {
        int i = AN1X_S_PEG_DECAY;
        out[i] = peg_decay_offset(ov[i] >= 0 ? (float)ov[i] : (float)a[i] + (float)(b[i] - a[i]) * m, out[i]);
    }
    const uint8_t *pick = m < 0.5f ? a : b;
    for (unsigned i = 0; i < sizeof k_switch; i++) {
        int s = k_switch[i];
        out[s] = ov[s] >= 0 ? (float)ov[s] : pick[s];       /* a list value: no offsets */
    }
    for (unsigned k = 0; k < sizeof k_lsb2; k++) {           /* low bytes of 2-byte values may carry over */
        int i = k_lsb2[k];
        float v = (ov[i] >= 0 ? (float)ov[i] : a[i] + (b[i] - a[i]) * m) + md[i];
        out[i] = clampf(v, -512.f, 512.f);
    }
    g_bsc[set].patch = e->patch; g_bsc[set].m = m; g_bsc[set].valid = 1;
    memcpy(g_bsc[set].a, a, SCN_USED); memcpy(g_bsc[set].b, b, SCN_USED);
    memcpy(g_bsc[set].md, md, sizeof(float) * SCN_USED); memcpy(g_bsc[set].ov, ov, sizeof(int16_t) * SCN_USED);
    memcpy(g_bsc[set].out, out, sizeof(float) * SCN_USED);
}

static inline float am_gain(float depth, float lfo)
{
    return 1.f - 0.5f * (fabsf(depth) - depth * lfo);
}

static inline float mod_src(int src, float peg, float feg, float l1, float l2, float l2p, float l2f)
{
    switch (src) { case 1: return peg; case 2: return feg; case 3: return l1; case 4: return l2;
                   case 5: return l2p; case 6: return l2f; default: return 0.f; }
}

/* the per-sample part of a voice (in RAM on the device: FM1ANX_HOT) */
/* Saturation in the external VCA loop reduces the incremental gain of
 * the resonant ladder. Preserve the existing linear/low-resonance response.
 * Provisional curve: calibration found resonance suppression at res +102,
 * feedback 105; exact drive dependence has not been measured. */
static inline __attribute__((always_inline)) float vcf_feedback_tick(fm1anx_vcf_t *f, float mix, const vcf_coef_t *c, int type, float fb_drive)
{
    vcf_coef_t driven = *c;
    if (type <= 1 && fb_drive > 0.f && driven.k > 2.8f) {
        float damp = fb_drive * clampf((fabsf(mix) - 2.f) * (1.f / 3.f), 0.f, 1.f);
        driven.k -= (driven.k - 2.8f) * damp;
    }
    return vcf_tick(f, mix * 0.8f, &driven, type);
}

typedef struct {
    pair_p_t pp; int noisy, ringy;
    float lv1, lv2, fbk, ring, noise, hpf_g, fb_drive; vcf_coef_t vc; int vcf_type;
    float vca_gain, volume, gl, gr, a0, da, mk, mc;
    int exact; eg_coef_t aeg;   /* sample-rate target crossing on fast segments */
} vloop_t;
FM1ANX_HOT static void voice_loop(fm1anx_voice_t *v, const vloop_t *L, float *outl, float *outr, int n)
{
    float a = L->a0, da = L->da;
    fm1anx_env_t env = v->aeg;
    const int hold = L->fbk > 0.f;
    float fe_in = v->fe_in, fe_mix = v->fe_mix, fbc = v->fbc, dfbc = 0.f;
    if (hold) {                                         /* this block ramps to the trim the last one measured */
        float t = fe_mix > 1e-12f ? sqrtf(fe_in / fe_mix) : 1.f;
        t = t > 1.f ? 1.f : t < 0.06f ? 0.06f : t;
        dfbc = (t - fbc) / (float)n;
    } else fbc = 1.f;
    for (int i = 0; i < n; i++) {
        float s1, s2;
        osc_pair(&L->pp, &v->o1, &v->o2, &v->subph, &s1, &s2);

        /* mixer + VCA feedback */
        /* saturating mixer accumulator: headroom ~14x the rms of one full saw (AN1x: saw -29 dB rms, ceiling
         * -6 dB peak); strong VCA feedback drives it into hard symmetric clipping, noise 127 sits ~13 dB over
         * a saw (near-Gaussian, peaks reach the ceiling) */
        /* ring mod on unipolar oscillator signals ((s1+1)(s2+1) - 1): the AN1x recording keeps both
         * fundamentals as loud as the difference tone; level -2.9 dB vs one saw */
        float om = s1 * L->lv1 + s2 * L->lv2;
        if (L->ringy) om += (s1 * s2 + s1 + s2) * 0.47f * L->ring;
        /* the 4-point polyBLEP rounds the top (sinc^4): a 3-tap lift brings it back to the 2-point's brightness
         * (within 0.5 dB to 16 kHz) without its aliasing */
        float mix = 1.298f * v->cz1 - 0.149f * (om + v->cz2) + v->fb * L->fbk;
        v->cz2 = v->cz1; v->cz1 = om;
        if (L->noisy) mix += (white2(&v->noise) + white2(&v->noise)) * L->noise;   /* sum of 4 uniforms */
        if (hold) { float dry = mix - v->fb * L->fbk; fe_in += (dry * dry - fe_in) * 0.0011f; }

        /* DC cut (~10 Hz): ring mod of correlated VCOs and sync/FM produce DC; then the saturation */
        { float y0 = mix - v->dc_x + 0.9987f * v->dc_y; v->dc_x = mix; v->dc_y = y0; mix = fm1anx_dsp_knee(y0, L->mk, L->mc); }
        if (hold) fe_mix += (mix * mix - fe_mix) * 0.0011f;

        /* HPF (one-pole) */
        if (L->hpf_g > 0.f) { v->hpf += (mix - v->hpf) * L->hpf_g; mix -= v->hpf; }

        float y = vcf_feedback_tick(&v->vcf, mix, &L->vc, L->vcf_type, L->fb_drive);

        if (L->exact) a = eg_tick(&env, &L->aeg);
        else a += da;

        /* Return the modulated VCA to the mixer next sample, before level trim and pan. */
        v->fb = y * a * L->vca_gain;
        float o = v->fb * L->volume;
        if (hold) { fbc += dfbc; o *= fbc; }
        outl[i] += o * L->gl; outr[i] += o * L->gr;
    }
    v->fe_in = fe_in; v->fe_mix = fe_mix; v->fbc = fbc;
    if (L->exact) v->aeg = env;
}

typedef fm1anx_lfo_values_t lfo_values_t;
typedef struct { float sr, isr, glide_k, tune_ratio; lfo_values_t mod[3]; } rctx_t;

static lfo_values_t advance_lfo(fm1anx_engine_t *e, int idx, const block_p_t *b, int n)
{
    uint32_t old = e->lfo[idx].p1;
    if (!e->lfo[idx].valid || e->frame % FM1ANX_BLOCK == 0) {
        uint32_t a = old, d = e->lfo[idx].p2;
        const float unit = 1.f / 16777216.f;
        lfo_values_t v;
        v.l1 = lfo1_shape(b->lfo1_wave, (a >> 8) * unit, e->lfo[idx].hold, e->lfo[idx].smooth);
        v.l2 = 1.f - 4.f * fabsf((d >> 8) * unit - 0.5f);
        v.l2p = 1.f - 4.f * fabsf(((d + 0x40000000u) >> 8) * unit - 0.5f);
        v.l2f = 1.f - 4.f * fabsf(((d << 2) >> 8) * unit - 0.5f);
        e->lfo[idx].sample = v;
        e->lfo[idx].valid = 1;
    }
    uint32_t a = old + b->inc_lfo1 * (uint32_t)n;
    uint32_t d = e->lfo[idx].p2 + b->inc_lfo2 * (uint32_t)n;
    e->lfo[idx].p1 = a;
    e->lfo[idx].p2 = d;
    if (a < old && b->lfo1_wave >= 17) e->lfo[idx].hold = rnd_bip(&e->rng);
    if (b->lfo1_wave >= 19) {
        float step = (float)b->inc_lfo1 * (4.f / 4294967296.f);
        e->lfo[idx].smooth += (e->lfo[idx].hold - e->lfo[idx].smooth) * (1.f - pow_n(1.f - step, n));
    }
    return e->lfo[idx].sample;
}
static block_p_t g_bset[3];
static uint32_t g_vmver;                         /* bumped when the per-voice routes change */
static fm1anx_vmod_t g_vmlast[32]; static int g_nvmlast = -1;
static block_p_t g_vb[FM1ANX_MAX_VOICES];        /* per voice (matrix key / velocity / random) */
static float g_scn[3][AN1X_SCENE_SIZE];
static unsigned g_bvalid;
static float g_bconfig;

/* The scenes above contain the actual smoothed, modulated values, not the raw patch bytes.
 * Reuse the derived coefficients only when those values and the sample rate are unchanged.
 * No extra per-voice storage; the same scene buffers already serve the layer/matrix paths. */
static void shared_config(float sr)
{
    if (g_bconfig != sr) g_bvalid = 0;
    g_bconfig = sr;
}

static uint32_t g_bver[3];                       /* bumped whenever a set's coefficients change */
static void derive_shared(int idx, const float *scene, float sr)
{
    unsigned m = G_ALL;
    groups_init();
    if (g_bvalid & (1u << idx)) {
        if (!memcmp(scene, g_scn[idx], sizeof(float) * SCN_USED)) return;   /* the usual block: nothing moved */
        m = 0;
        for (int i = 0; i < SCN_USED; i++) if (scene[i] != g_scn[idx][i]) m |= g_grp[i];
        if (!m) { for (int i = 0; i < SCN_USED; i++) g_scn[idx][i] = scene[i]; return; }   /* bytes no group reads */
    }
    derive_groups(&g_bset[idx], scene, sr, m);
    memcpy(g_scn[idx], scene, sizeof(float) * SCN_USED);
    g_bvalid |= 1u << idx;
    g_bver[idx]++;
}

/* the voices first, first + step, ... into outl/outr (added); live: this call sets the screen's live values */
static void render_voices(fm1anx_engine_t *e, const rctx_t *c, const uint8_t *list, int cnt, float *outl, float *outr, int n, int live)
{
    float sr = c->sr, isr = c->isr, glide_k = c->glide_k;
    uint32_t newest = live ? e->live_age : 0;
    for (int li = 0; li < cnt; li++) {
        fm1anx_voice_t *v = &e->voice[list[li]];
        if (v->aeg.stage == 0) continue;
        float vel = v->velocity * (1.f / 127.f);

        /* parameters for this voice: layer scene and per-voice matrix sources */
        const block_p_t *bp;
        int idx = v->layer < 0 ? 0 : 1 + v->layer;
        lfo_values_t mod = c->mod[idx];
        float l1 = mod.l1, l2 = mod.l2, l2p = mod.l2p, l2f = mod.l2f;
        if (e->nvmod > 0) {                            /* key / velocity / random in the matrix: the voice's own set, */
            int vi = (int)(v - e->voice);              /* derived every 128 samples at 44.1 kHz (~3 ms; fresh at the note's start) */
            /* the note's key, velocity and random value don't move: rework it only when its set or the routes did,
             * and then only the groups the routes reach, on top of the set's own coefficients */
            if (v->vb_age == 0 && (v->vb_ver != g_bver[idx] + g_vmver || v->vb_idx != idx)) {
                float sc[AN1X_SCENE_SIZE];
                memcpy(sc, g_scn[idx], sizeof(float) * SCN_USED);
                unsigned gm = 0;
                for (int k = 0; k < e->nvmod; k++) {
                    const fm1anx_vmod_t *m = &e->vmod[k];
                    if (idx && m->layer_mask && !(m->layer_mask & (1 << (idx - 1)))) continue;
                    float src = m->src == FM1ANX_VSRC_KEY ? ((float)v->note - 60.f) / 64.f
                              : m->src == FM1ANX_VSRC_VEL ? vel : v->rnd;
                    float was = sc[m->dest];
                    sc[m->dest] = clampf(was + src * m->amount, 0.f, 127.f);
                    if (m->dest == AN1X_S_PEG_DECAY) sc[m->dest] = peg_decay_offset(was, sc[m->dest]);
                    if (m->dest < SCN_USED) gm |= g_grp[m->dest];
                }
                g_vb[vi] = g_bset[idx];
                derive_groups(&g_vb[vi], sc, sr, gm);
                v->vb_ver = g_bver[idx] + g_vmver; v->vb_idx = (int8_t)idx;
                v->vb_age = (uint8_t)(128.f * sr / 44100.f + 0.5f);
            } else if (v->vb_age == 0) v->vb_age = (uint8_t)(128.f * sr / 44100.f + 0.5f);
            v->vb_age = v->vb_age > n ? (uint8_t)(v->vb_age - n) : 0;
            bp = &g_vb[vi];
        } else {
            bp = &g_bset[idx];
        }

        /* pitch: portamento (log domain), layer detune, bend/tune */
        if (glide_k >= 1.f || v->glide_freq <= 0.f) v->glide_freq = v->freq;
        else if (v->glide_freq != v->freq) {
            float start = log2f(v->glide_freq);
            v->glide_freq = exp2f(start + (log2f(v->freq) - start) * glide_k);
        }
        /* Shared pitch control once per block. Unison detunes only VCO1
         * (including its sync master/slave), never the VCO2 FM source. */
        float base = v->glide_freq * c->tune_ratio;
        /* Centre the filter and FM control value in this render interval.
         * Fast attacks used to wait one entire block before opening. */
        float f0 = v->feg.level;
        float fegl = 0.5f * (f0 + eg_block(&v->feg, &bp->feg, n));
        v->lfo_t += (float)n * isr;
        float l1v = l1 * (bp->lfo1_delay_s > 0.f ? clampf(v->lfo_t / bp->lfo1_delay_s, 0.f, 1.f) : 1.f);   /* LFO1 delay */
        /* AN1x manual p.55: negative Decay makes Depth the end pitch.
         * The PEG signal also drives sync, PWM and FM. */
        float peg = bp->peg_reverse ? 1.f - v->peg : v->peg;
        float pegs = bp->peg_depth * peg;
        float pm1 = semis(l1v * bp->v1.pmod), pm2 = semis(l1v * bp->v2.pmod);
        float f1n = base * v->vco1_ratio * bp->v1.pitch_mul * semis((bp->peg_target & 1) ? pegs : 0.f);
        float f2 = base * bp->v2.pitch_mul * pm2 * semis((bp->peg_target & 2) ? pegs : 0.f);
        float sync_mul = 1.f;
        if (bp->alg >= 1) sync_mul = semis(bp->sync_semis + bp->sync_depth * mod_src(bp->sync_src, peg, fegl, l1v, l2, l2p, l2f));
        int msw = bp->alg >= 1 ? bp->sync_modsw : 3;
        float f1 = f1n * ((msw & 2) ? pm1 : 1.f);                         /* slave (VCO1) */
        float fm_master = f1n * ((msw & 1) ? pm1 : 1.f);                  /* sync master runs at VCO1 pitch */
        float pw1 = clampf(bp->v1.pw + bp->v1.pwm_depth * mod_src(bp->v1.pwm_src, peg, fegl, l1v, l2, l2p, l2f), 0.002f, 0.998f);
        float pw2 = clampf(bp->v2.pw + bp->v2.pwm_depth * mod_src(bp->v2.pwm_src, peg, fegl, l1v, l2, l2p, l2f), 0.002f, 0.998f);
        /* FM: depth x source 1, modulator = source 2 */
        float fm_amt = bp->fm_depth * (bp->fm_src1 == 0 ? 1.f : mod_src(bp->fm_src1, peg, fegl, l1v, l2, l2p, l2f));
        float fm_slow = bp->fm_src2 >= 3 ? mod_src(bp->fm_src2 - 2, peg, fegl, l1v, l2, l2p, l2f) : 0.f;   /* PEG/FEG/LFO1/LFO2 */
        edge_t ed1 = edge_setup(&bp->v1, f1 * sync_mul, sr), ed2 = edge_setup(&bp->v2, f2, sr);
        float hpf_g = bp->hpf_g;

        /* filter cutoff for this block */
        float velf = 1.f + bp->feg_vel * (vel - 1.f) * (bp->feg_vel > 0 ? 1.f : -1.f);
        float oct = bp->cutoff_oct + bp->feg_oct * fegl * velf
                  + bp->keytrk * ((float)v->note - 60.f) / 12.f + bp->vcf_mod_oct * l1v;
        float fc = clampf(exp2f(oct), 8.f, fminf(FC_MAX, sr * 0.45f));   /* AN1x top: resonant peak at ~18 kHz */
        vcf_coef_t vc = vcf_coefs(fc, bp->res, sr, bp->vcf_type);
        if (live && v->age >= newest) {                       /* the screen's live values: the newest voice's */
            newest = v->age;
            e->live_age = v->age;
            e->live_cutoff = clampf(FM1ANX_CUT_PIVOT + (oct - 2.92599941f - FM1ANX_CUT_PIVOT * (10.5f / 127.f)) * (127.f / FM1ANX_CUT_RANGE), 0.f, 127.f);   /* cut_hz inverse */
            e->live_pw[0] = clampf(pw1 * 128.f, 0.f, 127.f);
            e->live_pw[1] = clampf(pw2 * 128.f, 0.f, 127.f);
            e->live_sync = clampf(64.f + (bp->alg >= 1 ? log2f(sync_mul) * 12.f : 0.f), 0.f, 127.f);
        }

        float level = h8_vca(bp->volume, bp->aeg_vel, v->velocity);
        if (idx) level *= e->part_gain[idx - 1];
        float vca_gain = am_gain(bp->vca_mod, l1v);
        float th = (clampf(v->pan * e->layer_pan + e->pan_s, -1.f, 1.f) + 1.f) * (PI_F * 0.25f);
        /* Slew level changes over about 5 ms, outside the feedback path. */
        if (v->stack_trim != v->stack_target)
            v->stack_trim += clampf(v->stack_target - v->stack_trim, -200.f * n * isr, 200.f * n * isr);
        float gl = cosf(th) * 1.41421356f, gr = sinf(th) * 1.41421356f;

        wave_desc_t w1 = wave_desc(bp->v1.wave, pw1), w2 = wave_desc(bp->v2.wave, pw2);
        int32_t inc1 = hz_inc(f1 * sync_mul, isr), inc2 = hz_inc(f2, isr), incm = hz_inc(fm_master, isr);
        float wide_sync = 0.f;
        if (bp->alg && f1 * sync_mul * isr > 0.45f) {
            float distance = f1 * sync_mul * isr * 4294967296.f;
            if (distance >= 2147483648.f) wide_sync = distance;
            else inc1 = (int32_t)distance;
        }
        float slave = wide_sync != 0.f ? wide_sync : (float)inc1;
        float fm_k = fm_amt * (bp->fm_src2 == 0 ? (float)inc2 : slave);   /* DX-style index: dev = I * f_mod */
        fm_k *= slave_fm_scale(bp->alg, bp->fm_src2, sync_mul);
        float sub_inc = slave * 0.5f;
        /* Leave synced, FM and phase-locked pairs on their original start.
         * Unsigned multiplication wraps exactly like the phase accumulators. */
        int drift = !bp->alg && bp->fm_depth == 0.f && inc1 != inc2 &&
                    fabsf(f1 - f2) < 0.1f * f1;
        if (v->o1.fresh && drift && v->last_inc1 && v->last_inc2) {
            v->o1.previous_phase = v->o1.phase = v->coast1;
            v->o2.previous_phase = v->o2.phase = v->coast2;
        }
        v->last_inc1 = drift ? (uint32_t)inc1 : 0;
        v->last_inc2 = drift ? (uint32_t)inc2 : 0;
        v->end_frame = e->frame + (uint32_t)n;
        if (ed1.sw > 0.f) ed1.sg *= wave_fund(&w1);      /* the sine end at this wave's own fundamental */
        if (ed2.sw > 0.f) ed2.sg *= wave_fund(&w2);
        if (v->o1.fresh) { v->o1.prev = v->o1.p2 = wave_value(&w1, v->o1.phase); v->o1.nxt = 0.f; v->o1.fresh = 0; }
        if (v->o2.fresh) { v->o2.prev = v->o2.p2 = wave_value(&w2, v->o2.phase); v->o2.nxt = 0.f; v->o2.fresh = 0; }
        /* The sine at Edge 0 is boosted on the audio path. Normalize the FM
         * tap by its nominal boosted fundamental, without changing its DC offset. */
        float fm_norm = 1.f;
        if (bp->fm_src2 <= 1 && fm_k != 0.f) {
            float peak = bp->fm_src2 == 0 ? ed2.sg : ed1.sg;
            fm_norm = fm_tap_norm(peak);
        }
        float inv1 = inc1 ? 1.f / fabsf((float)inc1) : 0.f, inv2 = inc2 ? 1.f / fabsf((float)inc2) : 0.f;

        pair_p_t pp = { w1, w2, ed1, ed2, inc1, inc2, incm, inv1, inv2, fm_k, fm_slow, sub_inc, fm_norm,
                        bp->fm_src2, 0, 0, 0, wide_sync };
        fm_route(&pp, bp->alg);

        /* VOP3-style approach to an aim with a separate crossing target.
         * Preserve measured times. Fast A/D/R segments advance per sample,
         * including decay on the sample immediately after the attack peak. */
        int stage = v->aeg.stage;
        int exact = (stage == 1 && (bp->aeg.ca > 0.002f || bp->aeg.cd > 0.002f)) ||
                    (stage == 2 && bp->aeg.cd > 0.002f) || (stage == 4 && bp->aeg.cr > 0.002f);
        float a = v->aeg.level, da = 0.f;
        if (v->kill) {
            da = -a / (float)n; exact = 0; v->aeg.level = 0.f; v->aeg.stage = 0;
            v->kill = 0; v->gate = 0; v->note = -1;
        } else if (!exact) da = (eg_block(&v->aeg, &bp->aeg, n) - a) / (float)n;
        v->peg *= eg_remaining(bp->peg_coef, n);
        if (v->peg < 1e-6f) v->peg = 0.f;   /* ended (under 0.0001 semitone at full depth): before it reaches the
                                             * subnormal range, where every use of it, ~30 float operations a voice a
                                             * block, takes the FPU's slow path */
        /* Provisional VCO1 bleed at the top two resonance settings.
         * Factory 095 has zero mixer levels. Use the actual oscillator,
         * never an impulse or free-running filter. Fade as other inputs rise. */
        float drive = bp->v1.level;
        if (bp->vcf_type <= 1 && bp->res > 100.f / 102.f) {
            float floor_gain = 0.05f * clampf((bp->res * 102.f - 100.f) * 0.5f, 0.f, 1.f);
            drive = fmaxf(drive, floor_gain - bp->v2.level - bp->ring - bp->noise - bp->feedback);
        }
        vloop_t L = { pp, bp->noise > 0.f, bp->ring > 0.f, drive, bp->v2.level, bp->feedback, bp->ring, bp->noise,
                      hpf_g, clampf((bp->feedback - 0.6f) * 2.5f, 0.f, 1.f), vc, bp->vcf_type, vca_gain, level * v->stack_trim, gl, gr, a, da, MIX_K, MIX_C, exact, bp->aeg };
        FM1ANX_FAR(voice_loop)(v, &L, outl, outr, n);
        if (v->aeg.stage == 0) { v->note = -1; v->gate = 0; }
        /* denormal guard (see fm1anx_fx.c) */
        float *st[] = { &v->o1.lp, &v->o2.lp, &v->o1.lp2, &v->o2.lp2, &v->hpf, &v->fb, &v->dc_x, &v->dc_y, &v->vcf.low, &v->vcf.band,
                        &v->vcf.y[0], &v->vcf.y[1], &v->vcf.y[2], &v->vcf.y[3] };
        for (unsigned k = 0; k < sizeof st / sizeof st[0]; k++) if (fabsf(*st[k]) < 1e-15f) *st[k] = 0.f;
    }
}

/* One in-flight task, as for the shared scene cache. The delayed FX
 * input is immutable until join. No worker spins waiting for a scene. */
static fm1anx_engine_t *job_e;
static rctx_t job_c;
static uint8_t job_list[FM1ANX_MAX_VOICES];
static int job_n, job_cnt;
static float job_l[FM1ANX_BLOCK], job_r[FM1ANX_BLOCK];

static void bus_pack(float *l, float *r, float gain, int n)
{
    for (int i = 0; i < n; ++i) {
        l[i] = fm1anx_bus24(l[i] * gain);
        r[i] = fm1anx_bus24(r[i] * gain);
    }
}

static void fx_job(uint32_t arg)
{
    (void)arg;
    job_e->post(job_e->post_ctx);
}

static void voice_job(uint32_t with_fx)
{
    memset(job_l, 0, sizeof(float) * (size_t)job_n);
    memset(job_r, 0, sizeof(float) * (size_t)job_n);
    render_voices(job_e, &job_c, job_list, job_cnt, job_l, job_r, job_n, 0);
    bus_pack(job_l, job_r, job_e->out_gain * 3.f * job_e->vol, job_n);
    if (with_fx) fx_job(0);
}

void fm1anx_set_worker(fm1anx_engine_t *e, int (*run)(void (*fn)(uint32_t), uint32_t arg), int (*wait)(void))
{
    e->run2 = run; e->wait2 = wait;
}
void fm1anx_set_post(fm1anx_engine_t *e, void (*post)(void *ctx), void *ctx) { e->post = post; e->post_ctx = ctx; }

static void render_block(fm1anx_engine_t *e, float *outl, float *outr, int n)
{
    memset(outl, 0, sizeof(float) * (size_t)n);
    memset(outr, 0, sizeof(float) * (size_t)n);
    if (!e->patch) return;
    float sr = e->sr, isr = e->inv_sr;

    /* For short gate fragments fold FX into the bank task to avoid
     * paying a second handoff. At full spans overlap FX with controls. */
    job_e = e;
    int worker = e->run2 && e->wait2;
    int early = worker && e->post && n >= FM1ANX_BLOCK / 2;
    int pending = early && e->run2(fx_job, 0);

    /* shared parameter sets: global morph, scene 1, scene 2 (dual / split layers) */
    block_p_t *bset = g_bset; float (*scn)[AN1X_SCENE_SIZE] = g_scn;
    slew_init();
    shared_config(sr);
    build_scene(e, e->morph, -1, 0, e->s.v);
    /* Keep the original 32-sample response even across short gate slices. */
    float smoothing = n == 32 && sr == 44100.f ? 0.3f : 1.f - exp2f(-709.137f * n * isr);
    slew(e, 0, e->s.v, smoothing, g_bsame[0]);
    derive_shared(0, e->s.v, sr);
    if (e->nvmod != g_nvmlast || (e->nvmod > 0 && memcmp(g_vmlast, e->vmod, sizeof(fm1anx_vmod_t) * (size_t)e->nvmod))) {
        g_nvmlast = e->nvmod; if (e->nvmod > 0) memcpy(g_vmlast, e->vmod, sizeof(fm1anx_vmod_t) * (size_t)e->nvmod);
        g_vmver++;                                   /* the routes moved: each voice reworks its own set */
    }
    e->pan_s += (e->pan - e->pan_s) * smoothing;
    const block_p_t *bg = &bset[0];

    e->porta_s = bg->port_s;
    float glide_k = e->porta_on && e->porta_s > 0.f ? 1.f - expf(-(float)n / (e->porta_s * sr)) : 1.f;


    /* the layer scenes a sounding voice needs, slewed and derived once a block (before a second core reads them) */
    int need[3] = { 0, e->layered_mod, e->layered_mod };
    uint8_t list[FM1ANX_MAX_VOICES]; int cnt = 0;
    for (int vi = 0; vi < e->nvoices; vi++) {
        if (!e->voice[vi].aeg.stage) continue;
        list[cnt++] = (uint8_t)vi;
        if (e->voice[vi].layer >= 0) need[1 + e->voice[vi].layer] = 1;
    }
    for (int idx = 1; idx < 3; idx++)
        if (need[idx]) {
            if (!e->layered_mod && e->morph == (float)(idx - 1)) {            /* the morph sits on this scene: the global set is it */
                if (!(g_bvalid & (1u << idx)) || memcmp(scn[idx], e->s.v, sizeof(float) * SCN_USED)) g_bver[idx]++;   /* the voices' own sets follow */
                memcpy(scn[idx], e->s.v, sizeof(float) * SCN_USED); bset[idx] = bset[0]; e->sm_on[idx] = 0;
                g_bvalid |= 1u << idx;
            } else {
                float scene[SCN_USED];
                build_scene(e, (float)(idx - 1), e->layered_mod ? idx - 1 : -1, idx, scene);
                slew(e, idx, scene, smoothing, g_bsame[idx]);
                derive_shared(idx, scene, sr);
            }
        }

    rctx_t c = {0};
    c.sr = sr; c.isr = isr; c.glide_k = glide_k;
    c.tune_ratio = e->tune_semis == 0.f ? 1.f : semis(e->tune_semis);
    for (int idx = 0; idx < 3; idx++)
        if (!idx || need[idx]) c.mod[idx] = advance_lfo(e, idx, &bset[idx], n);
    /* The second core runs the effects as well as its voices: give it that much fewer, so both finish together
     * (the first core's control work is about half a voice). The same split on one core, so both add up in the
     * same order (bit-identical: tests/test_cores.c). (2.5.24 tried rendering voices on the first core while the
     * effects run and then halving the rest: lighter on the host, but seq/arp voices lost time on the FM-1.) */
    int n1 = (cnt + 1) / 2;
    if (e->post && cnt > 1) {
        n1 = (int)(((float)cnt + e->fx_load - CTRL_LOAD) * 0.5f + 0.5f);
        if (n1 < 0) n1 = 0;
        if (n1 > cnt) n1 = cnt;
    }
    e->live_age = 0;
    /* Use the odd voice during FX. Preserve both bank boundaries and
     * addition order, including when a job was refused or cancelled. */
    int lead = pending && (cnt & 1);
    if (lead) render_voices(e, &c, list, 1, outl, outr, n, 1);
    if (early && (!pending || e->wait2() != 0)) {
        e->worker_fallback = 1;
        worker = 0;
        fx_job(0);
    }
    int late = e->post && !early;
    job_cnt = cnt - n1;
    float g = e->out_gain * 3.f * e->vol;
    if (job_cnt) {
        job_c = c; job_n = n;
        memcpy(job_list, list + n1, (size_t)job_cnt);
        int taken = worker && e->run2(voice_job, (uint32_t)late);
        render_voices(e, &c, list + lead, n1 - lead, outl, outr, n, 1);
        bus_pack(outl, outr, g, n);
        if (!taken || e->wait2() != 0) {
            if (worker) e->worker_fallback = 1;
            voice_job((uint32_t)late);
        }
    } else {
        int taken = late && worker && e->run2(fx_job, 0);
        if (n1 > lead) render_voices(e, &c, list + lead, n1 - lead, outl, outr, n, 1);   /* the lead voice is done */
        bus_pack(outl, outr, g, n);
        if (late && (!taken || e->wait2() != 0)) {
            if (worker) e->worker_fallback = 1;
            fx_job(0);
        }
    }
    e->frame += (uint32_t)n;
    for (int i = 0; i < n; i++) {
        float l = outl[i], r = outr[i];
        if (job_cnt) { l += job_l[i]; r += job_r[i]; }
        outl[i] = fm1anx_dsp_knee(l, 0.6f, 1.f) * (1.f / 1.1f);
        outr[i] = fm1anx_dsp_knee(r, 0.6f, 1.f) * (1.f / 1.1f);
    }
}

void fm1anx_render_stereo(fm1anx_engine_t *e, float *outl, float *outr, int n)
{
    while (n > 0) {
        int m = fm1anx_control_span(e->frame, n);
        render_block(e, outl, outr, m);
        outl += m; outr += m; n -= m;
    }
}

void fm1anx_render(fm1anx_engine_t *e, float *out, int n)
{
    float r[FM1ANX_BLOCK];
    while (n > 0) {
        int m = fm1anx_control_span(e->frame, n);
        render_block(e, out, r, m);
        for (int i = 0; i < m; i++) out[i] = 0.5f * (out[i] + r[i]);
        out += m; n -= m;
    }
}

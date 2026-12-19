/* fm1anx_fx.c - AN1x / XG-era effect chain in 1997 Yamaha effect-DSP style.
 * Variation (insertion, 17 types) -> 3-band EQ -> Delay (9 types) + Reverb (12 types).
 * Delay memory is 16-bit and saturates, like the DRAM of those effect DSPs.
 * Reverb: Dattorro tank (JAES 1997, "Effect Design Part 1"), sized per type,
 * with early-reflection taps for halls, rooms and stages.
 * See docs/FX.md for which AN1x parameters are decoded and which are estimates.
 * plieuwski
 */
#include <math.h>
#include <string.h>
#include "fm1anx_fx.h"

#define PI_F 3.14159265f

static inline float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
static inline float soft(float x) { x = clampf(x, -3.f, 3.f); return x * (27.f + x * x) / (27.f + 9.f * x * x); }

/* --- 16-bit delay lines ------------------------------------------------------ */
static void ln_init(fx_line_t *l, int16_t *mem, uint32_t len) { l->buf = mem; l->len = len < 2 ? 2 : len; l->w = 0; }
static inline void ln_write(fx_line_t *l, float x)
{
    float v = x * 32767.f;
    v = v > 32767.f ? 32767.f : v < -32768.f ? -32768.f : v;      /* saturating 16-bit store */
    l->buf[l->w] = (int16_t)lrintf(v);
    if (++l->w >= l->len) l->w = 0;
}
static inline float ln_read(const fx_line_t *l, uint32_t d)          /* d = 1: newest sample */
{
    if (d >= l->len) d = l->len - 1;
    if (d < 1) d = 1;
    uint32_t i = l->w >= d ? l->w - d : l->w + l->len - d;
    return l->buf[i] * (1.f / 32768.f);
}
static inline float ln_readf(const fx_line_t *l, float d)           /* linear interpolation */
{
    if (d < 1.f) d = 1.f;
    uint32_t i = (uint32_t)d; float f = d - (float)i;
    return ln_read(l, i) * (1.f - f) + ln_read(l, i + 1) * f;
}

/* --- biquads (EQ, cab) ----------------------------------------------------------- */
static void bq_set(fx_biquad_t *b, int type, float f, float gain_db, float q, float sr)
{
    float A = powf(10.f, gain_db / 40.f), w = 2.f * PI_F * clampf(f, 20.f, sr * 0.45f) / sr;
    float cw = cosf(w), sw = sinf(w), al = sw / (2.f * q), b0, b1, b2, a0, a1, a2;
    if (type == 0) {                       /* low shelf */
        float s2 = 2.f * sqrtf(A) * al;
        b0 = A * ((A + 1) - (A - 1) * cw + s2); b1 = 2 * A * ((A - 1) - (A + 1) * cw); b2 = A * ((A + 1) - (A - 1) * cw - s2);
        a0 = (A + 1) + (A - 1) * cw + s2; a1 = -2 * ((A - 1) + (A + 1) * cw); a2 = (A + 1) + (A - 1) * cw - s2;
    } else if (type == 1) {                /* peak */
        b0 = 1 + al * A; b1 = -2 * cw; b2 = 1 - al * A; a0 = 1 + al / A; a1 = -2 * cw; a2 = 1 - al / A;
    } else {                               /* high shelf */
        float s2 = 2.f * sqrtf(A) * al;
        b0 = A * ((A + 1) + (A - 1) * cw + s2); b1 = -2 * A * ((A - 1) + (A + 1) * cw); b2 = A * ((A + 1) + (A - 1) * cw - s2);
        a0 = (A + 1) - (A - 1) * cw + s2; a1 = 2 * ((A - 1) - (A + 1) * cw); a2 = (A + 1) - (A - 1) * cw - s2;
    }
    b->b0 = b0 / a0; b->b1 = b1 / a0; b->b2 = b2 / a0; b->a1 = a1 / a0; b->a2 = a2 / a0;
}
static inline float bq_run(fx_biquad_t *b, float x)
{
    float y = b->b0 * x + b->z1;
    b->z1 = b->b1 * x - b->a1 * y + b->z2;
    b->z2 = b->b2 * x - b->a2 * y;
    return y;
}

/* XG-style tables (approximations of the published curves) */
static float xg_lfo_hz(int idx) { idx = idx < 0 ? 0 : idx > 127 ? 127 : idx; return 0.04f * idx * (1.f + idx / 40.f) + 0.03f; }
static float xg_freq(int idx)   { return 20.f * powf(10.f, (float)idx / 20.f); }             /* EQ / HPF / LPF index */
static float xg_revtime(int idx){ return 0.3f * powf(100.f, clampf((float)idx, 0.f, 69.f) / 69.f); }

/* --- reverb types: size, ER level, damping bias, predelay add (ms), bandwidth ---- */
typedef struct { float size, er, damp, pre, bw; } rev_type_t;
static const rev_type_t k_rev[FX_REV_COUNT] = {
    {1.00f, 0.25f, 0.30f, 15.f, 0.70f},   /* Hall 1 */
    {0.90f, 0.20f, 0.20f, 12.f, 0.80f},   /* Hall 2 */
    {1.20f, 0.30f, 0.35f, 20.f, 0.65f},   /* Hall 3 */
    {0.50f, 0.35f, 0.30f,  6.f, 0.70f},   /* Room 1 */
    {0.40f, 0.40f, 0.25f,  4.f, 0.75f},   /* Room 2 */
    {0.80f, 0.35f, 0.25f, 10.f, 0.75f},   /* Stage 1 */
    {0.70f, 0.40f, 0.20f,  8.f, 0.80f},   /* Stage 2 */
    {0.65f, 0.00f, 0.10f,  0.f, 0.90f},   /* Plate */
    {0.45f, 0.45f, 0.15f,  5.f, 0.85f},   /* White Room */
    {1.30f, 0.10f, 0.45f, 35.f, 0.55f},   /* Tunnel */
    {1.30f, 0.20f, 0.40f, 70.f, 0.60f},   /* Canyon */
    {0.35f, 0.30f, 0.55f,  3.f, 0.50f},   /* Basement */
};

/* Dattorro lengths at 29761 Hz: predelay, 4 input diffusers, tank A (ap, d, ap, d), tank B */
enum { R_PRE, R_IN1, R_IN2, R_IN3, R_IN4, R_APA, R_DA1, R_APA2, R_DA2, R_APB, R_DB1, R_APB2, R_DB2, R_COUNT };
static const float k_dat[R_COUNT] = { 0, 142, 107, 379, 277, 672 + 40, 4453, 1800, 3720, 908 + 40, 4217, 2656, 3163 };

static void rev_build(fm1anx_fx_t *fx)
{
    const rev_type_t *t = &k_rev[fx->s.rev_type];
    float r = fx->sr / 29761.f;
    float total = 0.f; for (int i = 1; i < R_COUNT; i++) total += k_dat[i];
    float pre_len = 0.2f * fx->sr;                                   /* predelay + ER span */
    float size = t->size;
    float maxsize = ((float)FM1ANX_FX_REV_LEN - pre_len - 64.f) / (total * r);
    if (size > maxsize) size = maxsize;
    fx->rev_size = size;
    uint32_t off = 0;
    ln_init(&fx->rl[R_PRE], fx->rev_mem, (uint32_t)pre_len); off += (uint32_t)pre_len;
    for (int i = 1; i < R_COUNT; i++) {
        uint32_t len = (uint32_t)(k_dat[i] * r * size) + 2;
        ln_init(&fx->rl[i], fx->rev_mem + off, len); off += len;
    }
    memset(fx->rev_mem, 0, sizeof fx->rev_mem);
    fx->rev_built_type = fx->s.rev_type; fx->rev_built_sr = fx->sr;
}

/* Schroeder allpass on a 16-bit line: v = x + g*d, y = d - g*v */
static inline float ap_run(fx_line_t *l, float x, float g, float d_samples)
{
    float d = d_samples > 0.f ? ln_readf(l, d_samples) : ln_read(l, l->len - 1);
    float v = x + g * d;
    ln_write(l, v);
    return d - g * v;
}

static void rev_process(fm1anx_fx_t *fx, float in, float *ol, float *or_, float u)
{
    const rev_type_t *t = &k_rev[fx->s.rev_type];
    float sr = fx->sr, r = sr / 29761.f * fx->rev_size;
    /* predelay line also feeds the early reflections */
    ln_write(&fx->rl[R_PRE], in);
    float pre = clampf((fx->s.rev_predelay_ms + t->pre) * 0.001f * sr, 1.f, (float)fx->rl[R_PRE].len - 2.f);
    float x = ln_readf(&fx->rl[R_PRE], pre);
    fx->rev_bw += (x - fx->rev_bw) * t->bw;                          /* input bandwidth */
    x = fx->rev_bw;
    float gi = fx->rev_diff_in;
    x = ap_run(&fx->rl[R_IN1], x, gi, 0); x = ap_run(&fx->rl[R_IN2], x, gi, 0);
    x = ap_run(&fx->rl[R_IN3], x, gi * 0.83f, 0); x = ap_run(&fx->rl[R_IN4], x, gi * 0.83f, 0);

    float mod = 16.f * r / 1.6f * (fx->bl_rev[0] + (fx->bl_rev[1] - fx->bl_rev[0]) * u);
    float dec = fx->rev_decay, gt = fx->rev_diff_tank, dk = fx->rev_damp_k;

    float a = x + dec * fx->rev_tank_fb[1];
    a = ap_run(&fx->rl[R_APA], a, -gt, (float)fx->rl[R_APA].len - 22.f - mod);
    ln_write(&fx->rl[R_DA1], a); a = ln_read(&fx->rl[R_DA1], fx->rl[R_DA1].len - 1);
    fx->rev_damp_st[0] += (a - fx->rev_damp_st[0]) * (1.f - dk); a = fx->rev_damp_st[0] * dec;
    a = ap_run(&fx->rl[R_APA2], a, 0.5f, 0);
    ln_write(&fx->rl[R_DA2], a);
    float fa = ln_read(&fx->rl[R_DA2], fx->rl[R_DA2].len - 1);

    float b = x + dec * fx->rev_tank_fb[0];
    b = ap_run(&fx->rl[R_APB], b, -gt, (float)fx->rl[R_APB].len - 22.f + mod);
    ln_write(&fx->rl[R_DB1], b); b = ln_read(&fx->rl[R_DB1], fx->rl[R_DB1].len - 1);
    fx->rev_damp_st[1] += (b - fx->rev_damp_st[1]) * (1.f - dk); b = fx->rev_damp_st[1] * dec;
    b = ap_run(&fx->rl[R_APB2], b, 0.5f, 0);
    ln_write(&fx->rl[R_DB2], b);
    float fb = ln_read(&fx->rl[R_DB2], fx->rl[R_DB2].len - 1);
    fx->rev_tank_fb[0] = fa; fx->rev_tank_fb[1] = fb;

#define TAP(line, n) ln_read(&fx->rl[line], (uint32_t)((n) * r) + 1)
    float L = TAP(R_DB1, 266) + TAP(R_DB1, 2974) - TAP(R_APB2, 1913) + TAP(R_DB2, 1996)
            - TAP(R_DA1, 1990) - TAP(R_APA2, 187) - TAP(R_DA2, 1066);
    float R = TAP(R_DA1, 353) + TAP(R_DA1, 3627) - TAP(R_APA2, 1228) + TAP(R_DA2, 2673)
            - TAP(R_DB1, 2111) - TAP(R_APB2, 335) - TAP(R_DB2, 121);
#undef TAP
    /* early reflections from the predelay line (halls, rooms, stages) */
    float el = 0.f, er = 0.f;
    if (fx->rev_er_gain > 0.f) {
        static const float ms[8] = { 7.f, 11.f, 17.f, 23.f, 31.f, 41.f, 53.f, 67.f };
        static const float g[8]  = { 0.9f, -0.8f, 0.7f, -0.6f, 0.5f, -0.45f, 0.4f, -0.35f };
        for (int i = 0; i < 8; i++) {
            float d = pre + ms[i] * fx->rev_size * 0.001f * sr;
            float v = ln_readf(&fx->rl[R_PRE], clampf(d, 1.f, (float)fx->rl[R_PRE].len - 2.f)) * g[i];
            if (i & 1) er += v; else el += v;
        }
        el *= fx->rev_er_gain; er *= fx->rev_er_gain;
    }
    float tank = 1.f - 0.5f * fx->rev_er_gain;
    L = L * 0.6f * tank + el; R = R * 0.6f * tank + er;
    /* reverb HPF / LPF */
    float hg = fx->k_rev_hg, lg = fx->k_rev_lg;
    fx->rev_hp[0] += (L - fx->rev_hp[0]) * hg; L -= fx->rev_hp[0];
    fx->rev_hp[1] += (R - fx->rev_hp[1]) * hg; R -= fx->rev_hp[1];
    fx->rev_lp[0] += (L - fx->rev_lp[0]) * lg; fx->rev_lp[1] += (R - fx->rev_lp[1]) * lg;
    *ol = fx->rev_lp[0]; *or_ = fx->rev_lp[1];
}

/* --- delay ------------------------------------------------------------------------ */
static inline float msamp(const fm1anx_fx_t *fx, float ms)
{
    return clampf(ms * 0.001f * fx->sr, 1.f, (float)FM1ANX_FX_DLY_LEN - 2.f);
}

static void dly_process(fm1anx_fx_t *fx, float il, float ir, float *ol, float *or_)
{
    fm1anx_fx_settings_t *s = &fx->s;
    fx_line_t *L = &fx->dly_l, *R = &fx->dly_r;
    float dk = s->dly_damp, fb = s->dly_fb, fb2 = s->dly_fb2;
#define DAMP(i, v) (fx->dly_lp[i] += ((v) - fx->dly_lp[i]) * (1.f - dk), fx->dly_lp[i])
    switch (s->dly_type) {
    case FX_DLY_LCR: {
        float t = ln_read(L, (uint32_t)msamp(fx, s->dly_ms[3]));
        ln_write(L, 0.5f * (il + ir) + fb * DAMP(0, t));
        float c = ln_read(L, (uint32_t)msamp(fx, s->dly_ms[2])) * s->dly_clevel;
        *ol = ln_read(L, (uint32_t)msamp(fx, s->dly_ms[0])) + c;
        *or_ = ln_read(L, (uint32_t)msamp(fx, s->dly_ms[1])) + c;
        break; }
    case FX_DLY_LR: case FX_DLY_ECHO: {
        int echo = s->dly_type == FX_DLY_ECHO;
        float tl = ln_read(L, (uint32_t)msamp(fx, echo ? s->dly_ms[0] : s->dly_ms[2]));
        float tr = ln_read(R, (uint32_t)msamp(fx, echo ? s->dly_ms[2] : s->dly_ms[3]));
        ln_write(L, il + fb * DAMP(0, tl)); ln_write(R, ir + (echo ? fb2 : fb) * DAMP(1, tr));
        *ol = ln_read(L, (uint32_t)msamp(fx, s->dly_ms[0]));
        *or_ = ln_read(R, (uint32_t)msamp(fx, echo ? s->dly_ms[2] : s->dly_ms[1]));
        break; }
    case FX_DLY_CROSS: {
        float tl = ln_read(L, (uint32_t)msamp(fx, s->dly_ms[0])), tr = ln_read(R, (uint32_t)msamp(fx, s->dly_ms[2]));
        ln_write(L, il + fb2 * DAMP(0, tr)); ln_write(R, ir + fb * DAMP(1, tl));
        *ol = tl; *or_ = tr;
        break; }
    case FX_DLY_TEMPO: {
        float t = ln_read(L, (uint32_t)msamp(fx, s->dly_ms[0]));
        ln_write(L, 0.5f * (il + ir) + fb * DAMP(0, t));
        *ol = t; *or_ = ln_read(L, (uint32_t)msamp(fx, s->dly_ms[0] * 0.75f));
        break; }
    default: {                                        /* ER1, ER2, gate, reverse gate: tap patterns */
        static const float er1[12] = { 3, 7, 11, 13, 19, 23, 29, 31, 37, 43, 47, 53 };
        static const float er2[12] = { 5, 9, 15, 21, 27, 33, 41, 49, 57, 65, 73, 81 };
        ln_write(L, 0.5f * (il + ir));
        const float *tp = s->dly_type == FX_DLY_ER1 ? er1 : er2;
        float span = s->dly_type >= FX_DLY_GATE ? 3.f : 1.f, l = 0, r = 0;
        for (int i = 0; i < 12; i++) {
            float g = s->dly_type == FX_DLY_REVERSE ? 0.2f + 0.07f * i : 1.f - 0.07f * i;
            float v = ln_read(L, (uint32_t)msamp(fx, tp[i] * span)) * g * 0.35f;
            if (i & 1) r += v; else l += v;
        }
        *ol = l; *or_ = r;
        break; }
    }
#undef DAMP
}

/* --- variation (insertion) ---------------------------------------------------------- */
static float dist_shape(float x, float drive, int type)
{
    x *= drive;
    if (type == FX_VAR_OVERDRIVE || type == FX_VAR_AMPSIM) return soft(x * 0.7f + 0.1f) - soft(0.1f);
    return clampf(x + 0.15f * x * x, -1.f, 1.f) * 0.9f;               /* harder, asymmetric */
}

static float dist_chain(fm1anx_fx_t *fx, float x, int type, int ch)
{
    fx->pre_hp += (x - fx->pre_hp) * fx->k_dist_hp; x -= fx->pre_hp;
    float y = dist_shape(x, 1.f + fx->s.var_drive * 40.f, type);
    float g = type == FX_VAR_AMPSIM ? fx->k_cab * 0.65f : fx->k_cab;
    fx->cab[ch] += (y - fx->cab[ch]) * g;
    return fx->cab[ch] * 0.5f;
}

static void rotary(fm1anx_fx_t *fx, float x, float *l, float *r, float u)
{
    fx->rot_xover += (x - fx->rot_xover) * fx->k_xover;
    float lo = fx->rot_xover, hi = x - lo;
    ln_write(&fx->var_l, hi);
    float sh = fx->bl_horn_s[0] + (fx->bl_horn_s[1] - fx->bl_horn_s[0]) * u;
    float ch = fx->bl_horn_c[0] + (fx->bl_horn_c[1] - fx->bl_horn_c[0]) * u;
    float sd = fx->bl_drum[0] + (fx->bl_drum[1] - fx->bl_drum[0]) * u;
    float dep = 0.5f + 0.5f * fx->s.var_depth;
    float base = 0.003f * fx->sr;
    float hl = ln_readf(&fx->var_l, base + 0.0012f * fx->sr * dep * sh);
    float hr = ln_readf(&fx->var_l, base - 0.0012f * fx->sr * dep * sh);
    *l = hl * (1.f + 0.4f * dep * ch) + lo * (1.f + 0.25f * dep * sd);
    *r = hr * (1.f - 0.4f * dep * ch) + lo * (1.f - 0.25f * dep * sd);
}

static void var_process(fm1anx_fx_t *fx, float x, float *ol, float *or_, float u)
{
    fm1anx_fx_settings_t *s = &fx->s;
    float sr = fx->sr, l = x, r = x;
    int t = s->var_type;
    float s0 = fx->bl_s0[0] + (fx->bl_s0[1] - fx->bl_s0[0]) * u;
    float c0 = fx->bl_c0[0] + (fx->bl_c0[1] - fx->bl_c0[0]) * u;
    switch (t) {
    case FX_VAR_CHORUS1: case FX_VAR_CHORUS2: case FX_VAR_FLANGER: {
        int fl = t == FX_VAR_FLANGER;
        float base = (s->var_delay_ms > 0.f ? s->var_delay_ms : (fl ? 1.5f : t == FX_VAR_CHORUS1 ? 7.f : 12.f)) * 0.001f * sr;
        float dep = s->var_depth * (fl ? 0.002f : 0.004f) * sr;
        float s1 = t == FX_VAR_CHORUS2 ? -s0 : c0;
        float tl = ln_readf(&fx->var_l, base + dep * (1.f + s0) * 0.5f);
        float tr = ln_readf(&fx->var_l, base + dep * (1.f + s1) * 0.5f);
        ln_write(&fx->var_l, x + s->var_fb * tl);
        l = tl; r = tr;
        break; }
    case FX_VAR_SYMPHONIC: {
        float base = (s->var_delay_ms > 0.f ? s->var_delay_ms : 10.f) * 0.001f * sr, dep = s->var_depth * 0.005f * sr;
        float l2 = fx->bl_l2[0] + (fx->bl_l2[1] - fx->bl_l2[0]) * u;
        ln_write(&fx->var_l, x);
        const float ph[4][2] = { { s0, c0 }, { c0, -s0 }, { -s0, -c0 }, { -c0, s0 } };   /* 0/90/180/270 deg */
        float v[4];
        for (int i = 0; i < 4; i++) {
            float m = 0.7f * ph[i][0] + 0.3f * l2 * ph[i][1];
            v[i] = ln_readf(&fx->var_l, base + dep * (1.f + m) * 0.5f);
        }
        l = 0.5f * (v[0] + v[2]); r = 0.5f * (v[1] + v[3]);
        break; }
    case FX_VAR_PHASER: {
        float c = fx->bl_phc;                                       /* block-rate allpass coefficient */
        float y = x + s->var_fb * fx->ap_fb;
        for (int i = 0; i < 8; i++) { float o = c * y + fx->ap[0][i]; fx->ap[0][i] = y - c * o; y = o; }
        fx->ap_fb = y;
        l = r = y;
        break; }
    case FX_VAR_AUTOPAN: { float p = 0.5f + 0.5f * s0 * s->var_depth; l = x * (1.f - p) * 1.4f; r = x * p * 1.4f; break; }
    case FX_VAR_ROTARY: rotary(fx, x, &l, &r, u); break;
    case FX_VAR_DIST_ROT: rotary(fx, dist_chain(fx, x, FX_VAR_DIST, 0), &l, &r, u); break;
    case FX_VAR_PITCH: {
        float ratio = exp2f(s->var_tone / 12.f), win = 0.03f * sr;
        fx->pitch_ph += (1.f - ratio) / win; fx->pitch_ph -= floorf(fx->pitch_ph);
        ln_write(&fx->var_l, x);
        float p2 = fx->pitch_ph + 0.5f; p2 -= floorf(p2);
        float a = ln_readf(&fx->var_l, 2.f + fx->pitch_ph * win), b = ln_readf(&fx->var_l, 2.f + p2 * win);
        float wa = 1.f - fabsf(2.f * fx->pitch_ph - 1.f), wb = 1.f - fabsf(2.f * p2 - 1.f);   /* triangle crossfade */
        l = r = a * wa + b * wb;
        break; }
    case FX_VAR_EXCITER: {
        fx->ex_lp += (x - fx->ex_lp) * fx->k_ex;
        float h = soft((x - fx->ex_lp) * (2.f + 8.f * s->var_drive));
        l = r = x + h * 0.3f * s->var_depth;
        break; }
    case FX_VAR_COMP: case FX_VAR_COMP_DIST: {
        float a = fabsf(x), att = fx->k_att3, rel = fx->k_rel150;
        fx->env += (a - fx->env) * (a > fx->env ? att : rel);
        float thr = 0.1f + 0.4f * (1.f - s->var_depth), ratio = 4.f;
        float gn = fx->env > thr ? (thr + (fx->env - thr) / ratio) / fx->env : 1.f;
        float y = x * gn * (1.f + (1.f - thr) * 1.5f);
        if (t == FX_VAR_COMP_DIST) y = dist_chain(fx, y, FX_VAR_DIST, 0);
        l = r = y;
        break; }
    case FX_VAR_WAH: case FX_VAR_WAH_DIST: {
        float a = fabsf(x), att = fx->k_att4, rel = fx->k_rel80;
        fx->env += (a - fx->env) * (a > fx->env ? att : rel);
        float f = fx->bl_wah_f, q = 0.25f;                          /* block-rate wah frequency */
        for (int p = 0; p < 2; p++) {
            fx->wah_low += f * fx->wah_band;
            float hp = x - fx->wah_low - q * fx->wah_band;
            fx->wah_band = clampf(fx->wah_band + f * hp, -1.5f, 1.5f);
        }
        float y = fx->wah_band * 0.6f;
        if (t == FX_VAR_WAH_DIST) y = dist_chain(fx, y, FX_VAR_DIST, 0);
        l = r = y;
        break; }
    case FX_VAR_DIST: case FX_VAR_OVERDRIVE: case FX_VAR_AMPSIM:
        l = r = dist_chain(fx, x, t, 0);
        break;
    default: break;
    }
    float w = s->var_wet;
    *ol = x * (1.f - w) + l * w;
    *or_ = x * (1.f - w) + r * w;
}

/* --- setup ------------------------------------------------------------------------------ */
void fm1anx_fx_apply(fm1anx_fx_t *fx)
{
    fm1anx_fx_settings_t *s = &fx->s;
    s->var_type = s->var_type < 0 ? 0 : s->var_type >= FX_VAR_COUNT ? FX_VAR_COUNT - 1 : s->var_type;
    s->dly_type = s->dly_type < 0 ? 0 : s->dly_type >= FX_DLY_COUNT ? FX_DLY_COUNT - 1 : s->dly_type;
    s->rev_type = s->rev_type < 0 ? 0 : s->rev_type >= FX_REV_COUNT ? FX_REV_COUNT - 1 : s->rev_type;
    for (int ch = 0; ch < 2; ch++) {
        bq_set(&fx->eq[ch][0], 0, s->eq_f[0], s->eq_g[0], 0.707f, fx->sr);
        bq_set(&fx->eq[ch][1], 1, s->eq_f[1], s->eq_g[1], s->eq_q, fx->sr);
        bq_set(&fx->eq[ch][2], 2, s->eq_f[2], s->eq_g[2], 0.707f, fx->sr);
    }
    if (fx->rev_built_type != s->rev_type || fx->rev_built_sr != fx->sr) rev_build(fx);
    const rev_type_t *t = &k_rev[s->rev_type];
    float half = (k_dat[R_APA] + k_dat[R_DA1] + k_dat[R_APA2] + k_dat[R_DA2]) / 29761.f * fx->rev_size;
    fx->rev_decay = powf(10.f, -3.f * half / clampf(s->rev_time, 0.2f, 30.f));
    if (fx->rev_decay > 0.97f) fx->rev_decay = 0.97f;
    fx->rev_damp_k = clampf(t->damp + (1.f - s->rev_damp) * 0.6f, 0.f, 0.9f);
    fx->rev_er_gain = t->er * (1.f - s->rev_er) * 2.f;
    fx->rev_diff_in = 0.5f + 0.25f * s->rev_diffusion;
    fx->rev_diff_tank = 0.5f + 0.2f * s->rev_diffusion;
    float sr = fx->sr;
    fx->k_rev_hg = 1.f - expf(-2.f * PI_F * s->rev_hpf_hz / sr);
    fx->k_rev_lg = 1.f - expf(-2.f * PI_F * s->rev_lpf_hz / sr);
    fx->k_dist_hp = 1.f - expf(-2.f * PI_F * 90.f / sr);
    fx->k_cab = 1.f - expf(-2.f * PI_F * (2500.f + s->var_tone * 4500.f) / sr);
    fx->k_xover = 1.f - expf(-2.f * PI_F * 800.f / sr);
    fx->k_ex = 1.f - expf(-2.f * PI_F * 3000.f / sr);
    fx->k_att3 = 1.f - expf(-1.f / (0.003f * sr)); fx->k_rel150 = 1.f - expf(-1.f / (0.15f * sr));
    fx->k_att4 = 1.f - expf(-1.f / (0.004f * sr)); fx->k_rel80 = 1.f - expf(-1.f / (0.08f * sr));
    fx->k_rot_slew = 1.f / (sr * 0.8f);
}

void fm1anx_fx_set_var_drywet(fm1anx_fx_t *fx, float raw)
{
    fx->s.var_wet = clampf((raw - 1.f) / 126.f, 0.f, 1.f);
}

void fm1anx_fx_init(fm1anx_fx_t *fx, float sample_rate)
{
    memset(fx, 0, sizeof *fx);
    fx->sr = sample_rate;
    ln_init(&fx->var_l, fx->var_mem[0], FM1ANX_FX_VAR_LEN);
    ln_init(&fx->var_r, fx->var_mem[1], FM1ANX_FX_VAR_LEN);
    ln_init(&fx->dly_l, fx->dly_mem[0], FM1ANX_FX_DLY_LEN);
    ln_init(&fx->dly_r, fx->dly_mem[1], FM1ANX_FX_DLY_LEN);
    fm1anx_fx_settings_t *s = &fx->s;
    s->var_type = FX_VAR_CHORUS1; s->var_wet = 0.f; s->var_rate = 0.5f; s->var_depth = 0.5f;
    s->eq_f[0] = 200.f; s->eq_f[1] = 2000.f; s->eq_f[2] = 8000.f; s->eq_q = 1.f;
    s->dly_type = FX_DLY_LCR; s->dly_ms[0] = 250.f; s->dly_ms[1] = 375.f; s->dly_ms[2] = 500.f; s->dly_ms[3] = 500.f;
    s->dly_damp = 0.3f; s->dly_clevel = 0.5f;
    s->rev_type = FX_REV_HALL1; s->rev_time = 2.f; s->rev_damp = 0.5f; s->rev_diffusion = 1.f;
    s->rev_er = 0.5f; s->rev_hpf_hz = 20.f; s->rev_lpf_hz = 8000.f;
    fx->rev_built_type = -1;
    fm1anx_fx_apply(fx);
}

/* --- decode the AN1x common block ------------------------------------------------------- */
static inline int w14(const uint8_t *c, int o) { return (c[o] << 7) | c[o + 1]; }
static inline float lvl14(int v) { return clampf((float)(v >= 128 ? v - 128 : v - 64) / 64.f, -0.85f, 0.85f); }

void fm1anx_fx_from_patch(fm1anx_fx_t *fx, const an1x_voice_t *patch)
{
    const uint8_t *c = patch->common;
    fm1anx_fx_settings_t *s = &fx->s;
    /* variation: type 0x1A, P1..P6 as 14-bit pairs from 0x1C */
    s->var_type = c[0x1A];
    int p1 = w14(c, 0x1C), p2 = w14(c, 0x1E), p3 = w14(c, 0x20), p4 = w14(c, 0x22);
    s->var_rate = xg_lfo_hz(p1 & 0x7F);
    s->var_depth = (p2 & 0x7F) / 127.f;
    s->var_fb = 0.15f;                                    /* P3 meaning not decoded yet */
    s->var_delay_ms = clampf((float)p4 * 0.1f, 0.f, 30.f);
    s->var_drive = (p1 & 0x7F) / 127.f; s->var_tone = (p2 & 0x7F) / 127.f;
    if (s->var_type == FX_VAR_EXCITER) { s->var_drive = (p2 & 0x7F) / 127.f; s->var_depth = (p3 & 0x7F) / 127.f; }
    if (s->var_type == FX_VAR_PITCH) s->var_tone = (float)((p1 & 0x7F) - 64);
    if (s->var_type == FX_VAR_ROTARY || s->var_type == FX_VAR_DIST_ROT) s->var_rate = xg_lfo_hz(p1 & 0x7F);
    if (p1 == 0 && p2 == 0) { s->var_rate = 0.5f; s->var_depth = 0.5f; s->var_drive = 0.5f; s->var_tone = 0.5f; }
    (void)p3;
    /* EQ 0x28..0x2E: low f/g, mid f/g, mid Q, high f/g */
    s->eq_f[0] = xg_freq(c[0x28]); s->eq_g[0] = (c[0x29] - 64) * (12.f / 64.f);
    s->eq_f[1] = xg_freq(c[0x2A]); s->eq_g[1] = (c[0x2B] - 64) * (12.f / 64.f);
    s->eq_q    = clampf(c[0x2C] / 10.f, 0.5f, 12.f);
    s->eq_f[2] = xg_freq(c[0x2D]); s->eq_g[2] = (c[0x2E] - 64) * (12.f / 64.f);
    s->serial  = c[0x2F] & 1;
    /* delay: type 0x30, return 0x31, P1..P4 14-bit at 0x32.., P5..P7 at 0x3A.. */
    s->dly_type = c[0x30];
    s->dly_return = c[0x31] / 127.f;
    int d[7];
    for (int i = 0; i < 7; i++) d[i] = w14(c, 0x32 + 2 * i);
    s->dly_damp = 0.3f; s->dly_clevel = 0.f; s->dly_fb2 = 0.f;
    switch (s->dly_type) {
    case FX_DLY_LCR:                                      /* L, R, C, FB delay, FB level, C level */
        for (int i = 0; i < 4; i++) s->dly_ms[i] = d[i] * 0.1f;
        s->dly_fb = lvl14(d[4]); s->dly_clevel = d[5] ? d[5] / 127.f : 0.5f;
        break;
    case FX_DLY_LR:                                       /* L, R, FB1, FB2, FB level */
        for (int i = 0; i < 4; i++) s->dly_ms[i] = d[i] * 0.1f;
        s->dly_fb = lvl14(d[4]);
        break;
    case FX_DLY_ECHO: case FX_DLY_CROSS:                  /* L dly, L FB, R dly, R FB */
        s->dly_ms[0] = d[0] * 0.1f; s->dly_fb = lvl14(d[1]);
        s->dly_ms[2] = d[2] * 0.1f; s->dly_fb2 = lvl14(d[3]);
        break;
    case FX_DLY_TEMPO: {                                  /* note value at 120 BPM, FB level */
        static const float notes[] = { 62.5f, 83.3f, 125.f, 166.7f, 187.5f, 250.f, 333.3f, 375.f, 500.f, 666.7f, 750.f };
        int n = d[0] < 11 ? d[0] : 10;
        s->dly_ms[0] = notes[n]; s->dly_fb = lvl14(d[1]);
        break; }
    default: break;
    }
    /* reverb: type 0x40, return 0x41, then time, high damp, diffusion, init delay, Er:Rev, HPF, LPF */
    s->rev_type = c[0x40];
    s->rev_return = c[0x41] / 127.f;
    s->rev_time = xg_revtime(c[0x43]);
    s->rev_damp = clampf(c[0x45] / 10.f, 0.1f, 1.f);
    s->rev_diffusion = clampf(c[0x47] / 10.f, 0.f, 1.f);
    s->rev_predelay_ms = clampf(w14(c, 0x48) * 0.1f, 0.f, 100.f);
    s->rev_er = clampf((c[0x4B] - 1) / 126.f, 0.f, 1.f);
    s->rev_hpf_hz = c[0x4D] ? xg_freq(c[0x4D]) : 20.f;
    s->rev_lpf_hz = clampf(xg_freq(c[0x4F]), 1000.f, 18000.f);
    fm1anx_fx_apply(fx);
}

/* --- process ------------------------------------------------------------------------------ */
static void block_lfos(fm1anx_fx_t *fx, int n)
{
    fm1anx_fx_settings_t *s = &fx->s;
    float dt = (float)n / fx->sr;
    #define ADV(ph, hz) do { (ph) += (hz) * dt; (ph) -= floorf(ph); } while (0)
    fx->bl_s0[0] = sinf(2.f * PI_F * fx->lfo); fx->bl_c0[0] = cosf(2.f * PI_F * fx->lfo);
    fx->bl_l2[0] = sinf(2.f * PI_F * fx->lfo2);
    fx->bl_horn_s[0] = sinf(2.f * PI_F * fx->rot_horn_ph); fx->bl_horn_c[0] = cosf(2.f * PI_F * fx->rot_horn_ph);
    fx->bl_drum[0] = sinf(2.f * PI_F * fx->rot_drum_ph); fx->bl_rev[0] = sinf(2.f * PI_F * fx->rev_lfo);
    ADV(fx->lfo, s->var_rate); ADV(fx->lfo2, 0.11f); ADV(fx->rev_lfo, 1.0f);
    float target = s->var_rate > 2.f ? 1.f : 0.f;                 /* rotary slow / fast with inertia */
    fx->rot_speed += (target - fx->rot_speed) * clampf(fx->k_rot_slew * (float)n, 0.f, 1.f);
    ADV(fx->rot_horn_ph, 0.8f + fx->rot_speed * 5.9f); ADV(fx->rot_drum_ph, 0.7f + fx->rot_speed * 5.2f);
    #undef ADV
    fx->bl_s0[1] = sinf(2.f * PI_F * fx->lfo); fx->bl_c0[1] = cosf(2.f * PI_F * fx->lfo);
    fx->bl_l2[1] = sinf(2.f * PI_F * fx->lfo2);
    fx->bl_horn_s[1] = sinf(2.f * PI_F * fx->rot_horn_ph); fx->bl_horn_c[1] = cosf(2.f * PI_F * fx->rot_horn_ph);
    fx->bl_drum[1] = sinf(2.f * PI_F * fx->rot_drum_ph); fx->bl_rev[1] = sinf(2.f * PI_F * fx->rev_lfo);
    if (s->var_type == FX_VAR_PHASER) {
        float f = 300.f + 2200.f * s->var_depth * (0.5f + 0.5f * fx->bl_s0[0]);
        float tn = tanf(PI_F * f / fx->sr); fx->bl_phc = (tn - 1.f) / (tn + 1.f);
    }
    if (s->var_type == FX_VAR_WAH || s->var_type == FX_VAR_WAH_DIST) {
        float sweep = clampf(fx->env * 4.f * s->var_depth + 0.3f * (0.5f + 0.5f * fx->bl_s0[0]) * (s->var_rate > 0.1f), 0.f, 1.f);
        float fc = 350.f * exp2f(3.f * sweep);
        fx->bl_wah_f = 2.f * sinf(PI_F * fc / (2.f * fx->sr));
    }
}

/* Denormal guard: decaying float states would otherwise end in subnormals, which
 * are very slow on many CPUs. Flushed once per block, independent of FPU mode. */
static inline void dn(float *x, int n) { for (int i = 0; i < n; i++) if (fabsf(x[i]) < 1e-15f) x[i] = 0.f; }
static void flush_denormals(fm1anx_fx_t *fx)
{
    dn(&fx->ap[0][0], 20); dn(&fx->ap_fb, 1); dn(&fx->wah_low, 1); dn(&fx->wah_band, 1); dn(&fx->env, 1);
    dn(&fx->rot_xover, 1); dn(&fx->ex_lp, 1); dn(fx->cab, 2); dn(&fx->pre_hp, 1);
    for (int c = 0; c < 2; c++) for (int k = 0; k < 3; k++) { dn(&fx->eq[c][k].z1, 1); dn(&fx->eq[c][k].z2, 1); }
    dn(fx->dly_lp, 2); dn(&fx->rev_bw, 1); dn(fx->rev_damp_st, 2); dn(fx->rev_tank_fb, 2);
    dn(fx->rev_hp, 2); dn(fx->rev_lp, 2);
}

void fm1anx_fx_process(fm1anx_fx_t *fx, const float *in, float *outl, float *outr, int n)
{
    flush_denormals(fx);
    fm1anx_fx_settings_t *s = &fx->s;
    block_lfos(fx, n);
    float du = 1.f / (float)n;
    for (int i = 0; i < n; i++) {
        float l, r, u = (float)i * du;
        if (s->var_wet > 0.f) var_process(fx, in[i], &l, &r, u); else l = r = in[i];
        l = bq_run(&fx->eq[0][2], bq_run(&fx->eq[0][1], bq_run(&fx->eq[0][0], l)));
        r = bq_run(&fx->eq[1][2], bq_run(&fx->eq[1][1], bq_run(&fx->eq[1][0], r)));
        float dl = 0, dr = 0, rl = 0, rr = 0;
        if (s->dly_return > 0.f) dly_process(fx, l, r, &dl, &dr);
        float rin = 0.5f * (l + r);
        if (s->serial) rin += 0.5f * (dl + dr) * s->dly_return;
        if (s->rev_return > 0.f) rev_process(fx, rin * 0.5f, &rl, &rr, u);
        /* output stage: soft saturation like the engine (DAC headroom) */
        outl[i] = soft(l + dl * s->dly_return + rl * s->rev_return * 1.5f) * 0.92f;
        outr[i] = soft(r + dr * s->dly_return + rr * s->rev_return * 1.5f) * 0.92f;
    }
}

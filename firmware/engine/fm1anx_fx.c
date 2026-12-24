/* fm1anx_fx.c - AN1x / XG-era effect chain in 1997 Yamaha effect-DSP style.
 * Variation (insertion, 17 types) -> 3-band EQ -> Delay (9 types) + Reverb (12 types).
 * Delay memory is 16-bit and saturates, like the DRAM of those effect DSPs.
 * Reverb: Dattorro tank (JAES 1997, "Effect Design Part 1"), sized per type,
 * with early-reflection taps for halls, rooms and stages.
 * See docs/FX.md for which AN1x parameters are decoded and which are estimates.
 * plieuwski
 */
#include "fm1anx_math.h"
#include "fm1anx_trace.h"
#include "fm1anx_mem.h"
#include "fm1anx_fx.h"
#include "fm1anx_dsp.h"

#define PI_F 3.14159265f

static inline float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

/* --- 16-bit delay lines ------------------------------------------------------ */
static void ln_init(fx_line_t *l, int16_t *mem, uint32_t len) { l->buf = mem; l->len = len < 2 ? 2 : len; l->w = 0; }
static inline void ln_write(fx_line_t *l, float x)
{
    float v = x * 32767.f;
    trace_store(l, v);
    v = v > 32767.f ? 32767.f : v < -32768.f ? -32768.f : v;      /* saturating 16-bit store */
    /* Same half-away rounding as fm1anx_lrintf, without a sign branch. */
    union { float f; uint32_t u; } bias = {v};
    bias.u = (bias.u & 0x80000000u) | 0x3f000000u;
    l->buf[l->w] = (int16_t)(v + bias.f);
    if (++l->w >= l->len) l->w = 0;
}
/* Fixed taps are bounded when built. Keep the samples in Q15 until
 * after the stereo tank sums: seven int16 values fit exactly in a float. */
static inline int ln_raw(const fx_line_t *l, uint32_t d)
{
    uint32_t i = l->w - d;
    if (l->w < d) i += l->len;
    return l->buf[i];
}
static inline float ln_tap(const fx_line_t *l, uint32_t d)
{
    return ln_raw(l, d) * (1.f / 32768.f);
}
static inline float ln_readf(const fx_line_t *l, float d)
{
    if (d < 1.f) d = 1.f;
    uint32_t i = (uint32_t)d;
    if (i >= l->len - 1) return ln_tap(l, l->len - 1);
    float f = d - (float)i;
    uint32_t pos = l->w - i;
    if (l->w < i) pos += l->len;
    uint32_t prev = pos ? pos - 1 : l->len - 1;
    return (l->buf[pos] * (1.f - f) + l->buf[prev] * f) * (1.f / 32768.f);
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
    } else if (type == 3) {                /* high pass (the exciter's side chain) */
        b0 = (1 + cw) * 0.5f; b1 = -(1 + cw); b2 = b0; a0 = 1 + al; a1 = -2 * cw; a2 = 1 - al;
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
static float xg_freq(int idx)
{
    /* AN1x EQ frequency selector, rounded panel values. */
    static const uint16_t hz[61] = {
        20,22,25,28,32,36,40,45,50,56,63,70,80,90,100,110,125,140,160,180,
        200,225,250,280,315,355,400,450,500,560,630,700,800,900,1000,1100,1200,1400,1600,1800,
        2000,2200,2500,2800,3200,3600,4000,4500,5000,5600,6300,7000,8000,9000,10000,11000,12000,14000,16000,18000,20000
    };
    return hz[idx < 0 ? 0 : idx > 60 ? 60 : idx];
}
float fm1anx_fx_xg_freq(int idx) { return xg_freq(idx); }
/* Yamaha AN1x Data List, Table 3. Shared by the panel and the tank. */
int fm1anx_fx_rev_tenths(int i)
{
    if (i < 0) return 3;
    if (i <= 47) return 3 + i;
    if (i <= 57) return 50 + 5 * (i - 47);
    if (i <= 67) return 100 + 10 * (i - 57);
    return i == 68 ? 250 : 300;
}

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
    float r = fx->rsr / 29761.f;
    float total = 0.f; for (int i = 1; i < R_COUNT; i++) total += k_dat[i];
    float pre_len = 0.2f * fx->rsr;                                  /* predelay + ER span */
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
    {                                                       /* the output taps (Dattorro's, scaled) */
        static const uint16_t tn[14] = { 266, 2974, 1913, 1996, 1990, 187, 1066, 353, 3627, 1228, 2673, 2111, 335, 121 };
        static const uint8_t tl[14] = { R_DB1, R_DB1, R_APB2, R_DB2, R_DA1, R_APA2, R_DA2,
                                        R_DA1, R_DA1, R_APA2, R_DA2, R_DB1, R_APB2, R_DB2 };
        float rr = r * size;
        for (int k = 0; k < 14; k++) {
            uint32_t d = (uint32_t)((float)tn[k] * rr) + 1u, mx = fx->rl[tl[k]].len - 1u;
            fx->rev_tap[k] = (uint16_t)(d < 1u ? 1u : d > mx ? mx : d);
        }
    }
    fx->rev_built_type = fx->s.rev_type; fx->rev_built_sr = fx->rsr;
}

/* --- VOP machine ------------------------------------------------------------------------------------------------
 * One delay RAM that a pointer walks down an address a sample; every address is an offset from it, so a delay line
 * is a range of the RAM and a tap an offset into that range (worked out when the program is built). Steps:
 * RD   acc += c * mem[a]  (lr = it)        RDRAW acc += c * mem[a] as a Q15 integer (exact tap sums)
 * RDI  acc += c * mem[d], interpolated, d = c of the next step -/+ reg (flag 1: plus); a = line start, b = length;
 *      flag 2: the line was written earlier in this program, so its lags count one nearer
 * WR   mem[a] = acc (flag 1: break one-bit cycles); acc *= c      WRAP  mem[a] = acc; acc = acc * c + lr
 * LDR  acc = reg   ADDR acc += reg * c   WRR reg = acc; acc *= c   MUL acc *= c   CLR acc = 0
 * LP   reg += (acc - reg) * c; acc = reg   HP  reg += (acc - reg) * c; acc -= reg
 * Fused, as microcode would: AP (RD b, c then WRAP a, -c), DLY (WR a then RD b), TAPS (sum of b taps from a, x c). */
/* Each step runs over a whole pass of samples (step-major, as block microcode): allowed because every feedback goes
 * through the RAM with a lag longer than the pass (checked when built); the filter states are the only recursion
 * inside a step. Temporary registers hold a pass of values; LP/HP keep their state in vstate[r]. */
enum { VR_IN, VR_X, VR_MOD, VR_TL, VR_TR, VR_EL, VR_ER, VR_OL, VR_OR, VR_N };
enum { VS_BW, VS_ST0, VS_ST1, VS_HP0, VS_HP1, VS_LP0, VS_LP1 };
static inline int16_t vop_q15(float x, int gate)
{
    if (gate && fabsf(x) < (1.f / 32767.f)) x = 0.f;
    float v = x * 32767.f;
    v = v > 32767.f ? 32767.f : v < -32768.f ? -32768.f : v;      /* saturating 16-bit store, rounding as ln_write */
    union { float f; uint32_t u; } bias = {v};
    bias.u = (bias.u & 0x80000000u) | 0x3f000000u;
    return (int16_t)(v + bias.f);
}
/* address of offset x for the pass's sample j (the pointer walks down one a sample): one wrap for the step, one for j */
static inline int32_t vop_base(uint32_t ptr, uint32_t x) { uint32_t a = ptr + x; return (int32_t)(a >= FM1ANX_FX_REV_LEN ? a - FM1ANX_FX_REV_LEN : a); }
#define AT(x) ({ int32_t a_ = vop_base(ptr, (x)) - j; a_ < 0 ? a_ + (int32_t)FM1ANX_FX_REV_LEN : a_; })
#define AB(b) ({ int32_t a_ = (b) - j; a_ < 0 ? a_ + (int32_t)FM1ANX_FX_REV_LEN : a_; })
#define FORJ for (int j = 0; j < nb; j++)
/* fm1anx_fx.c is built with the wrap check per access; the taps take a plain path when the pass doesn't wrap */
FM1ANX_HOT static void vop_run(fm1anx_fx_t *fx, float T[VR_N][VOP_B], int nb)
{
    float acc[VOP_B], lr[VOP_B], *st = fx->vstate;
    int16_t *m = fx->rev_mem;
    const uint32_t ptr = fx->vop_ptr;
    for (const vop_step_t *s = fx->vop, *e = fx->vop + fx->vop_n; s < e; s++) {
        float c = s->c, *R = T[s->r];
        switch (s->op) {
        case VOP_CLR:   FORJ acc[j] = 0.f; break;
        case VOP_LDR:   FORJ acc[j] = R[j]; break;
        case VOP_ADDR:  FORJ acc[j] += R[j] * c; break;
        case VOP_WRR:   FORJ { R[j] = acc[j]; acc[j] *= c; } break;
        case VOP_MUL:   FORJ acc[j] *= c; break;
        case VOP_RD:  { int32_t ba = vop_base(ptr, s->a); FORJ { lr[j] = m[AB(ba)] * (1.f / 32768.f); acc[j] += c * lr[j]; } break; }
        case VOP_AP:  { int32_t ba = vop_base(ptr, s->a), bb = vop_base(ptr, s->b);
                        FORJ { float d = m[AB(bb)] * (1.f / 32768.f), v = acc[j] + c * d;
                               m[AB(ba)] = vop_q15(v, 1); acc[j] = v * -c + d; } break; }
        case VOP_DLY: { int32_t ba = vop_base(ptr, s->a), bb = vop_base(ptr, s->b);
                        FORJ { m[AB(ba)] = vop_q15(acc[j], 0); acc[j] = m[AB(bb)] * (1.f / 32768.f); } break; }
        case VOP_TAPS: { const uint16_t *tp = fx->vop_tap + s->a; int nt = s->b, t[VOP_B];
                        FORJ t[j] = 0;
                        for (int k = 0; k < nt; k++) {               /* tap-major: one address wrap a tap */
                            int32_t bk = vop_base(ptr, tp[k] & 0x7fffu);
                            if (bk >= nb - 1) {                       /* no wrap in this pass: plain indices */
                                const int16_t *q = m + bk;
                                if (tp[k] & 0x8000u) { FORJ t[j] -= q[-j]; } else { FORJ t[j] += q[-j]; }
                            } else if (tp[k] & 0x8000u) { FORJ t[j] -= m[AB(bk)]; } else { FORJ t[j] += m[AB(bk)]; }
                        }
                        FORJ { acc[j] = (float)t[j] * c; } break; }
        case VOP_RDI: {
            uint32_t len = s->b, sh = s->flag >> 1; float k0 = s[1].c;
            FORJ {
                float d = (s->flag & 1) ? k0 + R[j] : k0 - R[j];
                if (d < 1.f) d = 1.f;
                uint32_t i = (uint32_t)d; float x;
                if (i >= len - 1) x = m[AT(s->a + len - 1 - sh)] * (1.f / 32768.f);
                else { float f = d - (float)i;
                       x = (m[AT(s->a + i - sh)] * (1.f - f) + m[AT(s->a + i + 1 - sh)] * f) * (1.f / 32768.f); }
                lr[j] = x; acc[j] += c * x;
            }
            s++; break; }
        case VOP_WR:  { int32_t ba = vop_base(ptr, s->a); FORJ { m[AB(ba)] = vop_q15(acc[j], s->flag); acc[j] *= c; } break; }
        case VOP_WRAP:{ int32_t ba = vop_base(ptr, s->a); FORJ { m[AB(ba)] = vop_q15(acc[j], s->flag); acc[j] = acc[j] * c + lr[j]; } break; }
        case VOP_LP:  { float z = st[s->r]; FORJ { z += (acc[j] - z) * c; acc[j] = z; } st[s->r] = z; break; }
        case VOP_HP:  { float z = st[s->r]; FORJ { z += (acc[j] - z) * c; acc[j] -= z; } st[s->r] = z; break; }
        }
    }
    uint32_t p = ptr + FM1ANX_FX_REV_LEN - (uint32_t)nb;
    fx->vop_ptr = p >= FM1ANX_FX_REV_LEN ? p - FM1ANX_FX_REV_LEN : p;
}
#undef AT
#undef AB
#undef FORJ

/* the program builder: lines are the reverb's ranges of the RAM (rl[]), lags from the step's write */
typedef struct { fm1anx_fx_t *fx; int n, nt; uint32_t minlag; } vop_asm_t;
static uint32_t vb(vop_asm_t *a, int line) { return line >= 0 ? (uint32_t)(a->fx->rl[line].buf - a->fx->rev_mem) : 0u; }
static void vs(vop_asm_t *a, int op, int r, int flag, uint32_t x, uint32_t y, float c)
{
    if (a->n >= VOP_MAX_STEPS) return;
    vop_step_t *s = &a->fx->vop[a->n++];
    s->op = (uint8_t)op; s->r = (uint8_t)r; s->flag = (uint8_t)flag; s->pad = 0;
    s->a = (uint16_t)x; s->b = (uint16_t)y; s->c = c;
}
#define LEN(l) (a->fx->rl[l].len)
static void lag_before_write(vop_asm_t *a, uint32_t lag) { if (lag < a->minlag) a->minlag = lag; }
static void vop_allpass(vop_asm_t *a, int line, float g)       /* v = x + g d, y = d - g v */
{
    vs(a, VOP_AP, 0, 0, vb(a, line), vb(a, line) + LEN(line) - 1, g);
    lag_before_write(a, LEN(line) - 1);
}
static void vop_delay(vop_asm_t *a, int line)                  /* write, then the line's far end */
{
    vs(a, VOP_DLY, 0, 0, vb(a, line), vb(a, line) + LEN(line) - 2, 0.f);
}
static void vop_taps(vop_asm_t *a, const uint8_t *line, const uint16_t *lag, const signed char *sign, int n, float c)
{
    int at = a->nt;
    for (int k = 0; k < n && a->nt < 16; k++)
        a->fx->vop_tap[a->nt++] = (uint16_t)((vb(a, line[k]) + lag[k]) | (sign[k] < 0 ? 0x8000u : 0u));
    vs(a, VOP_TAPS, 0, 0, (uint32_t)at, (uint32_t)(a->nt - at), c);
}
/* The tank, step for step: the same arithmetic as the hand-written version above. */
static void vop_compile_dattorro(fm1anx_fx_t *fx)
{
    vop_asm_t A = { fx, 0, 0, 0xffffffffu }, *a = &A;
    const rev_type_t *t = &k_rev[fx->s.rev_type];
    float q = 1.f - t->bw, gi = fx->rev_diff_in, gt = fx->rev_diff_tank, dec = fx->rev_decay;
    float dk = fx->rev_damp_k * fx->rev_damp_k;
    vs(a, VOP_LDR, VR_IN, 0, 0, 0, 0.f);
    vs(a, VOP_WR, 0, 0, vb(a, R_PRE), 0, 0.f);                 /* predelay in, acc 0 */
    vs(a, VOP_RDI, VR_X, 2, vb(a, R_PRE), LEN(R_PRE), 1.f); vs(a, VOP_CLR, 0, 0, 0, 0, fx->rev_pre);   /* X still 0 */
    vs(a, VOP_LP, VS_BW, 0, 0, 0, 1.f - q * q);
    vop_allpass(a, R_IN1, gi); vop_allpass(a, R_IN2, gi);
    vop_allpass(a, R_IN3, gi * 0.83f); vop_allpass(a, R_IN4, gi * 0.83f);
    vs(a, VOP_WRR, VR_X, 0, 0, 0, 1.f);
    for (int side = 0; side < 2; side++) {                     /* tank A, then B */
        int ap = side ? R_APB : R_APA, d1 = side ? R_DB1 : R_DA1, ap2 = side ? R_APB2 : R_APA2, d2 = side ? R_DB2 : R_DA2;
        /* the other branch's output last sample: the far end of its last line, one lag further (not yet written) */
        int other = side ? R_DA2 : R_DB2;
        vs(a, VOP_CLR, 0, 0, 0, 0, 0.f);
        vs(a, VOP_RD, 0, 0, vb(a, other) + LEN(other) - 1, 0, dec);
        lag_before_write(a, LEN(other) - 1);
        vs(a, VOP_ADDR, VR_X, 0, 0, 0, 1.f);
        vs(a, VOP_RDI, VR_MOD, side, vb(a, ap), LEN(ap), -gt); vs(a, VOP_CLR, 0, 0, 0, 0, (float)LEN(ap) - 22.f);
        lag_before_write(a, (uint32_t)((float)LEN(ap) - 22.f - fx->rev_mod_span) - 1u);
        vs(a, VOP_WRAP, 0, 1, vb(a, ap), 0, gt);
        vop_delay(a, d1);
        vs(a, VOP_LP, side ? VS_ST1 : VS_ST0, 0, 0, 0, 1.f - dk);
        vs(a, VOP_MUL, 0, 0, 0, 0, dec);
        vop_allpass(a, ap2, 0.5f);
        vop_delay(a, d2);
    }
    static const uint8_t tl[14] = { R_DB1, R_DB1, R_APB2, R_DB2, R_DA1, R_APA2, R_DA2,
                                    R_DA1, R_DA1, R_APA2, R_DA2, R_DB1, R_APB2, R_DB2 };
    static const signed char sg[7] = { 1, 1, -1, 1, -1, -1, -1 };
    for (int ch = 0; ch < 2; ch++) {
        uint16_t lag[7]; for (int k = 0; k < 7; k++) lag[k] = (uint16_t)(fx->rev_tap[ch * 7 + k] - 1u);
        vop_taps(a, tl + ch * 7, lag, sg, 7, 1.f / 32768.f);
        vs(a, VOP_WRR, ch ? VR_TR : VR_TL, 0, 0, 0, 1.f);
    }
    if (fx->rev_er_gain > 0.f) {
        static const float g[8] = { 0.9f, -0.8f, 0.7f, -0.6f, 0.5f, -0.45f, 0.4f, -0.35f };
        for (int ch = 0; ch < 2; ch++) {
            vs(a, VOP_CLR, 0, 0, 0, 0, 0.f);
            for (int i = ch; i < 8; i += 2) vs(a, VOP_RD, 0, 0, vb(a, R_PRE) + fx->rev_early[i] - 1u, 0, g[i]);
            vs(a, VOP_MUL, 0, 0, 0, 0, fx->rev_er_gain);
            vs(a, VOP_WRR, ch ? VR_ER : VR_EL, 0, 0, 0, 1.f);
        }
    }
    float tank = 1.f - 0.5f * fx->rev_er_gain;
    for (int ch = 0; ch < 2; ch++) {
        vs(a, VOP_LDR, ch ? VR_TR : VR_TL, 0, 0, 0, 0.f);
        vs(a, VOP_MUL, 0, 0, 0, 0, 0.6f); vs(a, VOP_MUL, 0, 0, 0, 0, tank);
        if (fx->rev_er_gain > 0.f) vs(a, VOP_ADDR, ch ? VR_ER : VR_EL, 0, 0, 0, 1.f);
        vs(a, VOP_HP, ch ? VS_HP1 : VS_HP0, 0, 0, 0, fx->k_rev_hg);
        vs(a, VOP_LP, ch ? VS_LP1 : VS_LP0, 0, 0, 0, fx->k_rev_lg);
        vs(a, VOP_WRR, ch ? VR_OR : VR_OL, 0, 0, 0, 1.f);
    }
    fx->vop_n = A.n;
    fx->vop_chunk = A.minlag < VOP_B ? (int)(A.minlag < 1u ? 1u : A.minlag) : VOP_B;
}
#undef LEN

/* --- delay ------------------------------------------------------------------------ */
static inline float msamp(const fm1anx_fx_t *fx, float ms)
{
    return clampf(ms * 0.001f * fx->sr, 1.f, (float)FM1ANX_FX_DLY_LEN - 2.f);
}

static void tempo_taps(fm1anx_fx_t *fx)
{
    fx->dly_tap[0] = (uint32_t)msamp(fx, fx->s.dly_ms[0]);
    fx->dly_tap[1] = (uint32_t)msamp(fx, fx->s.dly_ms[0] * 0.75f);
}

static void dly_process(fm1anx_fx_t *fx, float il, float ir, float *ol, float *or_)
{
    fm1anx_fx_settings_t *s = &fx->s;
    fx_line_t *L = &fx->dly_l, *R = &fx->dly_r;
    float dk = s->dly_damp, fb = s->dly_fb, fb2 = s->dly_fb2;
#define DAMP(i, v) (fx->dly_lp[i] += ((v) - fx->dly_lp[i]) * (1.f - dk), fx->dly_lp[i])
    switch (s->dly_type) {
    case FX_DLY_LCR: {
        /* Centre is the feedback tap even with its output muted.
         * All reads precede the write so a delay of N means N frames. */
        float c = ln_tap(L, fx->dly_tap[2]);
        *ol = ln_tap(L, fx->dly_tap[0]) + c * s->dly_clevel;
        *or_ = ln_tap(L, fx->dly_tap[1]) + c * s->dly_clevel;
        float send = 0.5f * (il + ir) + fb * c;
        ln_write(L, fabsf(send) < (1.f / 32767.f) ? 0.f : send);
        break; }
    case FX_DLY_LR: {
        float tl = ln_tap(L, fx->dly_tap[2]);
        float tr = ln_tap(R, fx->dly_tap[3]);
        *ol = ln_tap(L, fx->dly_tap[0]);
        *or_ = ln_tap(R, fx->dly_tap[1]);
        float l = il + fb * tl, r = ir + fb * tr;
        ln_write(L, fabsf(l) < (1.f / 32767.f) ? 0.f : l);
        ln_write(R, fabsf(r) < (1.f / 32767.f) ? 0.f : r);
        break; }
    case FX_DLY_ECHO: {
        float tl = ln_tap(L, fx->dly_tap[0]);
        float tr = ln_tap(R, fx->dly_tap[2]);
        ln_write(L, il + fb * DAMP(0, tl)); ln_write(R, ir + fb2 * DAMP(1, tr));
        *ol = ln_tap(L, fx->dly_tap[0]);
        *or_ = ln_tap(R, fx->dly_tap[2]);
        break; }
    case FX_DLY_CROSS: {
        float tl = ln_tap(L, fx->dly_tap[0]), tr = ln_tap(R, fx->dly_tap[2]);
        ln_write(L, il + fb2 * DAMP(0, tr)); ln_write(R, ir + fb * DAMP(1, tl));
        *ol = tl; *or_ = tr;
        break; }
    case FX_DLY_TEMPO: {
        float t = ln_tap(L, fx->dly_tap[0]);
        ln_write(L, 0.5f * (il + ir) + fb * DAMP(0, t));
        *ol = t; *or_ = ln_tap(L, fx->dly_tap[1]);
        break; }
    default: {                                        /* ER1, ER2, gate, reverse gate: tap patterns */
        ln_write(L, 0.5f * (il + ir));
        float l = 0, r = 0;
        for (int i = 0; i < 12; i++) {
            float g = s->dly_type == FX_DLY_REVERSE ? 0.2f + 0.07f * i : 1.f - 0.07f * i;
            float v = ln_tap(L, fx->dly_tap[i]) * g * 0.35f;
            if (i & 1) r += v; else l += v;
        }
        *ol = l; *or_ = r;
        break; }
    }
#undef DAMP
    if (s->dly_type == FX_DLY_LCR || s->dly_type == FX_DLY_LR) {
        float l = *ol, r = *or_;
        if (fx->dly_hp_k > 0.f) {
            fx->dly_hp[0] += (l - fx->dly_hp[0]) * fx->dly_hp_k;
            fx->dly_hp[1] += (r - fx->dly_hp[1]) * fx->dly_hp_k;
            l -= fx->dly_hp[0]; r -= fx->dly_hp[1];
        }
        if (fx->dly_lp_k > 0.f) {
            fx->dly_lp[0] += (l - fx->dly_lp[0]) * fx->dly_lp_k;
            fx->dly_lp[1] += (r - fx->dly_lp[1]) * fx->dly_lp_k;
            l = fx->dly_lp[0]; r = fx->dly_lp[1];
        }
        *ol = l; *or_ = r;
    }
}

/* --- variation (insertion), built like an XG variation block (1997) -------------------
 * Parameters are 7-bit data in XG order, converted through the XG data tables
 * (table#1 LFO frequency, table#2 modulation delay offset, table#3 EQ frequency).
 * LFOs read a 256-entry sine ROM table from a 32-bit phase, updated per block and
 * interpolated. Wet paths run through 16-bit delay memory; feedback is saturated.
 * Modulation types carry their own 2-band shelving EQ on the wet signal, as in XG.
 * Distortion is computed at the base rate without oversampling (aliasing included).
 */
static const float k_xg_lfo[128] = {          /* XG table#1, Hz */
    0.00f,0.04f,0.08f,0.13f,0.17f,0.21f,0.25f,0.29f,0.34f,0.38f,0.42f,0.46f,0.51f,0.55f,0.59f,0.63f,
    0.67f,0.72f,0.76f,0.80f,0.84f,0.88f,0.93f,0.97f,1.01f,1.05f,1.09f,1.14f,1.18f,1.22f,1.26f,1.30f,
    1.35f,1.39f,1.43f,1.47f,1.51f,1.56f,1.60f,1.64f,1.68f,1.72f,1.77f,1.81f,1.85f,1.89f,1.94f,1.98f,
    2.02f,2.06f,2.10f,2.15f,2.19f,2.23f,2.27f,2.31f,2.36f,2.40f,2.44f,2.48f,2.52f,2.57f,2.61f,2.65f,
    2.69f,2.78f,2.86f,2.94f,3.03f,3.11f,3.20f,3.28f,3.37f,3.45f,3.53f,3.62f,3.70f,3.87f,4.04f,4.21f,
    4.37f,4.54f,4.71f,4.88f,5.05f,5.22f,5.38f,5.55f,5.72f,6.06f,6.39f,6.73f,7.07f,7.40f,7.74f,8.08f,
    8.41f,8.75f,9.08f,9.42f,9.76f,10.10f,10.80f,11.40f,12.10f,12.80f,13.50f,14.10f,14.80f,15.50f,16.20f,16.80f,
    17.50f,18.20f,19.50f,20.90f,22.20f,23.60f,24.90f,26.20f,27.60f,28.90f,30.30f,31.60f,33.00f,34.30f,37.00f,39.70f };

static float k_sin_rom[257];                 /* 256-entry sine "ROM" + guard point */
static int k_rom_ready;
static void rom_init(void)
{
    if (k_rom_ready) return;
    for (int i = 0; i <= 256; i++) k_sin_rom[i] = sinf(2.f * PI_F * (float)i / 256.f);
    k_rom_ready = 1;
}
static inline float rom_sin(uint32_t ph)     /* top 8 bits index, next 8 bits interpolate */
{
    uint32_t i = ph >> 24; float f = (float)((ph >> 16) & 0xFF) * (1.f / 256.f);
    return k_sin_rom[i] + (k_sin_rom[i + 1] - k_sin_rom[i]) * f;
}


/* XG distortion: drive, edge (clip curve: 0 soft .. 127 hard), output; no oversampling */
static inline float xg_clip(float x, float edge)
{
    float s = fm1anx_dsp_soft(x), h = fm1anx_dsp_sat(x);
    return s + (h - s) * edge;
}

#define VOP_MAX_PASS 40                         /* reverb steps a block at most (n <= 64 + 1 + headroom) */
float fm1anx_dist_trim = 0.18f;              /* distortion output vs the dry level (calibration) */
/* Keep this shared stereo helper in the same RAM section as fx_loop.
 * A direct PI32V2 call from the loop cannot reach flash. */
FM1ANX_HOT static float dist_block(fm1anx_fx_t *fx, float x, int ch)
{
    fx->pre_hp[ch] += (x - fx->pre_hp[ch]) * fx->v_hpf_k;
    x -= fx->pre_hp[ch];
    if (fx->s.var_type == FX_VAR_OVERDRIVE) x += 0.08f * x * x;
    float y = xg_clip(fx->v_drive * x, fx->v_edge);
    fx->dist_lp[ch] += (y - fx->dist_lp[ch]) * fx->v_lpf_k;
    y = bq_run(&fx->v_deq[ch][1], bq_run(&fx->v_deq[ch][0], fx->dist_lp[ch]));
    return y * fx->v_out;
}

static void var_process(fm1anx_fx_t *fx, float xl, float xr, float *ol, float *or_, float u)
{
    fm1anx_fx_settings_t *s = &fx->s;
    float x = 0.5f * (xl + xr);
    float sr = fx->sr, l = x, r = x;
    int t = s->var_type;
    float s0 = fx->bl_s0[0] + (fx->bl_s0[1] - fx->bl_s0[0]) * u;      /* LFO sine */
    float c0 = fx->bl_c0[0] + (fx->bl_c0[1] - fx->bl_c0[0]) * u;      /* LFO +90 deg */
    switch (t) {
    case FX_VAR_CHORUS1: case FX_VAR_CHORUS2: case FX_VAR_FLANGER: {
        /* XG chorus/flanger: P1 LFO freq, P2 LFO (PM) depth, P3 FB level, P4 delay offset */
        float dep = fx->v_depth * (t == FX_VAR_FLANGER ? 0.0025f : 0.005f) * sr;
        float sl = s0, sr2 = t == FX_VAR_CHORUS2 ? -s0 : c0;            /* chorus 1: 90 deg, chorus 2: 180 deg */
        float base = fx->v_dly + dep + 2.f;
        float tl = ln_readf(&fx->var_l, base + dep * sl);
        float tr = ln_readf(&fx->var_l, base + dep * sr2);
        float send = x + fx->v_fb * 0.5f * (tl + tr);
        if (t == FX_VAR_FLANGER) {
            /* AC couple the recirculating path before the low shelf
             * can amplify subsonic beating. Dry stereo stays intact. */
            fx->pre_hp[0] += (send - fx->pre_hp[0]) * fx->v_hpf_k;
            send -= fx->pre_hp[0];
        }
        ln_write(&fx->var_l, fm1anx_dsp_sat(send));
        l = tl; r = tr;
        if (t != FX_VAR_FLANGER && fx->v_offset > 0.f) {              /* AM type: tremolo on the wet taps */
            float am = 0.15f * clampf(fx->v_offset, 0.f, 4.f);
            l *= 1.f - am * (0.5f + 0.5f * s0); r *= 1.f - am * (0.5f - 0.5f * s0);
        }
        break; }
    case FX_VAR_SYMPHONIC: {
        /* XG symphonic: multi-phase celeste. P1 LFO freq, P2 depth, P3 delay offset */
        float dep = fx->v_depth * 0.005f * sr, base = fx->v_dly + dep + 2.f;
        ln_write(&fx->var_l, x);
        float a = ln_readf(&fx->var_l, base + dep * s0), b = ln_readf(&fx->var_l, base + dep * c0);
        float c = ln_readf(&fx->var_l, base - dep * s0), d = ln_readf(&fx->var_l, base - dep * c0);
        l = 0.7071f * (a + c); r = 0.7071f * (b + d);         /* power-preserving tap sum */
        break; }
    case FX_VAR_PHASER: {
        /* XG phaser: P1 LFO freq, P2 depth, P3 phase shift offset, P4 FB level; stereo stages */
        float cl = fx->bl_phc[0], cr = fx->bl_phc[1];
        float yl = x + fx->v_fb * fx->ap_fb[0], yr = x + fx->v_fb * fx->ap_fb[1];
        for (int i = 0; i < fx->v_stages; i++) {
            float o = cl * yl + fx->ap[0][i]; fx->ap[0][i] = yl - cl * o; yl = o;
            o = cr * yr + fx->ap[1][i]; fx->ap[1][i] = yr - cr * o; yr = o;
        }
        fx->ap_fb[0] = fm1anx_dsp_sat(yl); fx->ap_fb[1] = fm1anx_dsp_sat(yr);
        l = yl; r = yr;
        break; }
    case FX_VAR_AUTOPAN: {
        /* XG auto pan: P1 LFO freq, P2 L/R depth, P3 F/R depth, P4 direction
           (0 L<->R, 1 L->R, 2 L<-R, 3 Lturn, 4 Rturn, 5 L/R) */
        float saw = fx->bl_saw[0] + (fx->bl_saw[1] - fx->bl_saw[0]) * u;
        float p;
        switch (fx->v_dir) {
        case 1:  p = saw; break;
        case 2:  p = -saw; break;
        case 3:  p = s0; break;
        case 4:  p = -s0; break;
        case 5:  p = s0 >= 0.f ? 1.f : -1.f; break;
        default: p = s0; break;
        }
        p *= fx->v_depth;
        float fr = fx->v_dir == 3 || fx->v_dir == 4 ? 1.f - fx->v_offset * 0.5f * (1.f - c0) : 1.f - fx->v_offset * 0.5f * (1.f - fabsf(c0));
        l = x * (1.f - p) * fr; r = x * (1.f + p) * fr;
        break; }
    case FX_VAR_ROTARY: case FX_VAR_DIST_ROT: {
        /* XG rotary speaker (single rotor): P1 LFO freq = rotation, P2 depth; Doppler (PM) + AM */
        float in = t == FX_VAR_DIST_ROT ? dist_block(fx, x, 0) : x;
        if (t == FX_VAR_ROTARY) {
            if (fx->v_hpf_k > 0.f) { fx->pre_hp[0] += (in - fx->pre_hp[0]) * fx->v_hpf_k; in -= fx->pre_hp[0]; }
            fx->dist_lp[0] += (in - fx->dist_lp[0]) * fx->v_lpf_k; in = fx->dist_lp[0];
        }
        ln_write(&fx->var_l, in);
        float dep = fx->v_depth * 0.0012f * sr, base = dep + 0.002f * sr;
        float tl = ln_readf(&fx->var_l, base + dep * s0), tr = ln_readf(&fx->var_l, base - dep * s0);
        float am = 0.35f * fx->v_depth;
        l = tl * (1.f + am * c0); r = tr * (1.f - am * c0);
        break; }
    case FX_VAR_PITCH: {
        /* pitch change: two taps with triangular crossfade (P1 pitch) */
        float ratio = fx->v_pratio, win = 0.03f * sr;      /* exp2(semis / 12), set with the effect */
        fx->pitch_ph += (1.f - ratio) / win; fx->pitch_ph -= floorf(fx->pitch_ph);
        ln_write(&fx->var_l, x);
        float p2 = fx->pitch_ph + 0.5f; p2 -= floorf(p2);
        float a = ln_readf(&fx->var_l, 2.f + fx->pitch_ph * win), b = ln_readf(&fx->var_l, 2.f + p2 * win);
        float wa = 1.f - fabsf(2.f * fx->pitch_ph - 1.f), wb = 1.f - fabsf(2.f * p2 - 1.f);
        l = r = a * wa + b * wb;
        break; }
    case FX_VAR_EXCITER: {
        /* Aural Exciter (Aphex, licensed into Yamaha's XG effects): P1 HPF cutoff, P2 drive, P3 mix level.
         * As the Aphex: a side chain high-passed at 12 dB/oct ("tune"), through a harmonics generator that is
         * nearly linear when quiet and adds 3rd (odd) and 2nd (even) harmonics as the level rises, high-passed
         * again (the even part's DC and the intermodulation below the tune frequency go), then mixed in low
         * under the full dry signal: presence and air more than loudness */
        float sc = bq_run(&fx->ex_hp, x), u = sc * fx->v_ex_drv, au = fabsf(u);
        float g = (fm1anx_dsp_soft(u) + 0.45f * u * au / (1.f + au)) * fx->v_ex_norm;
        fx->ex_lp += (g - fx->ex_lp) * fx->v_hpf_k;               /* first-order high pass after the generator */
        l = r = x + (g - fx->ex_lp) * fx->v_mix * 0.7f;
        break; }
    case FX_VAR_COMP: case FX_VAR_COMP_DIST: {
        /* XG compressor: P1 attack, P2 release, P3 threshold, P4 ratio, P5 output level */
        float a = fabsf(x);
        fx->env += (a - fx->env) * (a > fx->env ? fx->v_att : fx->v_rel);
        float g = 1.f;
        if (fx->env > fx->v_thr) g = powf(fx->env / fx->v_thr, 1.f / fx->v_ratio - 1.f);
        fx->comp_gain += (g - fx->comp_gain) * 0.01f;
        float y = x * fx->comp_gain * fx->v_makeup * fx->v_out;
        if (t == FX_VAR_COMP_DIST) y = dist_block(fx, y, 0);
        l = r = y;
        break; }
    case FX_VAR_WAH: case FX_VAR_WAH_DIST: {
        /* XG auto wah: P1 LFO freq, P2 depth, P3 cutoff offset, P4 resonance (Chamberlin, 2x) */
        float f = fx->bl_wah_f, q = 1.f / fx->v_q;
        for (int p = 0; p < 2; p++) {
            fx->wah_low += f * fx->wah_band;
            float hp = x - fx->wah_low - q * fx->wah_band;
            fx->wah_band = fm1anx_dsp_sat(fx->wah_band + f * hp);
        }
        float y = fx->wah_band;
        if (t == FX_VAR_WAH_DIST) y = dist_block(fx, y, 0);
        l = r = y;
        break; }
    case FX_VAR_DIST: case FX_VAR_OVERDRIVE: case FX_VAR_AMPSIM:
        l = dist_block(fx, xl, 0); r = dist_block(fx, xr, 1);
        break;
    default: break;
    }
    if (t == FX_VAR_EXCITER || t >= FX_VAR_DIST || t == FX_VAR_COMP_DIST || t == FX_VAR_WAH_DIST) {
        /* AC coupling after asymmetric clipping (~10 Hz) */
        float yl = l - fx->wet_dc[0][0] + 0.9987f * fx->wet_dc[0][1]; fx->wet_dc[0][0] = l; fx->wet_dc[0][1] = yl; l = yl;
        float yr = r - fx->wet_dc[1][0] + 0.9987f * fx->wet_dc[1][1]; fx->wet_dc[1][0] = r; fx->wet_dc[1][1] = yr; r = yr;
    }
    if (fx->v_eq_on) {                                                /* per-effect 2-band EQ (wet) */
        l = bq_run(&fx->v_eq[0][1], bq_run(&fx->v_eq[0][0], l));
        r = bq_run(&fx->v_eq[1][1], bq_run(&fx->v_eq[1][0], r));
    }
    /* Wet only. The caller mixes the original stereo channels once. */
    *ol = l;
    *or_ = r;
}

float fm1anx_fx_lfo_hz(int idx) { return k_xg_lfo[idx & 127]; }

/* derive the variation's working values from its XG parameter data */
static void var_apply(fm1anx_fx_t *fx)
{
    /* AN1x variation parameters (Data List), values as stored (2-byte, here up to 255):
       Chorus 1/2: Mod Freq, PM Depth 0-100, AM Type, Dly Offset 0-50.0 ms (0.1 ms)
       Flanger:    Mod Freq, Mod Depth 0-100, Dly Offset 0-15.5 ms (0.1 ms), FB Level -99..+99 (offset 99)
       Symphonic:  Mod Freq, Mod Depth 0-100, Dly Offset 0-45.0 ms
       Rotary:     Speed, Depth 0-100, HPF (thru-8 kHz), LPF (1 k-thru)
       Compressor: Attack 1-40 ms, Release 10-680 ms, Threshold -48..-6 dB, Ratio 1-20, Out Level 0-100
       Distortion / Overdrive: Drive 0-100, Mid Freq, Mid Gain, High Freq, High Gain, Out Level 0-100
       Other types: XG-style order (Phaser freq/depth/offset/FB, Auto Pan freq/LR/FR/direction, ...) */
    const uint8_t *p = fx->s.var_p;
    float sr = fx->sr;
    int t = fx->s.var_type;
    fx->v_rate = k_xg_lfo[p[0] & 0x7F];
    fx->v_depth = clampf(p[1] / 100.f, 0.f, 1.27f);
    fx->v_fb = 0.f; fx->v_dly = 0.f; fx->v_offset = 0.f; fx->v_eq_on = 0; fx->v_amp = 0;
    fx->v_stages = 8; fx->v_mix = 0.f; fx->v_semis = 0.f; fx->v_pratio = 1.f; fx->v_q = 1.f;
    fx->v_drive = 1.f; fx->v_edge = 0.6f; fx->v_out = 1.f;
    fx->v_hpf_k = 1.f - expf(-2.f * PI_F * 90.f / sr);
    fx->v_lpf_k = 1.f; fx->v_makeup = 1.f;
    for (int ch = 0; ch < 2; ch++) bq_set(&fx->v_deq[ch][0], 1, 1000.f, 0.f, 0.707f, sr);                  /* flat until a type sets it */
    for (int ch = 0; ch < 2; ch++) bq_set(&fx->v_deq[ch][1], 2, 6000.f, 0.f, 0.707f, sr);
    switch (t) {
    case FX_VAR_CHORUS1: case FX_VAR_CHORUS2:
        fx->v_dly = clampf(p[3] * 0.1f, 0.f, 50.f) * 0.001f * sr;          /* 0.1 ms steps */
        fx->v_fb = 0.f;
        fx->v_offset = (float)(p[2] & 0x0F);                               /* AM type (index) */
        break;
    case FX_VAR_FLANGER:
        fx->v_dly = clampf(p[2] * 0.1f, 0.f, 15.5f) * 0.001f * sr;
        /* AN1x Data List FLANGER1 P4 maps 0..198 to -99..+99. */
        fx->v_fb = clampf(((float)p[3] - 99.f) * 0.01f, -0.99f, 0.99f);
        fx->v_hpf_k = 1.f - expf(-2.f * PI_F * 25.f / sr);
        break;
    case FX_VAR_SYMPHONIC:
        fx->v_dly = clampf(p[2] * 0.1f, 0.f, 45.f) * 0.001f * sr;
        break;
    case FX_VAR_PHASER:
        fx->v_offset = (p[2] & 0x7F) / 127.f;
        fx->v_fb = clampf((float)((int)p[3] - 128) / 99.f, -0.99f, 0.99f) * 0.85f;
        break;
    case FX_VAR_AUTOPAN:
        fx->v_depth = (p[1] & 0x7F) / 127.f;
        fx->v_offset = (p[2] & 0x7F) / 127.f;
        fx->v_dir = p[3] > 5 ? 0 : p[3];
        break;
    case FX_VAR_ROTARY:
        fx->v_hpf_k = p[2] ? 1.f - expf(-2.f * PI_F * clampf(xg_freq(p[2]), 20.f, 8000.f) / sr) : 0.f;
        fx->v_lpf_k = (p[3] && p[3] < 60) ? 1.f - expf(-2.f * PI_F * clampf(xg_freq(p[3]), 1000.f, 18000.f) / sr) : 1.f;
        break;
    case FX_VAR_PITCH:
        fx->v_semis = (float)((int)(p[0] & 0x7F) - 24);                    /* estimate */
        fx->v_pratio = exp2f(fx->v_semis / 12.f);
        break;
    case FX_VAR_EXCITER:
        {
            float fc = clampf(xg_freq(p[0]), 500.f, 16000.f);
            fx->v_hpf_k = 1.f - expf(-2.f * PI_F * fc / sr);
            fx->v_drive = clampf(p[1] / 100.f, 0.f, 1.27f);
            fx->v_mix = clampf(p[2] / 100.f, 0.f, 1.27f);
            fx->v_ex_drv = 1.f + fx->v_drive * 14.f;               /* drive: how soon the harmonics come */
            fx->v_ex_norm = 1.f / sqrtf(fx->v_ex_drv);             /* the added level grows gently with drive */
            bq_set(&fx->ex_hp, 3, fc, 0.f, 0.707f, sr);
        }
        break;
    case FX_VAR_COMP: case FX_VAR_COMP_DIST: {
        static const float ratio[8] = { 1.0f, 1.5f, 2.0f, 3.0f, 5.0f, 7.0f, 10.0f, 20.0f };
        float att_ms = clampf(1.f + p[0] * 2.f, 1.f, 40.f), rel_ms = clampf(10.f * powf(1.32f, (float)(p[1] & 0x0F)), 10.f, 680.f);
        fx->v_att = 1.f - expf(-1.f / (att_ms * 0.001f * sr));
        fx->v_rel = 1.f - expf(-1.f / (rel_ms * 0.001f * sr));
        fx->v_thr = powf(10.f, clampf(-48.f + (float)p[2], -48.f, -6.f) / 20.f);   /* estimate: 0 = -48 dB */
        fx->v_ratio = ratio[p[3] & 7];
        fx->v_out = clampf((p[4] ? p[4] : 100) / 100.f, 0.f, 1.27f);
        fx->v_makeup = powf(0.5f / fx->v_thr, 1.f - 1.f / fx->v_ratio);
        if (t == FX_VAR_COMP_DIST) { fx->v_drive = 8.f; fx->v_lpf_k = 1.f - expf(-2.f * PI_F * 5000.f / sr); fx->v_out *= 0.5f; }
        break; }
    case FX_VAR_WAH: case FX_VAR_WAH_DIST:
        fx->v_depth = (p[1] & 0x7F) / 127.f;
        fx->v_cut = (p[2] & 0x7F) / 127.f;
        fx->v_q = p[3] >= 10 ? (p[3] & 0x7F) / 10.f : 2.f;
        if (t == FX_VAR_WAH_DIST) { fx->v_drive = 8.f; fx->v_lpf_k = 1.f - expf(-2.f * PI_F * 5000.f / sr); fx->v_out = 0.5f; }
        break;
    case FX_VAR_AMPSIM: {
        /* Data List p.6. Cabinet character is an estimate. */
        int amp = p[1] & 3;
        fx->v_amp = amp;
        fx->v_drive = 1.f + 40.f * clampf(p[0] * 0.01f, 0.f, 1.f);
        fx->v_edge = amp == 3 ? 0.2f : amp == 2 ? 0.45f : 0.7f;
        fx->v_lpf_k = p[2] >= 60 ? 1.f : 1.f - expf(-2.f * PI_F * xg_freq(p[2] < 34 ? 34 : p[2]) / sr);
        fx->v_out = clampf(p[3] * 0.01f, 0.f, 1.f) * 0.9f * fm1anx_dist_trim;
        if (amp) for (int ch = 0; ch < 2; ch++)
            bq_set(&fx->v_deq[ch][1], 2, amp == 1 ? 4000.f : 5500.f, amp == 1 ? -6.f : -3.f, 0.707f, sr);
        break; }
    case FX_VAR_DIST: case FX_VAR_OVERDRIVE: case FX_VAR_DIST_ROT: {
        float drive = clampf(p[0] / 100.f, 0.f, 1.f);
        fx->v_drive = t == FX_VAR_OVERDRIVE ? 1.f + drive * 12.f : 1.f + drive * 40.f;
        fx->v_edge = t == FX_VAR_OVERDRIVE ? 0.2f : 0.7f;
        float mf = xg_freq(p[1]), mg = clampf(p[2] - 64.f, -12.f, 12.f);
        float hf = xg_freq(p[3]), hg = clampf(p[4] - 64.f, -12.f, 12.f);
        for (int ch = 0; ch < 2; ch++) bq_set(&fx->v_deq[ch][0], 1, clampf(mf, 100.f, 10000.f), mg, 1.0f, sr);
        for (int ch = 0; ch < 2; ch++) bq_set(&fx->v_deq[ch][1], 2, clampf(hf, 500.f, 16000.f), hg, 0.707f, sr);
        fx->v_lpf_k = 1.f - expf(-2.f * PI_F * (t == FX_VAR_OVERDRIVE ? 4200.f : 9000.f) / sr);
        fx->v_out = clampf(p[5] / 100.f, 0.f, 1.f) * 0.9f * fm1anx_dist_trim;
        if (t == FX_VAR_DIST_ROT) { fx->v_rate = k_xg_lfo[40]; fx->v_depth = 0.8f; }
        break; }
    default: break;
    }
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
    if (s->dly_type == FX_DLY_LCR || s->dly_type == FX_DLY_LR) {
        /* Empirical offset and time scale from the recorded echo peaks.
         * Keep nominal times in the settings and round once per edit. */
        for (int i = 0; i < 4; i++)
            fx->dly_tap[i] = (uint32_t)(msamp(fx, s->dly_ms[i] * 1.00045f + 0.11f) + 0.5f);
    } else if (s->dly_type == FX_DLY_TEMPO) {
        tempo_taps(fx);
    } else if (s->dly_type == FX_DLY_ECHO || s->dly_type == FX_DLY_CROSS) {
        fx->dly_tap[0] = (uint32_t)msamp(fx, s->dly_ms[0]);
        fx->dly_tap[2] = (uint32_t)msamp(fx, s->dly_ms[2]);
    } else {
        static const float er1[12] = { 3, 7, 11, 13, 19, 23, 29, 31, 37, 43, 47, 53 };
        static const float er2[12] = { 5, 9, 15, 21, 27, 33, 41, 49, 57, 65, 73, 81 };
        const float *tp = s->dly_type == FX_DLY_ER1 ? er1 : er2;
        float span = s->dly_type >= FX_DLY_GATE ? 3.f : 1.f;
        for (int i = 0; i < 12; ++i)
            fx->dly_tap[i] = (uint32_t)msamp(fx, tp[i] * span);
    }
    if (fx->rev_built_type != s->rev_type || fx->rev_built_sr != fx->rsr) rev_build(fx);
    const rev_type_t *t = &k_rev[s->rev_type];
    float half = (k_dat[R_APA] + k_dat[R_DA1] + k_dat[R_APA2] + k_dat[R_DA2]) / 29761.f * fx->rev_size;
    /* Each branch applies decay twice, before and after the first delay. */
    fx->rev_decay = powf(10.f, -1.5f * half / clampf(s->rev_time, 0.2f, 30.f));
    if (fx->rev_decay > 0.97f) fx->rev_decay = 0.97f;
    fx->rev_damp_k = clampf(t->damp + (1.f - s->rev_damp) * 0.6f, 0.f, 0.9f);
    fx->rev_er_gain = t->er * (1.f - s->rev_er) * 2.f;
    fx->rev_diff_in = 0.5f + 0.25f * s->rev_diffusion;
    fx->rev_diff_tank = 0.5f + 0.2f * s->rev_diffusion;
    float sr = fx->rsr;
    /* Refresh predelay on every parameter edit, including same-type changes. */
    static const float ms[8] = { 7.f, 11.f, 17.f, 23.f, 31.f, 41.f, 53.f, 67.f };
    float k = fx->rev_size * 0.001f * sr, mx = (float)fx->rl[R_PRE].len - 2.f;
    fx->rev_pre = clampf((fx->s.rev_predelay_ms + t->pre) * 0.001f * sr, 1.f, (float)fx->rl[R_PRE].len - 2.f);
    fx->rev_mod_span = 16.f * (sr / 29761.f * fx->rev_size) / 1.6f;
    for (int i = 0; i < 8; ++i)
        fx->rev_early[i] = (uint16_t)clampf(fx->rev_pre + ms[i] * k, 1.f, mx);
    fx->k_rev_hg = 1.f - expf(-2.f * PI_F * s->rev_hpf_hz / sr);
    fx->k_rev_lg = 1.f - expf(-2.f * PI_F * clampf(s->rev_lpf_hz, 20.f, 0.45f * sr) / sr);
    for (int b = 0; b < 3; b++) fx->eq_on[b] = s->eq_g[b] > 0.05f || s->eq_g[b] < -0.05f;
    vop_compile_dattorro(fx);
    var_apply(fx);
}

/* Common Vari Param for factory Assign routes. Only change the live
 * coefficient. Keep effect memories and preset data intact. */
void fm1anx_fx_variation_control(fm1anx_fx_t *fx, float raw)
{
    int t = fx->s.var_type;
    if (t <= FX_VAR_ROTARY) {
        int index = (int)clampf(raw + 0.5f, 0.f, 127.f);
        fx->v_rate = k_xg_lfo[index];
    } else if (t >= FX_VAR_DIST && t <= FX_VAR_AMPSIM) {
        fx->v_drive = 1.f + clampf(raw * 0.01f, 0.f, 1.f) * (t == FX_VAR_OVERDRIVE ? 12.f : 40.f);
    }
}

void fm1anx_fx_set_var_drywet(fm1anx_fx_t *fx, float raw)
{
    /* Distortion, Overdrive and Amp Sim have a three-way switch. */
    if (fx->s.var_type >= FX_VAR_DIST && fx->s.var_type <= FX_VAR_AMPSIM) {
        fx->s.var_wet = raw < 63.5f ? 0.f : raw < 64.5f ? 0.5f : 1.f;
        return;
    }
    fx->s.var_wet = clampf((raw - 1.f) / 126.f, 0.f, 1.f);
}

void fm1anx_fx_init(fm1anx_fx_t *fx, float sample_rate)
{
    memset(fx, 0, sizeof *fx);
    fx->sr = sample_rate; fx->rsr = 0.5f * sample_rate;
    ln_init(&fx->var_l, fx->var_mem[0], FM1ANX_FX_VAR_LEN);
    ln_init(&fx->var_r, fx->var_mem[1], FM1ANX_FX_VAR_LEN);
    ln_init(&fx->dly_l, fx->dly_mem[0], FM1ANX_FX_DLY_LEN);
    ln_init(&fx->dly_r, fx->dly_mem[1], FM1ANX_FX_DLY_LEN);
    fm1anx_fx_settings_t *s = &fx->s;
    rom_init();
    fx->comp_gain = 1.f;
    s->var_type = FX_VAR_CHORUS1; s->var_wet = 0.f;
    { static const uint8_t ch1[4] = { 6, 54, 77, 106 }; memcpy(s->var_p, ch1, 4); }   /* chorus-like default */
    s->eq_f[0] = 200.f; s->eq_f[1] = 2000.f; s->eq_f[2] = 8000.f; s->eq_q = 1.f;
    s->dly_type = FX_DLY_LCR; s->dly_ms[0] = 250.f; s->dly_ms[1] = 375.f; s->dly_ms[2] = 500.f; s->dly_ms[3] = 500.f;
    s->dly_damp = 0.3f; s->dly_clevel = 0.5f;
    s->rev_type = FX_REV_HALL1; s->rev_time = 2.f; s->rev_damp = 0.5f; s->rev_diffusion = 1.f;
    s->rev_er = 0.5f; s->rev_hpf_hz = 20.f; s->rev_lpf_hz = 8000.f;
    fx->rev_built_type = -1;
    fm1anx_fx_apply(fx);
}

/* --- decode the AN1x common block ------------------------------------------------------- */
/* tempo delay: note values 1/32, 1/16T, 1/16, 1/8T, 1/16., 1/8, 1/4T, 1/8., 1/4, 1/2T, 1/4. (quarter notes) */
static float tempo_ms(int n, float bpm)
{
    static const float q[11] = { 0.125f, 0.16667f, 0.25f, 0.33333f, 0.375f, 0.5f, 0.66667f, 0.75f, 1.f, 1.33333f, 1.5f };
    float ms = q[n < 0 ? 0 : n > 10 ? 10 : n] * 60000.f / (bpm > 20.f ? bpm : 120.f);
    return ms > 740.f ? 740.f : ms;                       /* the line holds 0.75 s */
}
void fm1anx_fx_set_tempo(fm1anx_fx_t *fx, float bpm)
{
    if (bpm == fx->bpm) return;
    fx->bpm = bpm;
    if (fx->s.dly_type == FX_DLY_TEMPO) {
        fx->s.dly_ms[0] = tempo_ms(fx->s.dly_note, bpm);
        tempo_taps(fx);
    }
}

static inline int w14(const uint8_t *c, int o) { return (c[o] << 7) | c[o + 1]; }
static inline float lvl14(int v) { return clampf((float)(v >= 128 ? v - 128 : v - 64) / 64.f, -0.85f, 0.85f); }

void fm1anx_fx_from_patch(fm1anx_fx_t *fx, const an1x_voice_t *patch)
{
    const uint8_t *c = patch->common;
    fm1anx_fx_settings_t *s = &fx->s;
    /* variation: type 0x1A, P1..P6 as 2-byte values (MSB, LSB) from 0x1C. Stored as the full value;
       var_apply interprets them per type (AN1x Data List). */
    s->var_type = c[0x1A];
    memset(s->var_p, 0, sizeof s->var_p);
    for (int i = 0; i < 6; i++) { int v = (c[0x1C + 2 * i] << 7) | c[0x1D + 2 * i]; s->var_p[i] = (uint8_t)(v > 255 ? 255 : v); }
    /* EQ 0x28..0x2E: low f/g, mid f/g, mid Q, high f/g */
    s->eq_f[0] = xg_freq(c[0x28]); s->eq_g[0] = clampf((float)c[0x29] - 64.f, -12.f, 12.f);
    s->eq_f[1] = xg_freq(c[0x2A]); s->eq_g[1] = clampf((float)c[0x2B] - 64.f, -12.f, 12.f);
    s->eq_q    = clampf(c[0x2C] / 10.f, 0.5f, 12.f);
    s->eq_f[2] = xg_freq(c[0x2D]); s->eq_g[2] = clampf((float)c[0x2E] - 64.f, -12.f, 12.f);
    s->serial  = c[0x2F] == 0;                            /* Dly-Rev connection: 0 serial, 1 parallel */
    /* delay: type 0x30, return 0x31, P1..P4 14-bit at 0x32.., P5..P7 at 0x3A.. */
    s->dly_type = c[0x30];
    s->dly_return = c[0x31] / 127.f;
    int d[7];
    for (int i = 0; i < 7; i++) d[i] = w14(c, 0x32 + 2 * i);
    s->dly_damp = 0.3f; s->dly_clevel = 0.f; s->dly_fb2 = 0.f;
    switch (s->dly_type) {
    case FX_DLY_LCR: case FX_DLY_LR: {
        /* Data List: P4 is centre level on LCR, feedback time 2 on LR.
         * Time zero represents the first 0.1 ms step. */
        int lcr = s->dly_type == FX_DLY_LCR;
        for (int i = 0; i < (lcr ? 3 : 4); ++i)
            s->dly_ms[i] = (d[i] + 1) * 0.1f;
        if (lcr) {
            s->dly_ms[3] = s->dly_ms[2];
            s->dly_clevel = clampf(d[3] * 0.01f, 0.f, 1.f);
        }
        s->dly_fb = clampf((d[4] - 99) * 0.01f, -0.99f, 0.99f);
        fx->dly_hp_k = d[5] ? 1.f - expf(-2.f * PI_F * xg_freq(d[5]) / fx->sr) : 0.f;
        fx->dly_lp_k = d[6] >= 34 && d[6] < 60 ? 1.f - expf(-2.f * PI_F * xg_freq(d[6]) / fx->sr) : 0.f;
        break; }
    case FX_DLY_ECHO: case FX_DLY_CROSS:                  /* L dly, L FB, R dly, R FB */
        s->dly_ms[0] = d[0] * 0.1f; s->dly_fb = lvl14(d[1]);
        s->dly_ms[2] = d[2] * 0.1f; s->dly_fb2 = lvl14(d[3]);
        break;
    case FX_DLY_TEMPO:                                    /* note value (on the voice tempo), FB level */
        s->dly_note = d[0] < 11 ? d[0] : 10;
        s->dly_ms[0] = tempo_ms(s->dly_note, fx->bpm); s->dly_fb = lvl14(d[1]);
        break;
    default: break;
    }
    {   /* Legacy damping for other delay modes */
        int hd = s->dly_type == FX_DLY_TEMPO ? d[2]
               : (s->dly_type == FX_DLY_ECHO || s->dly_type == FX_DLY_CROSS) ? d[4] : 0;
        if (hd >= 1 && hd <= 10) s->dly_damp = clampf(0.95f - (float)hd * 0.095f, 0.f, 0.9f);
    }
    /* reverb: type 0x40, return 0x41, then time, high damp, diffusion, init delay, Er:Rev, HPF, LPF */
    s->rev_type = c[0x40];
    s->rev_return = c[0x41] / 127.f;
    s->rev_time = fm1anx_fx_rev_tenths(c[0x43]) * 0.1f;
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
    uint32_t inc = (uint32_t)(fx->v_rate / fx->sr * 4294967296.f) * (uint32_t)n;
    fx->bl_s0[0] = rom_sin(fx->lfo_ph); fx->bl_c0[0] = rom_sin(fx->lfo_ph + 0x40000000u);
    fx->bl_saw[0] = (float)(int32_t)fx->lfo_ph * (1.f / 2147483648.f);
    fx->bl_rev[0] = rom_sin((uint32_t)(fx->rev_lfo * 4294967296.f));
    fx->lfo_ph += inc;
    fx->rev_lfo += (float)n / fx->sr; fx->rev_lfo -= floorf(fx->rev_lfo);
    fx->bl_s0[1] = rom_sin(fx->lfo_ph); fx->bl_c0[1] = rom_sin(fx->lfo_ph + 0x40000000u);
    fx->bl_saw[1] = (float)(int32_t)fx->lfo_ph * (1.f / 2147483648.f);
    if (fx->bl_saw[1] < fx->bl_saw[0] - 1.f) fx->bl_saw[0] = fx->bl_saw[1];      /* no ramp across the wrap */
    fx->bl_rev[1] = rom_sin((uint32_t)(fx->rev_lfo * 4294967296.f));
    if (s->var_type == FX_VAR_PHASER) {                  /* stereo phaser: L and R 90 deg apart */
        for (int ch = 0; ch < 2; ch++) {
            float m = ch ? fx->bl_c0[0] : fx->bl_s0[0];
            float f = 100.f * exp2f(5.f * clampf(fx->v_offset + 0.5f * fx->v_depth * m, 0.f, 1.f));
            float tn = tanf(PI_F * f / fx->sr); fx->bl_phc[ch] = (tn - 1.f) / (tn + 1.f);
        }
    }
    if (s->var_type == FX_VAR_WAH || s->var_type == FX_VAR_WAH_DIST) {
        float sweep = clampf(fx->v_cut + 0.5f * fx->v_depth * fx->bl_s0[0] + 2.f * fx->env, 0.f, 1.f);
        float fc = 250.f * exp2f(3.5f * sweep);
        fx->bl_wah_f = 2.f * sinf(PI_F * fc / (2.f * fx->sr));
    }
}

/* Denormal guard: decaying float states would otherwise end in subnormals, which
 * are very slow on many CPUs. Flushed once per block, independent of FPU mode. */
static inline void dn(float *x, int n) { for (int i = 0; i < n; i++) if (fabsf(x[i]) < 1e-15f) x[i] = 0.f; }
static void flush_denormals(fm1anx_fx_t *fx)
{
    if (fx->s.var_type == FX_VAR_PHASER) {
        dn(fx->ap[0], 16); dn(fx->ap[1], 16); dn(fx->ap_fb, 2);
    }
    dn(&fx->wah_low, 1); dn(&fx->wah_band, 1); dn(&fx->env, 1);
    dn(&fx->ex_lp, 1); dn(&fx->ex_hp.z1, 2); dn(fx->pre_hp, 2); dn(fx->dist_lp, 2); dn(&fx->wet_dc[0][0], 4);
    if (fx->v_eq_on) for (int c = 0; c < 2; c++) for (int k = 0; k < 2; k++) { dn(&fx->v_eq[c][k].z1, 1); dn(&fx->v_eq[c][k].z2, 1); }
    if (fx->s.var_type >= FX_VAR_DIST) for (int c = 0; c < 2; c++) for (int k = 0; k < 2; k++) { dn(&fx->v_deq[c][k].z1, 1); dn(&fx->v_deq[c][k].z2, 1); }
    for (int k = 0; k < 3; k++) if (fx->eq_on[k]) for (int c = 0; c < 2; c++) { dn(&fx->eq[c][k].z1, 1); dn(&fx->eq[c][k].z2, 1); }
    if (fx->s.dly_return > 0.f) { dn(fx->dly_hp, 2); dn(fx->dly_lp, 2); }
    if (fx->s.rev_return <= 0.f) return;
    dn(fx->vstate, 8);
}

/* the per-sample part of the effects (in RAM on the device: FM1ANX_HOT) */
FM1ANX_HOT static void fx_loop(fm1anx_fx_t *fx, const float *inl, const float *inr, float *outl, float *outr, int n)
{
    fm1anx_fx_settings_t *s = &fx->s;
    float du = 1.f / (float)n;
#if !defined(FM1ANX_FX_TRACE) || defined(TRACE_EXTRA_HEADROOM)
    /* 2.5.7 trial. Extra guard bit on sends, reciprocal gain at returns. */
    const float dsend = .25f, dreturn = 4.f, rsend = .0625f, rreturn = 6.f;
#else
    /* Offline 2.5.6 reference. */
    const float dsend = .5f, dreturn = 2.f, rsend = .125f, rreturn = 3.f;
#endif
    float T[3][VOP_MAX_PASS]; uint8_t step[2 * VOP_MAX_PASS]; int ns = 0;   /* this block's reverb steps */
    for (int i = 0; i < n; i++) {
        float l, r, u = (float)i * du;
        /* Independent transfer into the effects processor. Preserve the
         * nominal drive level. Only the delay buffers use narrow storage. */
        float xl = fm1anx_bus24(inl[i]), xr = fm1anx_bus24(inr[i]);
        trace_pair(INPUT, inl[i], inr[i]);
        trace_pair(BUS, xl, xr);
        if (s->var_wet > 0.f) {                       /* stereo drive inserts, shared mid for modulation effects */
            float w = s->var_wet, wl, wr;
            var_process(fx, xl, xr, &wl, &wr, u);
            l = xl * (1.f - w) + wl * w; r = xr * (1.f - w) + wr * w;
        } else { l = xl; r = xr; }
        trace_pair(VARIATION, l, r);
        for (int b = 0; b < 3; b++) {
            if (fx->eq_on[b]) { l = bq_run(&fx->eq[0][b], l); r = bq_run(&fx->eq[1][b], r); }
            trace_pair(LOW_EQ + b, l, r);
        }
        float dl = 0, dr = 0;
        /* Reserve headroom in the 16-bit delay and reverb lines.
         * Restore their nominal gain at the returns. Keep the dry bus
         * and the level into drive/amp simulation unchanged. */
        if (s->dly_return > 0.f) {
            dly_process(fx, l * dsend, r * dsend, &dl, &dr);
            dl *= dreturn; dr *= dreturn;
        }
        if (s->rev_return > 0.f) {                    /* at half rate: two samples in, one step, outputs interpolated */
            float rin = 0.5f * (l + r);
            if (s->serial) rin += 0.5f * (dl + dr) * s->dly_return;
            fx->rev_in += rin * rsend;
            if ((fx->rev_ph ^= 1) == 0) {                /* a reverb step: its input and LFO position, run below */
                step[i] = 1; T[VR_IN][ns] = fx->rev_in;
                T[VR_MOD][ns] = fx->rev_mod_span * (fx->bl_rev[0] + (fx->bl_rev[1] - fx->bl_rev[0]) * u);
                T[VR_X][ns] = 0.f; ns++;
                fx->rev_in = 0.f;
            } else step[i] = 0;
        }
        /* Digital return mix. PCM conversion belongs to the platform output. */
        outl[i] = l + dl * s->dly_return; outr[i] = r + dr * s->dly_return;   /* the reverb comes in after its pass */
        trace_pair(DELAY, dl * s->dly_return, dr * s->dly_return);
    }
    float ol[VOP_MAX_PASS], orr[VOP_MAX_PASS];
    for (int k = 0; k < ns; ) {                            /* the reverb program, a pass of steps at a time */
        int nb = ns - k < fx->vop_chunk ? ns - k : fx->vop_chunk;
        float P[VR_N][VOP_B];
        for (int q = 0; q < nb; q++) { P[VR_IN][q] = T[VR_IN][k + q]; P[VR_MOD][q] = T[VR_MOD][k + q]; P[VR_X][q] = 0.f; }
        vop_run(fx, P, nb);
        for (int q = 0; q < nb; q++) { ol[k + q] = P[VR_OL][q]; orr[k + q] = P[VR_OR][q]; }
        k += nb;
    }
    for (int i = 0, k = 0; i < n; i++) {
        float rl = 0, rr = 0;
        if (s->rev_return > 0.f) {                        /* half rate: outputs interpolated between steps */
            if (step[i]) {
                float nl = ol[k], nr = orr[k]; k++;
                fx->rev_mid[0] = 0.5f * (fx->rev_out[0] + nl); fx->rev_mid[1] = 0.5f * (fx->rev_out[1] + nr);
                fx->rev_out[0] = nl; fx->rev_out[1] = nr;
                rl = fx->rev_mid[0]; rr = fx->rev_mid[1];
            } else { rl = fx->rev_out[0]; rr = fx->rev_out[1]; }
        }
        float sum_l = outl[i] + rl * s->rev_return * rreturn;
        float sum_r = outr[i] + rr * s->rev_return * rreturn;
        trace_pair(REVERB, rl * s->rev_return * rreturn, rr * s->rev_return * rreturn);
        trace_pair(SUM, sum_l, sum_r);
        outl[i] = fm1anx_dsp_knee(sum_l, 0.75f, 1.09f) * 0.92f;
        outr[i] = fm1anx_dsp_knee(sum_r, 0.75f, 1.09f) * 0.92f;
        trace_pair(OUTPUT, outl[i], outr[i]);
    }
}

void fm1anx_fx_process_stereo(fm1anx_fx_t *fx, const float *inl, const float *inr, float *outl, float *outr, int n)
{
    trace_begin(fx);
    flush_denormals(fx);
    block_lfos(fx, n);
    FM1ANX_FAR(fx_loop)(fx, inl, inr, outl, outr, n);
}

void fm1anx_fx_process(fm1anx_fx_t *fx, const float *in, float *outl, float *outr, int n)
{
    float tmp[64];
    while (n > 0) {
        int m = n < 64 ? n : 64;
        memcpy(tmp, in, sizeof(float) * (size_t)m);
        fm1anx_fx_process_stereo(fx, tmp, tmp, outl, outr, m);
        in += m; outl += m; outr += m; n -= m;
    }
}

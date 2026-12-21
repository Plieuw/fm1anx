/* Oscillator test: polyBLEP saw/pulse, hard sync, FM through zero.
 * Includes the engine source to reach its static oscillator functions.
 * Checks: finite output, no DC, amplitude in range, and for saw/pulse the (era-level, bounded)
 * aliasing below 16 kHz via a direct DFT on non-harmonic bins.
 */
#include <math.h>
#include "../firmware/engine/fm1anx_engine.c"
#include <stdio.h>

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

#define N 16384
static float y[N];

static void run(int wave, float hz, float pw, float sync_ratio, float fm_index)
{
    const float sr = 48000.f, isr = 1.f / sr;
    fm1anx_osc_t o, m; memset(&o, 0, sizeof o); memset(&m, 0, sizeof m);
    wave_desc_t w = wave_desc(wave, pw), wm = wave_desc(0, 0.5f);
    int32_t inc = hz_inc(hz * (sync_ratio > 0 ? sync_ratio : 1.f), isr), incm = hz_inc(hz, isr), inc2 = incm;
    o.prev = o.p2 = wave_value(&w, 0); m.prev = m.p2 = wave_value(&wm, 0);
    float last = 0.f;
    for (int i = -4800; i < N; i++) {
        float s2 = osc_tick(&m, &wm, inc2, 1.f / (float)inc2, 0);
        int32_t i1 = inc;
        if (fm_index != 0) i1 = (int32_t)clampf((float)inc + fm_index * (float)inc2 * last, -1932735283.f, 1932735283.f);
        last = s2;
        float v = osc_tick(&o, &w, i1, i1 ? 1.f / fabsf((float)i1) : 0.f, sync_ratio > 0 ? incm : 0);
        if (i >= 0) y[i] = v;
    }
}

static double alias_db(float hz)           /* worst non-harmonic bin below 16 kHz vs strongest */
{
    double peak = 0, worst = 0;
    for (int k = 4; k < N / 2; k += 1) {
        double f = (double)k * 48000.0 / N;
        if (f > 16000) break;
        double re = 0, im = 0;
        for (int n = 0; n < N; n += 1) {
            double win = 0.5 - 0.5 * cos(2 * M_PI * n / N);
            re += y[n] * win * cos(2 * M_PI * k * n / N); im -= y[n] * win * sin(2 * M_PI * k * n / N);
        }
        double mag = sqrt(re * re + im * im);
        double h = f / hz, dist = fabs(h - floor(h + 0.5)) * hz;
        if (dist < 40) { if (mag > peak) peak = mag; } else if (mag > worst) worst = mag;
    }
    return 20 * log10(worst / peak + 1e-30);
}

static void stats_dc(const char *name, float lo, float hi, double dc_max)
{
    double mean = 0; float mn = 1e9f, mx = -1e9f; int finite = 1;
    for (int i = 0; i < N; i++) { if (!isfinite(y[i])) finite = 0; mean += y[i]; if (y[i] < mn) mn = y[i]; if (y[i] > mx) mx = y[i]; }
    mean /= N;
    printf("%-26s min %+.2f max %+.2f mean %+.4f\n", name, mn, mx, mean);
    CHECK(finite, "%s not finite", name);
    CHECK(fabs(mean) < dc_max, "%s DC %.4f", name, mean);
    CHECK(mn > lo && mx < hi, "%s out of range", name);
}

/* a synced or FM'd wave has DC of its own (the voice's DC cut after the mixer takes it, as AC coupling did) */
static void stats(const char *name, float lo, float hi) { stats_dc(name, lo, hi, 0.03); }
static void stats_mod(const char *name, float lo, float hi) { stats_dc(name, lo, hi, 0.35); }

/* Exact A/B of the shared scene cache against re-deriving on every block.
 * The patch is synthetic: no external voice files. Test both rate changes
 * and live edits, including the two fixed layers, matrix and overrides. */
static void test_scene_cache(void)
{
    enum { BLOCKS = 450 };
    static float expected[BLOCKS][2][FM1ANX_BLOCK];
    static fm1anx_engine_t e;
    an1x_voice_t p;
    float l[FM1ANX_BLOCK], r[FM1ANX_BLOCK];
    for (int mode = 0; mode < 3; mode++) {
        for (int pass = 0; pass < 2; pass++) {
            memset(&p, 0, sizeof p);
            for (int s = 0; s < 2; s++) {
                uint8_t *v = p.scene[s];
                v[AN1X_S_PEG_DEPTH] = v[AN1X_S_PEG_DECAY] = 64;
                v[AN1X_S_SYNC_DEPTH] = v[AN1X_S_SYNC_PITCH] = v[AN1X_S_FM_DEPTH] = 64;
                v[AN1X_S_VCO1 + AN1X_VCO_PITCH] = v[AN1X_S_VCO2 + AN1X_VCO_PITCH] = 64;
                v[AN1X_S_VCO1 + AN1X_VCO_FINE] = v[AN1X_S_VCO2 + AN1X_VCO_FINE] = 64;
                v[AN1X_S_VCO1 + AN1X_VCO_EDGE] = v[AN1X_S_VCO2 + AN1X_VCO_EDGE] = 127;
                v[AN1X_S_VCO1 + AN1X_VCO_PWM_DEPTH] = v[AN1X_S_VCO2 + AN1X_VCO_PWM_DEPTH] = 64;
                v[AN1X_S_VCO1 + AN1X_VCO_PMOD_MSB] = v[AN1X_S_VCO2 + AN1X_VCO_PMOD_MSB] = 1;
                v[AN1X_S_VCO1 + AN1X_VCO_PW] = v[AN1X_S_VCO2 + AN1X_VCO_PW] = 64;
                v[AN1X_S_VCO1_LEVEL] = 100;
                v[AN1X_S_VCO2_LEVEL] = 40;
                v[AN1X_S_VCF_CUTOFF] = s ? 65 : 105;
                v[AN1X_S_RESONANCE] = 25;
                v[AN1X_S_FEG_DEPTH] = 1;
                v[AN1X_S_FEG_VEL] = v[AN1X_S_VCF_KEYTRK] = v[AN1X_S_VCF_MOD] = 64;
                v[AN1X_S_AEG_D] = 64; v[AN1X_S_AEG_S] = 127; v[AN1X_S_AEG_R] = 40;
                v[AN1X_S_VCA_VOLUME] = 100; v[AN1X_S_AEG_VEL] = v[AN1X_S_VCA_MOD] = 64;
            }
            fm1anx_init(&e, mode == 1 ? 44100.f : 48000.f, 10);
            fm1anx_set_patch(&e, &p);
            e.layer_mode = mode == 0 ? FM1ANX_LAYER_SINGLE : mode == 1 ? FM1ANX_LAYER_DUAL : FM1ANX_LAYER_SPLIT;
            fm1anx_note_on(&e, 48, 100);
            fm1anx_note_on(&e, 72, 90);
            for (int b = 0; b < BLOCKS; b++) {
                if (b >= 60 && b <= 120) fm1anx_set_morph(&e, (float)(b - 60) / 60.f);
                if (b == 160) p.scene[1][AN1X_S_VCF_CUTOFF] = 85;
                if (b == 200) e.mod[AN1X_S_VCF_CUTOFF] = 15.f;
                if (b == 240) e.over[AN1X_S_VCO1_LEVEL] = 75;
                if (b == 280) { e.nvmod = 1; e.vmod[0] = (fm1anx_vmod_t){ AN1X_S_VCF_CUTOFF, FM1ANX_VSRC_VEL, 10.f }; }
                if (b == 320) fm1anx_vol_db = 0.5f;
                if (b == 360) fm1anx_set_morph(&e, 0.f);
                if (b == 400) fm1anx_note_off(&e, 48);
                if (!pass) g_bvalid = 0; /* reference: always derive */
                fm1anx_render_stereo(&e, l, r, FM1ANX_BLOCK);
                if (!pass) {
                    memcpy(expected[b][0], l, sizeof l);
                    memcpy(expected[b][1], r, sizeof r);
                } else if (memcmp(expected[b][0], l, sizeof l) || memcmp(expected[b][1], r, sizeof r)) {
                    CHECK(0, "scene cache changed audio: mode %d block %d", mode, b);
                    break;
                }
            }
            fm1anx_vol_db = 0.375f;
        }
    }
}

int main(void)
{
    bl_init();
    test_scene_cache();
    /* 1997-DSP aliasing on purpose (AN1x: ~-60 dB on a C4 saw): bounded, not absent.
     * 1510 Hz is not a divisor of 48 kHz, so the aliases do not fall on harmonics. */
    run(0, 1510.f, 0.5f, 0, 0);    stats("saw 1510 Hz", -1.3f, 1.3f);
    double a = alias_db(1510.f);   printf("   alias below 16 kHz: %.0f dB\n", a); CHECK(a < -30 && a > -90, "saw aliasing %.0f dB", a);
    run(1, 1510.f, 0.3f, 0, 0);    stats("pulse 30% 1510 Hz", -1.3f, 1.9f);
    a = alias_db(1510.f);          printf("   alias below 16 kHz: %.0f dB\n", a); CHECK(a < -30 && a > -90, "pulse aliasing %.0f dB", a);
    run(0, 440.f, 0.5f, 2.37f, 0); stats_mod("hard sync saw x2.37", -1.6f, 1.6f);
    run(0, 220.f, 0.5f, 0, 6.f);   stats_mod("FM through zero, I=6", -2.f, 2.f);
    run(0, 220.f, 0.5f, 3.1f, 6.f);stats_mod("sync + FM through zero", -3.f, 3.f);
    run(0, 220.f, 0.5f, 3.1f, -6.f);stats_mod("sync + FM thru zero, I<0", -3.f, 3.f);
    printf(fails ? "%d FAILED\n" : "all oscillator tests passed\n", fails);
    return fails != 0;
}

/* Oscillator test: BLIT-SWS saw/pulse, hard sync, FM through zero.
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
    o.acc = wave_value(&w, 0);
    float last = 0.f;
    for (int i = -4800; i < N; i++) {
        uint32_t om = m.phase; m.phase += (uint32_t)inc2; bl_events(&m, &wm, om, inc2);
        float s2 = bl_out(&m, &wm, inc2);
        int32_t i1 = inc;
        if (fm_index != 0) i1 = (int32_t)clampf((float)inc + fm_index * (float)inc2 * last, -1932735283.f, 1932735283.f);
        last = s2;
        uint32_t o1 = o.phase; int syn = 0;
        if (sync_ratio > 0) {
            uint32_t pm = o.phase_m; o.phase_m += (uint32_t)incm;
            if (o.phase_m < pm) {
                float fa = (float)o.phase_m / (float)(uint32_t)incm;
                uint32_t pre = o1 + (uint32_t)((float)i1 * (1.f - fa));
                int32_t after = (int32_t)((float)i1 * fa);
                bl_events(&o, &w, o1, i1 - after);
                bl_impulse(&o, wave_value(&w, 0) - wave_value(&w, pre), fa);
                o.phase = (uint32_t)after; bl_events(&o, &w, 0u, after); syn = 1;
            }
        }
        if (!syn) { o.phase += (uint32_t)i1; bl_events(&o, &w, o1, i1); }
        float v = bl_out(&o, &w, i1);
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

static void stats(const char *name, float lo, float hi)
{
    double mean = 0; float mn = 1e9f, mx = -1e9f; int finite = 1;
    for (int i = 0; i < N; i++) { if (!isfinite(y[i])) finite = 0; mean += y[i]; if (y[i] < mn) mn = y[i]; if (y[i] > mx) mx = y[i]; }
    mean /= N;
    printf("%-26s min %+.2f max %+.2f mean %+.4f\n", name, mn, mx, mean);
    CHECK(finite, "%s not finite", name);
    CHECK(fabs(mean) < 0.03, "%s DC %.4f", name, mean);
    CHECK(mn > lo && mx < hi, "%s out of range", name);
}

int main(void)
{
    bl_init();
    /* 1997-DSP aliasing on purpose (AN1x: ~-60 dB on a C4 saw): bounded, not absent.
     * 1510 Hz is not a divisor of 48 kHz, so the aliases do not fall on harmonics. */
    run(0, 1510.f, 0.5f, 0, 0);    stats("saw 1510 Hz", -1.3f, 1.3f);
    double a = alias_db(1510.f);   printf("   alias below 16 kHz: %.0f dB\n", a); CHECK(a < -30 && a > -90, "saw aliasing %.0f dB", a);
    run(1, 1510.f, 0.3f, 0, 0);    stats("pulse 30% 1510 Hz", -1.3f, 1.9f);
    a = alias_db(1510.f);          printf("   alias below 16 kHz: %.0f dB\n", a); CHECK(a < -30 && a > -90, "pulse aliasing %.0f dB", a);
    run(0, 440.f, 0.5f, 2.37f, 0); stats("hard sync saw x2.37", -1.6f, 1.6f);
    run(0, 220.f, 0.5f, 0, 6.f);   stats("FM through zero, I=6", -2.f, 2.f);
    run(0, 220.f, 0.5f, 3.1f, 6.f);stats("sync + FM through zero", -3.f, 3.f);
    run(0, 220.f, 0.5f, 3.1f, -6.f);stats("sync + FM thru zero, I<0", -3.f, 3.f);
    printf(fails ? "%d FAILED\n" : "all oscillator tests passed\n", fails);
    return fails != 0;
}

/* Original synthetic test signals. Exercise the DSP primitives and the
 * real post-MASTER PCM conversion, independently of hardware and patches. */
#include <math.h>
#include <stdio.h>
#include "../firmware/engine/fm1anx_engine.c"

static int fails;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, msg); fails++; } } while (0)

static void output_test(void)
{
    float prev = -1.f;
    for (int i = -8000; i <= 8000; i++) {
        float x = i * 0.001f;
        float y = fm1anx_output_sample(x);
        CHECK(y >= prev && y > -1.f && y < 1.f, "monotonic bounded overload");
        CHECK(y == -fm1anx_output_sample(-x), "symmetric output");
        if (fabsf(x) <= 0.9f) CHECK(y == x, "nominal level remains linear");
        int32_t pcm = fm1anx_pcm24(y);
        CHECK(pcm >= -8388608 && pcm <= 8388607, "24-bit range");
        prev = y;
    }
    CHECK(fm1anx_pcm24(2.f) == 8388607 && fm1anx_pcm24(-2.f) == -8388608, "hard PCM boundary");
    CHECK(fm1anx_pcm24(NAN) == 0 && fm1anx_output_sample(NAN) == 0.f, "NaN guard");
    CHECK(isfinite(fm1anx_output_sample(INFINITY)) && isfinite(fm1anx_output_sample(-INFINITY)), "infinite input guard");
    CHECK(fm1anx_pcm24(fm1anx_output_sample(0.25f * 2.f)) == 4194303, "normal max-MASTER gain");
    CHECK(fm1anx_pcm24(fm1anx_output_sample(0.9f * 2.f)) < 8388607, "hot max-MASTER gain");
    printf("output: at master max, 0.25 -> %.5f, 0.90 -> %.5f; PCM always in range\n",
           (double)fm1anx_output_sample(0.25f * 2.f), (double)fm1anx_output_sample(0.9f * 2.f));
}

static void filter_test(void)
{
    /* Hot oscillators, resonance extremes and cutoff extremes at both rates.
     * Exercise every family, including the inactive coefficients being zero. */
    const float rates[] = {44100.f, 48000.f};
    const float res[] = {-0.12f, 0.f, 0.5f, 1.f};
    float peak = 0.f;
    for (int s = 0; s < 2; s++) for (int t = 0; t < 6; t++) {
        for (int q = 0; q < 4; q++) {
            fm1anx_vcf_t v = {0};
            for (int b = 0; b < 240; b++) {
                float fc = 8.f * exp2f((float)b / 239.f * 11.f);
                vcf_coef_t c = vcf_coefs(fc, res[q], rates[s], t);
                CHECK(t <= 1 ? c.f == 0.f && c.q == 0.f : c.g == 0.f && c.k == 0.f,
                      "only active coefficient family");
                for (int i = 0; i < 32; i++) {
                    float x = ((float)((b * 32 + i) % 97) / 48.f - 1.f) * 3.f;
                    float y = vcf_tick(&v, x, &c, t);
                    if (!isfinite(y) || fabsf(y) > 40.f) {
                        CHECK(0, "filter output unstable");
                        return;
                    }
                    if (fabsf(y) > peak) peak = fabsf(y);
                }
            }
        }
    }
    printf("all six VCF types: hot-input sweep finite (largest internal peak %.3f)\n", (double)peak);
}

/* Model the real external feedback path using a controlled sine input.
 * At strong VCA feedback and max resonance, saturation should suppress the
 * unwanted resonant loop; at zero external feedback the response is exact. */
static double feedback_rms(float res, float feedback, int driven)
{
    fm1anx_vcf_t v = {0}; vcf_coef_t c = vcf_coefs(1000.f, res, 44100.f, 0);
    float last = 0.f, dx = 0.f, dy = 0.f; double sum = 0.;
    for (int i = 0; i < 44100; i++) {
        float in = 0.6f * sinf(i * (2.f * PI_F * 261.63f / 44100.f)) + last * feedback;
        float raw = in - dx + 0.9987f * dy; dx = in; dy = raw;
        float mix = fm1anx_dsp_knee(raw, 6.f, 10.f);
        last = driven ? vcf_feedback_tick(&v, mix, &c, 0, clampf((feedback - 0.6f) * 2.5f, 0.f, 1.f)) : vcf_tick(&v, mix * 0.8f, &c, 0);
        if (i >= 22050) sum += (double)last * last;
    }
    return sqrt(sum / 22050.);
}
static void feedback_test(void)
{
    double before = feedback_rms(1.f, 105.f * 1.2f / 127.f, 0), after = feedback_rms(1.f, 105.f * 1.2f / 127.f, 1);
    printf("VCF +102/VCA feedback 105: internal rms %.3f -> %.3f\n", before, after);
    CHECK(after < before * 0.7 && after > 0.5, "resonant feedback suppression without muting");
    CHECK(feedback_rms(1.f, 0.f, 0) == feedback_rms(1.f, 0.f, 1), "no external feedback: unchanged");
    CHECK(feedback_rms(0.f, 1.2f, 0) == feedback_rms(0.f, 1.2f, 1), "no resonance: unchanged");
}

static void envelope_timing(void)
{
    for (int v = 0; v < 128; v++) {
        int expected = (int)(13.5 + 241.0 * pow((double)v / 127., .7));
        CHECK(env_code((float)v) == expected, "H8 rate rounding");
        if (v) for (int a = 0; a <= 1; a++)
            CHECK(segment_seconds(v, a) > segment_seconds(v-1, a), "increasing EG time");
    }
    for (int sr = 44100; sr <= 48000; sr += 3900) {
        float s[AN1X_SCENE_SIZE] = {0};
        for (int j = 0; j < 2; j++) {
            int base = j ? AN1X_S_AEG_A : AN1X_S_FEG_A;
            s[base] = 127; s[base+1] = 92; s[base+3] = 127;
            eg_coef_t c = eg_coefs(s, base, sr);
            fm1anx_env_t g = {0}; g.stage = 1;
            for (int n = 0; n < 3*sr; n += 32)
                eg_block(&g, &c, 3*sr - n < 32 ? 3*sr - n : 32);
            CHECK(g.stage == 1 && fabsf(g.level - .69f) < .003f, "attack 127 at three seconds");
            g.stage = 2; g.level = 1.f;
            eg_block(&g, &c, sr*4/5);
            CHECK(fabsf(g.level - .36787944f) < .001f, "decay 92 time constant");
            g.stage = 4; g.level = 1.f;
            eg_block(&g, &c, sr*106/10);
            CHECK(fabsf(g.level - .36787944f) < .001f, "release 127 time constant");
            s[base] = 0; c = eg_coefs(s, base, sr);
            g.stage = 1; g.level = 0.f;
            int n = 0; while (n < 32 && g.stage == 1) { eg_tick(&g, &c); n++; }
            CHECK(n >= 11 && n <= 13 && g.stage == 2, "fast attack crosses target");
        }
    }
}

int main(void)
{
    envelope_timing();
    eg_coef_t c = {0.25f, 0.05f, 0.2f, 0.1f};
    fm1anx_env_t sample = {0}, block = {0};
    sample.stage = block.stage = 1;
    for (int i = 0; i < 32; i++) eg_tick(&sample, &c);
    eg_block(&block, &c, 32);
    CHECK(sample.stage == 2 && sample.level < 1.f && fabsf(sample.level-block.level) < 0.00001f, "attack crosses target into decay");
    sample.stage = block.stage = 4;
    for (int i = 0; i < 96; i++) eg_tick(&sample, &c);
    eg_block(&block, &c, 96);
    CHECK(sample.stage == 0 && block.stage == 0, "release ends on both envelope paths");
    output_test();
    filter_test();
    feedback_test();
    if (!fails) puts("all DSP block tests passed");
    return fails != 0;
}

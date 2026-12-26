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

/* Coherent 44.1 kHz oscillator measurement: the fundamental is an exact
 * odd FFT bin, so foldback products do not hide under window leakage.
 * The existing three-tap oscillator lift is included in the magnitude. */
static double coherent_alias(int wave, int k, float pw, float ratio)
{
    enum { M = 65536 };
    static double re[M], im[M];
    const float sr = 44100.f, hz = (float)k * sr / M;
    fm1anx_osc_t o = {0};
    wave_desc_t w = wave_desc(wave, pw);
    int32_t inc = hz_inc(hz * (ratio > 0.f ? ratio : 1.f), 1.f / sr);
    int32_t master = ratio > 0.f ? hz_inc(hz, 1.f / sr) : 0;
    float inv = 1.f / fabsf((float)inc);
    o.prev = o.p2 = wave_value(&w, 0);
    for (int i = -M; i < M; i++) {
        float sample = osc_tick(&o, &w, inc, inv, master);
        if (i >= 0) { re[i] = sample; im[i] = 0.; }
    }
    for (unsigned i = 1, j = 0; i < M; i++) {
        unsigned bit = M >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { double t = re[i]; re[i] = re[j]; re[j] = t; }
    }
    for (int len = 2; len <= M; len *= 2) {
        double wr = cos(-2. * M_PI / len), wi = sin(-2. * M_PI / len);
        for (int i = 0; i < M; i += len) {
            double cr = 1., ci = 0.;
            for (int j = 0; j < len / 2; j++) {
                int a = i + j, b = a + len / 2;
                double r = cr * re[b] - ci * im[b], v = cr * im[b] + ci * re[b];
                re[b] = re[a] - r; im[b] = im[a] - v;
                re[a] += r; im[a] += v;
                double t = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = t;
            }
        }
    }
    double peak = 0., worst = 0.;
    for (int i = 1; i < M / 2; i++) {
        double f = (double)i * sr / M;
        if (f < 20.) continue;
        if (f > 16000.) break;
        double lift = 1.298 - 0.298 * cos(2. * M_PI * i / M);
        double p = (re[i] * re[i] + im[i] * im[i]) * lift * lift;
        if (i % k == 0) { if (p > peak) peak = p; }
        else if (p > worst) worst = p;
    }
    return 10. * log10(worst / peak + 1e-30);
}

/* Edge 0 on a saw is a boosted sine. The audible oscillator keeps its
 * boost, but the control signal must remain a smooth unipolar sine. */
static void test_fm_edge_tap(void)
{
    const float d[] = {-12.f, 0.f, 50.f, 90.f, 102.f};
    const float k[] = {-0.32f, 0.45f, 2.8f, 3.87f, 4.15f};
    for (int i = 0; i < 5; i++)
        CHECK(fabsf(ladder_curve(d[i] / 102.f) - k[i]) < 1e-5f,
              "measured resonance point %d", i);
    for (int type = 0; type <= 1; type++) {
        for (int hz = 250; hz <= 16000; hz *= 2) {
            vcf_coef_t c = vcf_coefs((float)hz, 1.f, 44100.f, type);
            fm1anx_vcf_t v = {0};
            CHECK(vcf_tick(&v, 0.f, &c, type) == 0.f, "no autonomous start");
            float early = 0.f, late = 0.f;
            for (int i = 0; i < 88200; i++) {
                float out = fabsf(vcf_tick(&v, i == 0 ? 1.f : 0.f, &c, type));
                if (i < 1024) early = fmaxf(early, out);
                if (i >= 87176) late = fmaxf(late, out);
            }
            CHECK(early > 0.f && late < early * 0.1f, "ringdown %d Hz %g -> %g", hz, early, late);
        }
    }
    CHECK(ladder_feedback(5.f) == 5.f && ladder_feedback(-5.f) == -5.f, "ladder preserves small signals");
    CHECK(ladder_feedback(8.3f) == 8.3f && ladder_feedback(12.f) == 8.3f &&
          ladder_feedback(-12.f) == -8.3f, "original ladder feedback clamp");
    edge_init();
    double err = 0.;
    for (unsigned j = 0; j < 65536; j++) {
        double d = fabs(rom_sine(j << 16) - sin(2. * M_PI * j / 65536.));
        if (d > err) err = d;
    }
    printf("Edge sine max error %.8f\n", err);
    CHECK(err < 0.000017, "12-bit sine addresses and quadrant mirrors");
    vco_p_t v = {0};
    const float sr = 44100.f;
    pair_p_t p = {0};
    p.w1 = p.w2 = wave_desc(0, 0.5f);
    p.ed1 = edge_setup(&v, 261.63f, sr);
    p.ed2 = edge_setup(&v, 523.26f, sr);
    p.ed2.sg *= wave_fund(&p.w2);
    p.fm_norm = fm_tap_norm(p.ed2.sg);
    p.inc1 = hz_inc(261.63f, 1.f / sr); p.inc2 = hz_inc(523.26f, 1.f / sr);
    p.inv1 = 1.f / p.inc1; p.inv2 = 1.f / p.inc2;
    p.fm_k = 0.7f * p.inc2; p.fm_to_slave = 1;
    fm1anx_osc_t o1 = {0}, o2 = {0}; uint32_t sub = 0;
    double step_sum = 0.; float pk = 0.f, min = 1.f, max = 0.f;
    for (int i = 0; i < 44100; i++) {
        float x, mod; uint32_t before = o1.phase;
        osc_pair(&p, &o1, &o2, &sub, &x, &mod);
        float tap = fm_control(mod, p.fm_norm);
        CHECK(tap >= 0.f && tap <= 1.f, "FM tap outside unipolar range");
        min = fminf(min, tap); max = fmaxf(max, tap); pk = fmaxf(pk, fabsf(mod));
        step_sum += (double)(uint32_t)(o1.phase - before);
    }
    double mean = step_sum / 44100.;
    double expected = p.inc1 + 0.5 * p.fm_k;
    printf("FM sine tap: audio peak %.3f, control %.3f..%.3f, mean increment error %.3f%%\n", pk, min, max, 100. * (mean / expected - 1.));
    CHECK(pk > 1.5f && min < 0.01f && max > 0.99f && fabs(mean / expected - 1.) < 0.002, "boosted sine/control separation");
    /* Alternating samples cancel in the self-feedback path only. */
    p.fm_src2 = 1; p.fm_norm = 1.f; p.fm_k = 8192.f;
    float x, mod;
    o1.phase = 0; o1.last = 1.f; o1.prior = -1.f;
    osc_pair(&p, &o1, &o2, &sub, &x, &mod);
    CHECK(o1.phase == (uint32_t)p.inc1 + 4096u && o1.prior == 1.f, "self FM rejects alternating feedback");
    o1.phase = 0; o1.last = o1.prior = 1.f;
    osc_pair(&p, &o1, &o2, &sub, &x, &mod);
    CHECK(o1.phase == (uint32_t)p.inc1 + 8192u, "self FM keeps DC depth");
    for (int n = 0; n < 128; n++) {
        double steps = 4096. * log2(note_hz((float)n) / 440.);
        CHECK(fabs(steps - round((n - 69) * 4096. / 12.)) < .002, "pitch target key %d", n);
    }
    CHECK(fm_control(-0.5f, 1.f) == 0.25f && fm_control(0.5f, 1.f) == 0.75f, "plain saw FM unchanged within nominal range");
}

/* A tone well above the HPF corner should stay near unity at low Q. */
static void test_hpf_passband(void)
{
    for (int hz = 500; hz <= 8000; hz *= 2) {
        vcf_coef_t c = vcf_coefs((float)hz, 17.f / 102.f, 44100.f, 4);
        fm1anx_vcf_t v = {0};
        double energy = 0.;
        for (int i = 0; i < 4410; ++i) {
            float x = 0.01f * sinf(i * (2.f * PI_F * 14000.f / 44100.f));
            float out = vcf_tick(&v, x, &c, 4);
            if (i >= 2205) energy += out * out;
        }
        double gain = sqrt(energy * 2. / 2205.) * 100.;
        CHECK(gain > 0.90 && gain < 1.10, "HPF12 at %d Hz, 14 kHz gain %.3f", hz, gain);
    }
}

static void test_pitch_mod_depth(void)
{
    CHECK(pitch_mod_depth(0.f) == 0.f, "neutral pitch modulation");
    CHECK(fabsf(pitch_mod_depth(4.f) - 0.04f) < 1e-5f, "fine vibrato");
    float peak = pitch_mod_depth(15.f);
    CHECK(peak > 0.24f && peak < 0.27f, "Stakka VCO2 peak %g", peak);
    for (int i = 1; i <= 127; ++i) {
        float v = pitch_mod_depth(i);
        CHECK(v > pitch_mod_depth(i - 1) && pitch_mod_depth(-i) == -v,
              "signed monotonic Pmod %d", i);
        if (i >= 64) CHECK(fabsf(v - 96.f * i * i / 16129.f) < 0.00002f,
                           "wide sweep %d", i);
    }
}

static void test_alias_profile(void)
{
    double saw = coherent_alias(0, 389, 0.5f, 0.f);
    double square = coherent_alias(1, 655, 0.5f, 0.f);
    CHECK(square > -60. && square < -51., "square alias balance %.1f", square);
    double pulse = coherent_alias(1, 655, 0.1f, 0.f);
    double sync = coherent_alias(0, 655, 0.5f, 2.37f);
    double high_sync = coherent_alias(0, 2245, 0.5f, 12.7f);
    printf("44.1 kHz alias profile: saw %.1f, narrow pulse %.1f, sync %.1f, high sync %.1f dB\n",
           saw, pulse, sync, high_sync);
    CHECK(saw > -72. && saw < -58., "plain saw alias balance %.1f", saw);
    CHECK(pulse > -49. && pulse < -37., "narrow pulse alias balance %.1f", pulse);
    CHECK(sync > -48. && sync < -34., "sync alias balance %.1f", sync);
    CHECK(high_sync > -22. && high_sync < -8., "high sync alias balance %.1f", high_sync);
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
                if (b == 280) { e.nvmod = 1; e.vmod[0] = (fm1anx_vmod_t){ AN1X_S_VCF_CUTOFF, FM1ANX_VSRC_VEL, 0, 10.f }; }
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
        }
    }
}

static void test_sync_waves(void)
{
    CHECK(slave_fm_scale(3, 0, 0.125f) == 0.125f, "downward slave FM tracks sync");
    CHECK(slave_fm_scale(3, 0, 2.f) == 1.f && slave_fm_scale(3, 1, 0.25f) == 1.f,
          "upward sync and self FM unchanged");
    for (int alg = 0; alg < 3; alg++)
        CHECK(slave_fm_scale(alg, 0, 0.25f) == 1.f, "unchanged FM algorithm %d", alg);
    float sc[AN1X_SCENE_SIZE] = {0}; block_p_t b;
    for (int w = 2; w <= 4; w++) {
        sc[AN1X_S_ALGORITHM] = 1; sc[AN1X_S_VCO1] = (float)w; sc[AN1X_S_VCO2] = 2;
        derive(&b, sc, 44100.f);
        CHECK(b.v1.wave == w + 2 && b.v2.wave == 2, "sync wave decoding %d", w);
        wave_desc_t a = wave_desc(b.v1.wave, 0.25f), z = wave_desc(b.v1.wave, 0.75f);
        CHECK(a.pos[1] < z.pos[1], "Inner PW motion %d", w);
        run(b.v1.wave, 220.f, 0.35f, 4.3f, 0.f);
        stats_mod("Inner sync", -2.f, 2.f);
    }
    sc[AN1X_S_ALGORITHM] = 0; sc[AN1X_S_VCO1] = 3;
    derive(&b, sc, 44100.f); CHECK(b.v1.wave == 3, "plain mix");
}

static void test_routes(void)
{
    static fm1anx_engine_t engine;
    fm1anx_voice_t *v = &engine.voice[0];
    fm1anx_init(&engine, 44100.f, 1);
    v->subph = 123; v->fb = 0.2f;
    voice_start(&engine, v, 60, 110, 0, 0, 0.f, 0.f);
    CHECK(v->subph == 123 && v->fb == 0.2f, "legato keeps sub and VCA return");
    voice_start(&engine, v, 60, 110, 1, 0, 0.f, 0.f);
    CHECK(!v->subph && v->fb == 0.f, "cold attack clears sub and VCA return");
    CHECK(am_gain(-0.75f, 1.f) == 0.25f && am_gain(0.75f, 1.f) == 1.f &&
          am_gain(-0.75f, -1.f) == 1.f, "negative Amod reverses tremolo");

    pair_p_t p = {0};
    p.w1 = p.w2 = wave_desc(0, 0.5f);
    p.inc1 = 8192; p.incm = p.inc2 = 4096;
    p.inv1 = 1.f / p.inc1; p.inv2 = 1.f / p.inc2;
    p.fm_src2 = 3; p.fm_slow = 1.f; p.fm_k = 1024.f;
    float x, y2;
    uint32_t sub = 0;
    const uint32_t master[] = {0, 5120, 5120, 4096}, slave[] = {9216, 9216, 8192, 9216};
    for (int alg = 0; alg < 4; alg++) {
        fm1anx_osc_t a = {0}, b = {0};
        fm_route(&p, alg);
        osc_pair(&p, &a, &b, &sub, &x, &y2);
        CHECK(a.phase_m == master[alg] && a.phase == slave[alg], "FM destination %d", alg);
        if (alg) {
            a.phase_m = 0u - master[alg] / 2;
            osc_pair(&p, &a, &b, &sub, &x, &y2);
            CHECK(a.phase == slave[alg] / 2, "sync fractional reset %d", alg);
        }
    }
}

static void test_edge_phase(void)
{
    pair_p_t p = {0};
    fm1anx_osc_t a = {0}, b = {0};
    uint32_t sub = 0, old_a = 0, old_b = 0;
    p.w1 = p.w2 = wave_desc(0, 0.5f);
    p.ed1.lp = p.ed2.lp = p.ed1.sg = p.ed2.sg = p.ed1.sw = p.ed2.sw = 1.f;
    p.sync = 1; p.incm = 0x12000000;
    for (int i = 0; i < 100; i++) {
        float x, z;
        p.inc1 = 0x20000000 + i * 8192; p.inc2 = 0x10000000 - i * 8192;
        p.inv1 = 1.f / p.inc1; p.inv2 = 1.f / p.inc2;
        uint32_t pa = a.phase, pb = b.phase;
        osc_pair(&p, &a, &b, &sub, &x, &z);
        CHECK(fabsf(x - rom_sine(old_a & 0xfff00000u)) < 1e-6f && fabsf(z - rom_sine(old_b & 0xfff00000u)) < 1e-6f,
              "EDGE must use the held phase at sample %d", i);
        old_a = pa; old_b = pb;
    }
}

static void test_h8_controls(void)
{
    CHECK(h8_vca(0, 0, 127) == 0.f && h8_vca(127, 0, 127) == 32767.f / 32768.f, "VCA endpoints");
    CHECK(h8_vca(111, 0, 80) == 0.5f && h8_vca(95, 0, 80) == 0.25f, "VCA octaves");
    CHECK(h8_vca(127, 32, 95) == 0.5f && h8_vca(127, -32, 32) == 0.5f, "signed touch");
    for (int n = 1; n <= 1024; n++)
        CHECK(h8_vca(127.f, (float)n / 32.f, 95) * 32768.f == floor(32768. * exp2(-n / 1024.)), "VCA LUT %d", n);
    CHECK(osc_ratio(64,64) == 1.f && osc_ratio(76,64) == 2.f, "pitch octave");
    CHECK(fabsf(osc_ratio(65,65) - exp2f(344.f/4096.f)) < 1e-6f, "pitch + fine independently rounded");
    CHECK(sync_pitch(64) == 0.f && sync_pitch(76) == 12.f, "sync pitch");
    CHECK(fm_index(64) == 0.f && fm_index(32) == -1.f && fm_index(96) == 1.f, "bipolar FM");
    CHECK(fabsf(fm_index(96.5f) - 32.5f * 32.5f / 1024.f) < 1e-6f, "FM depth moves between whole steps");
    CHECK(cutoff_word(0) == -2594 && cutoff_word(127) == 8243, "VCF word range");
    CHECK(env_code(0) == 13 && env_code(64) == 162 && env_code(127) == 254, "EG time codes");
    for (int i = 1; i <= 127; ++i) {
        CHECK(env_seconds(i) >= env_seconds(i-1), "EG order %d", i);
        CHECK(hpf_hz(i) >= hpf_hz(i-1), "HPF order %d", i);
        CHECK(fm_index(i) > fm_index(i-1), "FM order %d", i);
    }
}

int main(void)
{
    edge_init();
    test_h8_controls();
    for (int i = -8192; i < 8192; ++i)
        CHECK(fabsf(pitch_ratio(i) / exp2f(i / 4096.f) - 1.f) < 3e-7f, "pitch table %d", i);
    for (int i = 0; i < 128; ++i)
        CHECK(env_code(i) == grid(13.f + 241.f * powf(i / 127.f, 0.7f)), "rate table %d", i);
    for (int dir = -1; dir <= 1; dir += 2) {
        fm1anx_osc_t a = {0}, b = {0};
        pair_p_t p = {0};
        p.w1 = p.w2 = wave_desc(0, 0.5f);
        p.fm_src2 = 3; p.fm_slow = 1.f; p.fm_to_slave = 1;
        p.fm_k = dir * 1.25f * 4294967296.f;
        uint32_t sub = 0;
        float x, z;
        osc_pair(&p, &a, &b, &sub, &x, &z);
        CHECK(a.phase == dir * 0x40000000u, "multi-cycle FM %d", dir);
        p.sync = 1; p.incm = 0x10000000;
        a.phase_m = 0xf8000000u;
        osc_pair(&p, &a, &b, &sub, &x, &z);
        CHECK(a.phase == dir * 0xa0000000u, "sync before folding %d", dir);
        p.wide_sync = 1.25f * 4294967296.f;
        p.fm_k = 0.f;
        a.phase_m = 0xf8000000u;
        osc_pair(&p, &a, &b, &sub, &x, &z);
        CHECK(a.phase == 0xa0000000u, "unmodulated wide slave");
        p.fm_k = -1.125f * 4294967296.f;
        osc_pair(&p, &a, &b, &sub, &x, &z);
        CHECK(a.phase == 0xc0000000u, "FM returns slave below Nyquist");
    }
    test_edge_phase();
    bl_init();
    test_sync_waves();
    test_hpf_passband();
    test_pitch_mod_depth();
    test_alias_profile();
    test_fm_edge_tap();
    test_routes();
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

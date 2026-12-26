/* Performance layer tests on a synthetic patch: arp order and timing, swing,
 * step sequencer transposition and rests, unison / dual / split voice stacks,
 * Free EG and matrix modulation, portamento.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "fm1anx_perf.h"
#include "an1x_init.h"

#define SR 48000
static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static an1x_voice_t P;
static fm1anx_engine_t E;
static fm1anx_perf_t PF;
static float L[FM1ANX_BLOCK], R[FM1ANX_BLOCK];

static void base_patch(void)
{
    memset(&P, 0, sizeof P);
    memcpy(P.common, "Test      ", 10);
    for (int sc = 0; sc < 2; sc++) {
        uint8_t *s = P.scene[sc];
        s[AN1X_S_PEG_DEPTH] = 64; s[AN1X_S_PEG_DECAY] = 64; s[AN1X_S_SYNC_PITCH] = 64; s[AN1X_S_SYNC_DEPTH] = 64;
        s[AN1X_S_FM_DEPTH] = 64; s[AN1X_S_PB_UP] = 66; s[AN1X_S_PB_DOWN] = 62; s[AN1X_S_SYNC_MODSW] = 3; s[AN1X_S_PEG_SW] = 3;
        s[AN1X_S_LFO1_SPEED + 1] = 32; s[AN1X_S_LFO2_SPEED + 1] = 88; s[AN1X_S_FEG_DEPTH] = 1; s[AN1X_S_FEG_DEPTH + 1] = 0;
        s[AN1X_S_RESONANCE] = 25;
        for (int v = 0; v < 2; v++) {
            uint8_t *o = s + (v ? AN1X_S_VCO2 : AN1X_S_VCO1);
            o[AN1X_VCO_PITCH] = 64; o[AN1X_VCO_FINE] = 64; o[AN1X_VCO_EDGE] = 100; o[AN1X_VCO_PW] = 64; o[AN1X_VCO_PWM_DEPTH] = 64; o[AN1X_VCO_PMOD_MSB] = 1; o[AN1X_VCO_PMOD_LSB] = 0;
        }
        s[AN1X_S_VCO1_LEVEL] = 127; s[AN1X_S_VCF_CUTOFF] = 100; s[AN1X_S_FEG_VEL] = 64; s[AN1X_S_VCF_KEYTRK] = 64;
        s[AN1X_S_VCF_MOD] = 64; s[AN1X_S_AEG_S] = 127; s[AN1X_S_AEG_D] = 64; s[AN1X_S_AEG_R] = 10;
        s[AN1X_S_VCA_VOLUME] = 100; s[AN1X_S_AEG_VEL] = 64; s[AN1X_S_VCA_MOD] = 64;
        for (int k = 0; k < 16; k++) s[AN1X_S_MATRIX + 3 * k + 2] = 64;   /* all slots depth 0 */
    }
    uint8_t *c = P.common;
    c[0x0B] = 1; c[0x0F] = 10; c[0x0E] = 32; c[0x12] = 60;
    c[0x10] = 0; c[0x11] = 120;                     /* tempo 120 */
    c[0x16] = 64; c[0x19] = 64;                     /* common matrix off */
    c[0x55] = 3; c[0x56] = 7; c[0x57] = 50; c[0x59] = 100; c[0x5B] = 100;   /* 1/16, swing 50, vel/gate 100 % */
    c[0x5C] = 1; c[0x5D] = 1; c[0x5E] = 40; c[0x5F] = 64;
    P.seq[0] = 7; P.seq[1] = 8;
    for (int i = 0; i < 16; i++) { P.seq[6 + i] = 60; P.seq[22 + i] = 100; P.seq[38 + i] = 32; }
    for (int i = 0; i < 768; i++) P.free_eg[i] = 128;
    P.have = 0x1F;
}

static void setup(void)
{
    fm1anx_init(&E, SR, FM1ANX_MAX_VOICES);
    fm1anx_perf_init(&PF, &E, 0, SR);
    fm1anx_perf_set_patch(&PF, &P);
}

/* run for `sec`, record note-ons (new voice starts) */
static int log_notes[256]; static double log_t[256]; static int nlog;
static void run(double sec)
{
    int blocks = (int)(sec * SR / FM1ANX_BLOCK);
    for (int b = 0; b < blocks; b++) {
        uint32_t before = E.age;
        fm1anx_perf_process(&PF, L, R, FM1ANX_BLOCK);
        if (E.age != before && nlog < 256) {
            for (int i = 0; i < E.nvoices; i++)
                if (E.voice[i].age == E.age && E.voice[i].gate) { log_notes[nlog] = E.voice[i].note; log_t[nlog] = PF.t_now; nlog++; break; }
        }
    }
}

static int active_voices(void) { int n = 0; for (int i = 0; i < E.nvoices; i++) if (E.voice[i].gate) n++; return n; }

static float silence_peak(double sec)
{
    float peak = 0.f;
    int blocks = (int)(sec * SR / FM1ANX_BLOCK);
    for (int b = 0; b < blocks; b++) {
        fm1anx_perf_process(&PF, L, R, FM1ANX_BLOCK);
        for (int i = 0; i < FM1ANX_BLOCK; i++) peak = fmaxf(peak, fmaxf(fabsf(L[i]), fabsf(R[i])));
    }
    return peak;
}

/* Factory 095 Hi Q Reso, scene 1. Isolate the original FEG sweep and
 * amplitude settings. A static peak alone could be subsonic at cutoff 0. */
static void hi_q_reso_attack(void)
{
    base_patch();
    for (int sc = 0; sc < 2; sc++) {
        uint8_t *s = P.scene[sc];
        s[AN1X_S_VCO1_LEVEL] = 0;
        s[AN1X_S_VCF_CUTOFF] = 0;
        s[AN1X_S_RESONANCE] = 127;
        s[AN1X_S_FEG_A] = 6; s[AN1X_S_FEG_D] = 54;
        s[AN1X_S_FEG_S] = 0; s[AN1X_S_FEG_R] = 67;
        s[AN1X_S_FEG_DEPTH + 1] = 84;
        s[AN1X_S_AEG_D] = 0; s[AN1X_S_AEG_S] = 94; s[AN1X_S_AEG_R] = 53;
        s[AN1X_S_VCA_VOLUME] = 127;
    }
    for (int sr = 44100; sr <= 48000; sr += 3900) {
        fm1anx_init(&E, sr, 1);
        fm1anx_perf_init(&PF, &E, 0, sr);
        fm1anx_perf_set_patch(&PF, &P);
        fm1anx_perf_note_on(&PF, 60, 100);
        int rises = 0;
        float last = 0.f;
        for (int b = 0; b < sr / 20 / FM1ANX_BLOCK; b++) {
            fm1anx_perf_process(&PF, L, R, FM1ANX_BLOCK);
            for (int i = 0; i < FM1ANX_BLOCK; i++) {
                if (last < 0.01f && L[i] >= 0.01f) rises++;
                last = L[i];
            }
        }
        printf("Hi Q Reso 095 attack %d: %d crossings in 50 ms\n", sr, rises);
        CHECK(rises > 10, "missing audible factory resonance sweep");
    }
}

/* Hi Q Reso regression model. All source faders at zero, driven only by VCO1 bleed.
 * Check sustained output after the attack, not just a startup click. */
static void hi_q_reso(void)
{
    for (int type = 0; type <= 1; type++) for (int sr = 44100; sr <= 48000; sr += 3900) {
        base_patch();
        for (int sc = 0; sc < 2; sc++) {
            uint8_t *s = P.scene[sc];
            s[AN1X_S_VCO1_LEVEL] = 0;
            s[AN1X_S_VCF_TYPE] = type;
            s[AN1X_S_VCF_CUTOFF] = 80;
            s[AN1X_S_RESONANCE] = 127;
        }
        fm1anx_init(&E, sr, 1);
        fm1anx_perf_init(&PF, &E, 0, sr);
        fm1anx_perf_set_patch(&PF, &P);
        for (int hit = 0; hit < 2; hit++) {
            fm1anx_perf_note_on(&PF, 60, 100);
            run(0.35);
            float peak = silence_peak(0.1);
            printf("Hi Q Reso model LPF%d %d hit %d peak %.6f\n", type ? 18 : 24, sr, hit, peak);
            CHECK(peak > 0.001f && peak < 0.02f, "weak VCO drive must stay audible and bounded");
            fm1anx_perf_note_off(&PF, 60);
            run(0.6);
            CHECK(silence_peak(0.1) < 3e-5f, "resonance must stop after release");
        }
    }
}

/* A released filter stops ticking. Reusing the voice must not replay its
 * stale state when a muted sequencer note starts. Test single and mono
 * unison stacks; the only allowed residual is the existing DAC hiss. */
static void silent_seq_retrigger(void)
{
    for (int uni = 0; uni <= 1; uni++) {
        an1x_voice_init(&P);
        P.common[0x0C] = (uint8_t)uni;
        for (int sc = 0; sc < 2; sc++) {
            uint8_t *s = P.scene[sc];
            s[AN1X_S_VOICE_MODE] = uni ? 1 : 0;
            s[AN1X_S_RESONANCE] = 127; s[AN1X_S_VCF_CUTOFF] = 85; s[AN1X_S_AEG_R] = 0;
        }
        setup(); fm1anx_perf_note_on(&PF, 48, 100);
        CHECK(silence_peak(0.7) > 0.02f, "prime the old resonant voice");
        fm1anx_perf_note_off(&PF, 48); silence_peak(0.7);
        for (int i = 0; i < E.nvoices; i++) CHECK(E.voice[i].aeg.stage == 0, "voice must be idle before reuse");
        for (int sc = 0; sc < 2; sc++) {
            uint8_t *s = P.scene[sc];
            s[AN1X_S_VCO1_LEVEL] = s[AN1X_S_VCO2_LEVEL] = s[AN1X_S_RING] = s[AN1X_S_NOISE] = s[AN1X_S_VCA_FEEDBACK] = 0;
            s[AN1X_S_RESONANCE] = 25;
        }
        P.common[0x50] = P.common[0x51] = 1; P.common[0x53] = 1;
        for (int i = 0; i < 16; i++) { P.seq[6+i] = 48+i; P.seq[22+i] = 110; P.seq[38+i] = 32; }
        fm1anx_perf_refresh(&PF); silence_peak(0.7);
        uint32_t age = E.age;
        fm1anx_perf_note_on(&PF, 48, 100);
        float peak = silence_peak(1.0);
        printf("silent SEQ after resonant %s reuse: peak %.8f\n", uni ? "unison" : "single voice", peak);
        CHECK(E.age > age + 2, "sequencer actually retriggered");
        CHECK(peak < 3e-5f, "silent sequencer replayed old filter/DC state (peak %.8f)", peak);
    }
}

/* Accumulate wrapped phase deltas per sample. This measures actual pitch,
 * independent of the waveform, filter and DAC noise. */
static void unison_pitch(void)
{
    for (int rate = 44100; rate <= 48000; rate += 3900) {
        for (int mode = 1; mode <= 2; mode++) {
            an1x_voice_init(&P); P.common[0x0C] = (uint8_t)mode; P.common[0x0F] = 10;
            for (int sc = 0; sc < 2; sc++) {
                P.scene[sc][AN1X_S_VCO2_LEVEL] = 100;
                P.scene[sc][AN1X_S_VCO2 + AN1X_VCO_FINE] = 67;
            }
            fm1anx_init(&E, (float)rate, 10); fm1anx_perf_init(&PF, &E, 0, (float)rate);
            fm1anx_perf_set_patch(&PF, &P); fm1anx_perf_note_on(&PF, 69, 100);
            double f[2][2] = {{0}}; uint32_t prev[2][2] = {{0}};
            for (int i = 0; i < rate; i += 32) {
                int n = rate - i < 32 ? rate - i : 32;
                fm1anx_perf_process(&PF, L, R, n);
                for (int v = 0; v < 2; v++) for (int o = 0; o < 2; o++) {
                    uint32_t ph = o ? E.voice[v].o2.phase : E.voice[v].o1.phase;
                    f[v][o] += (double)(uint32_t)(ph - prev[v][o]) / 4294967296.;
                    prev[v][o] = ph;
                }
            }
            printf("pitch %d mode %d: VCO1 %.4f/%.4f, VCO2 %.4f/%.4f Hz\n", rate, mode, f[0][0], f[1][0], f[0][1], f[1][1]);
            CHECK(fabs(f[0][1] - 440. * exp2(10. / 4096.)) < 0.005 && f[0][1] == f[1][1], "VCO2 Fine +3 cents rounds to 10 pitch steps");
            if (mode == 1) CHECK(f[0][0] < 439. && f[1][0] > 441., "VCO1 unison spread");
            else CHECK(fabs(f[0][0] - 440.) < 0.005 && f[0][0] == f[1][0], "no detune in plain Dual");
        }
    }
}

static void independent_levels(void)
{
    base_patch();
    P.common[0x0C] = FM1ANX_LAYER_DUAL;
    for (int j = 0; j < 2; ++j) {
        uint8_t *m = P.scene[j] + AN1X_S_MATRIX;
        m[0] = 40; m[1] = 43; m[2] = 84;
    }
    setup(); PF.independent_rx = 1;
    E.layer_only = 0;
    fm1anx_perf_cc(&PF,40,127); fm1anx_perf_cc(&PF,11,0);
    E.layer_only = 1;
    fm1anx_perf_cc(&PF,74,103); fm1anx_perf_cc(&PF,7,64);
    E.layer_only = -1;
    run(.01);
    CHECK(E.layer_mod[0][AN1X_S_VCF_CUTOFF] == 0.f && E.layer_mod[1][AN1X_S_VCF_CUTOFF] == 39.f, "CC74 leaked between parts");
    CHECK(E.layer_mod[0][AN1X_S_VCA_VOLUME] == 40.f && E.layer_mod[1][AN1X_S_VCA_VOLUME] == 0.f, "CC40 leaked between parts");
    CHECK(E.part_gain[0] == 0.f && fabsf(E.part_gain[1] - (64.f/127.f)*(64.f/127.f)) < 1e-6f, "channel volume/expression (squared law)");
    fm1anx_perf_cc(&PF,74,64); fm1anx_perf_cc(&PF,11,127);
    run(.01);
    CHECK(E.layer_mod[1][AN1X_S_VCF_CUTOFF] == 0 && E.part_gain[0] == 1.f, "omni reset");
    fm1anx_perf_set_patch(&PF,&P); run(.01);
    CHECK(E.part_gain[1] == 1.f && E.layer_mod[0][AN1X_S_VCA_VOLUME] == 0.f, "patch recall");
    static fm1anx_fx_t fx;
    float normal[32];
    for (int i = 0; i < 2; ++i) {
        setup(); fm1anx_fx_init(&fx,SR); PF.fx = &fx; PF.independent_rx = i;
        fm1anx_perf_note_on(&PF,60,100);
        for (int b = 0; b < 24; ++b) fm1anx_perf_mix(&PF,L,R,32);
        if (!i) memcpy(normal,PF.dry_l,sizeof normal);
        else {
            float peak = 0;
            for (int k = 0; k < 32; ++k) {
                peak = fmaxf(peak,fabsf(normal[k]));
                CHECK(PF.dry_l[k] == normal[k] * .5f, "Dual FX input trim %d",k);
            }
            CHECK(peak > .0001f, "empty Dual measurement");
        }
    }
}

static void dual_modulation(void)
{
    base_patch();
    P.common[0x0C] = FM1ANX_LAYER_DUAL;
    P.common[0x50] = 1; P.common[0x55] = 2;
    for (int j = 0; j < 2; j++) {
        uint8_t *s = P.scene[j];
        s[AN1X_S_LFO1_SPEED+1] = j ? 93 : 47;
        s[AN1X_S_MATRIX] = 111; s[AN1X_S_MATRIX+1] = 34;
    }
    setup();
    E.layer_only = 0;
    fm1anx_perf_cc(&PF, 45, 42);
    fm1anx_perf_note_on(&PF, 60, 100);
    CHECK(!PF.running && active_voices() == 1, "layer one is direct");
    E.layer_only = 1;
    fm1anx_perf_note_on(&PF, 60, 100);
    E.layer_only = -1;
    fm1anx_perf_mix(&PF, L, R, 32);
    CHECK(PF.running && PF.nact == 1 && PF.act[0].layer == 1 && active_voices() == 2, "independent scene two arp");
    CHECK(E.layer_over[0][AN1X_S_VCF_CUTOFF] == 42 && E.layer_over[1][AN1X_S_VCF_CUTOFF] == -1, "no cross-channel cutoff");
    CHECK(E.lfo[1].p1 != E.lfo[2].p1, "separate scene LFO clocks");
    E.layer_only = 1; fm1anx_perf_note_off(&PF, 60);
    CHECK(active_voices() == 1 && !PF.running, "arp release preserves manual note");
    E.layer_only = 0; fm1anx_perf_note_off(&PF, 60);
    CHECK(!active_voices(), "manual release");

    base_patch();
    P.scene[0][AN1X_S_LFO1_SPEED+1] = 90;
    P.scene[0][AN1X_S_MATRIX] = 13; P.scene[0][AN1X_S_MATRIX+1] = 10;
    P.scene[0][AN1X_S_MATRIX+2] = 104;
    fm1anx_init(&E, 44100.f, 10); fm1anx_perf_init(&PF, &E, 0, 44100.f);
    fm1anx_perf_set_patch(&PF, &P);
    fm1anx_perf_cc(&PF, 13, 64);
    uint32_t rng = PF.dac.rng;
    fm1anx_perf_mix(&PF, L, R, 32);
    CHECK(PF.dac.rng == rng && E.mod[AN1X_S_SYNC_PITCH] == 0.f, "digital mix precedes DAC, neutral ribbon");
    uint32_t step = E.lfo[0].p1;
    CHECK(step && !(step & 131071u), "32 ticks of VOP3 rate << 12");
    fm1anx_perf_cc(&PF, 13, 32);
    fm1anx_perf_mix(&PF, L, R, 7);
    fm1anx_perf_mix(&PF, L+7, R+7, 25);
    CHECK(E.lfo[0].p1 == 2u * step && E.mod[AN1X_S_SYNC_PITCH] < 0.f, "gate split preserves phase and signed ribbon");
    fm1anx_perf_dac(&PF, L, R, 32);
    CHECK(PF.dac.rng != rng, "DAC only runs at final output");
}

static void detuned_phase(void)
{
    base_patch();
    P.scene[0][AN1X_S_VCO2+AN1X_VCO_FINE] = 67;
    P.scene[0][AN1X_S_VCO2_LEVEL] = 100;
    P.scene[0][AN1X_S_AEG_R] = 0;
    fm1anx_init(&E, 44100.f, 1); fm1anx_perf_init(&PF, &E, 0, 44100.f);
    fm1anx_perf_set_patch(&PF, &P);
    fm1anx_perf_note_on(&PF, 69, 100);
    run(0.1);
    fm1anx_perf_note_off(&PF, 69);
    run(0.2);
    fm1anx_voice_t *v = &E.voice[0];
    CHECK(!v->aeg.stage && v->last_inc1 && v->last_inc2, "detuned voice entered idle");
    uint32_t elapsed = E.frame - v->end_frame + 32u;
    uint32_t a = v->o1.phase + elapsed * v->last_inc1;
    uint32_t b = v->o2.phase + elapsed * v->last_inc2;
    fm1anx_perf_note_on(&PF, 69, 100);
    fm1anx_perf_mix(&PF, L, R, 32);
    CHECK(v->o1.phase == a && v->o2.phase == b && a != b, "idle detuned pair keeps its beat");
    P.scene[0][AN1X_S_FEG_DEPTH] = 0;
    P.scene[0][AN1X_S_FEG_DEPTH+1] = 127;
    fm1anx_perf_mix(&PF, L, R, 32);
    float depth = E.s.v[AN1X_S_FEG_DEPTH]*128.f + E.s.v[AN1X_S_FEG_DEPTH+1];
    CHECK(fabsf(depth - 127.7f) < 0.001f, "smooth two-byte FEG across 128/127");
}

static void advance_frames(int frames)
{
    while (frames > 0) {
        int n = frames > 29 ? 29 : frames;
        fm1anx_perf_mix(&PF, L, R, n);
        frames -= n;
    }
}

static void recall_release(void)
{
    base_patch();
    P.common[0x0C] = FM1ANX_LAYER_DUAL;
    setup();
    fm1anx_perf_note_on(&PF, 60, 100);
    advance_frames(512);
    CHECK(active_voices() == 2, "dual voices before recall");
    fm1anx_perf_refresh(&PF);
    CHECK(active_voices() == 2, "live edits retain voices");
    an1x_voice_t next = P;
    next.common[0x0C] = FM1ANX_LAYER_SINGLE;
    fm1anx_perf_set_patch(&PF, &next);
    fm1anx_perf_note_on(&PF, 64, 100);
    advance_frames(FM1ANX_BLOCK);
    int busy = 0;
    for (int i = 0; i < E.nvoices; ++i) busy += E.voice[i].aeg.stage != 0;
    CHECK(busy == 1 && active_voices() == 1, "only new allocation survives recall");
    fm1anx_perf_set_patch(&PF, &P);
    advance_frames(FM1ANX_BLOCK);
    for (int i = 0; i < E.nvoices; ++i)
        CHECK(!E.voice[i].aeg.stage, "old voice still rendering after recall");
}

static void auto_clock(void)
{
    base_patch();
    setup();
    uint32_t t = UINT32_MAX - 200000u;
    for (unsigned i = 0; i < 12; ++i) {
        fm1anx_perf_realtime(&PF, 4, 0xf8, t);
        fm1anx_perf_realtime(&PF, 1, 0xf8, t + 200000u);
        advance_frames(1000);
        t += 500000u;
    }
    CHECK(PF.clk_source == 4 && fm1anx_perf_external_bpm(&PF) == 120.f, "wrap and second source");
    P.common[16] = 1; P.common[17] = 12;
    fm1anx_perf_set_patch(&PF, &P);
    CHECK(fm1anx_perf_external_bpm(&PF) == 120.f, "external clock lost on program change");
    PF.running = 1;
    fm1anx_perf_realtime(&PF, 1, 0xfc, t);
    CHECK(!PF.paused, "foreign transport");
    fm1anx_perf_realtime(&PF, 4, 0xfc, t);
    CHECK(PF.paused, "clock owner stop");
    fm1anx_perf_realtime(&PF, 4, 0xfb, t);
    CHECK(!PF.paused, "continue");
    fm1anx_perf_realtime(&PF, 4, 0xfa, t);
    CHECK(fm1anx_perf_external_bpm(&PF) == 120.f, "start lost clock");
    PF.running = 0;
    advance_frames(24001);
    CHECK(!fm1anx_perf_external_bpm(&PF), "clock timeout");
    fm1anx_perf_realtime(&PF, 2, 0xf8, t);
    fm1anx_perf_realtime(&PF, 2, 0xf8, t + 600000u);
    CHECK(fm1anx_perf_external_bpm(&PF) == 100.f, "TRS reacquire");
}

static void pattern_clock(void)
{
    base_patch();
    P.common[0x50] = P.common[0x51] = 1;
    P.common[0x5E] = 3; /* one bar */
    P.common[0x60] = 43; P.common[0x61] = 3;
    P.seq[1] = 16;
    memset(P.seq + 22, 0, 16); /* rests must advance the clock */
    P.free_eg[0] = 188; P.free_eg[1] = 128;
    setup();
    advance_frames(1000);
    CHECK(PF.fe_wait && PF.fe_pos == 0.0, "wait for trigger");
    fm1anx_perf_note_on(&PF, 60, 100);
    advance_frames(1);
    CHECK(E.mod[AN1X_S_VCF_CUTOFF] == 60.f, "read the first point on the triggering frame");
    advance_frames(2999);  /* half a sixteenth at 120 BPM */
    fm1anx_perf_set_tempo(&PF, 60.f);
    advance_frames(6000);
    CHECK(PF.step == 1 && fabs(PF.fe_pos - 1./16.) < 1e-8, "tempo change inside the first step");
    advance_frames(1);
    CHECK(PF.step == 2, "step two must follow new tempo");
    fm1anx_perf_stop(&PF);
    double at = PF.fe_pos;
    advance_frames(12000);
    CHECK(PF.step == 2 && PF.fe_pos == at, "MIDI stop freezes bar and steps");
    fm1anx_perf_continue(&PF);
    advance_frames(11999);
    CHECK(PF.step == 2 && fabs(PF.fe_pos - 2./16.) < 1e-8, "MIDI continue keeps phase");
    fm1anx_perf_start(&PF);
    CHECK(PF.step == 0 && PF.fe_pos == 0.0, "MIDI start rewinds bar and steps");

    /* 125 BPM from MIDI at 48 kHz, one bar = 96 clocks. */
    setup();
    fm1anx_perf_clock(&PF); advance_frames(960); fm1anx_perf_clock(&PF);
    fm1anx_perf_note_on(&PF, 60, 100);
    for (int tick = 0; tick < 96; tick++) {
        advance_frames(960);
        fm1anx_perf_clock(&PF);
    }
    CHECK(PF.step == 16 && PF.fe_pos < 1e-6, "MIDI-clocked bar ends with step 16");
    advance_frames(1);
    CHECK(PF.step == 17 && PF.fe_pos < 0.00002, "next step starts on MIDI bar");

    P.common[0x57] = 66;
    P.seq[0] = 6; /* triplets: 12 steps per bar */
    for (int sr = 44100; sr <= 48000; sr += 3900) {
        fm1anx_init(&E, sr, 1); fm1anx_perf_init(&PF, &E, 0, sr);
        fm1anx_perf_set_patch(&PF, &P); fm1anx_perf_note_on(&PF, 60, 100);
        int frames = 0;
        for (int bar = 1; bar <= 32; bar++) {
            int bpm = bar % 2 ? 137 : 173;
            fm1anx_perf_set_tempo(&PF, (float)bpm);
            int count = (int)ceil((PF.fe_span - PF.fe_time) / bpm);
            advance_frames(count); frames += count;
            CHECK(PF.step == 12 * bar && PF.fe_pos < 1.0 / sr, "triplets + swing bar %d at %d", bar, sr);
        }
        printf("Free EG + SEQ %d Hz: %d steps over %d frames, residual %.8f bars\n", sr, PF.step, frames, PF.fe_pos);
    }
    P.seq[0] = 7; P.common[0x57] = 50; P.common[0x5C] = 2;
    P.seq[22+2] = 100;
    setup(); fm1anx_perf_note_on(&PF, 60, 100);
    advance_frames(12000);
    CHECK(fabs(PF.fe_pos - 0.125) < 1e-8, "All ignores rests");
    advance_frames(1);
    CHECK(PF.fe_pos < 0.00002 && PF.nact == 1, "All restarts on a sounding step");
    P.common[0x5C] = 1; P.common[0x5E] = 40;
    setup(); fm1anx_perf_note_on(&PF, 60, 100);
    advance_frames(24000); fm1anx_perf_set_tempo(&PF, 180.f); advance_frames(24000);
    CHECK(fabs(PF.fe_pos - 0.25) < 1e-8, "four seconds remains four seconds");
}

/* A Free EG jump drawn on a sixteenth (12 EG steps) has landed when the SEQ plays that sixteenth, at any length. */
static void free_eg_on_grid(void)
{
    static const struct { int len, bars; } k[] = { {3, 1}, {7, 4}, {9, 8} };
    for (unsigned q = 0; q < sizeof k / sizeof *k; q++) {
        base_patch();
        P.common[0x50] = P.common[0x51] = P.common[0x5C] = P.common[0x5D] = 1;
        P.common[0x5E] = (uint8_t)k[q].len; P.common[0x60] = 43; P.common[0x61] = 3;
        P.seq[1] = 16; memset(P.seq + 22, 0, 16);
        for (int s = 144; s < 192; s++) P.free_eg[s] = 178;
        setup(); fm1anx_perf_note_on(&PF, 60, 100);
        advance_frames(k[q].bars * 72000 - 1000 * k[q].bars);     /* two EG steps before 3/4 of the length (120 BPM) */
        CHECK(E.mod[AN1X_S_VCF_CUTOFF] == 0.f, "%d bars: jump too early", k[q].bars);
        advance_frames(1000 * k[q].bars + 32);
        CHECK(PF.step == 12 * k[q].bars + 1 && E.mod[AN1X_S_VCF_CUTOFF] == 50.f, "%d bars: jump %.2f at step %d",
              k[q].bars, E.mod[AN1X_S_VCF_CUTOFF], PF.step);
    }
}

/* The seq's CC lane sets a parameter's value; a Free EG track on the same parameter moves from there. */
static void free_eg_on_cc_lane(void)
{
    for (int dual = 0; dual < 2; dual++) {
        base_patch();
        if (dual) P.common[0x0C] = FM1ANX_LAYER_DUAL;
        P.common[0x50] = P.common[0x51] = 1; P.common[0x5E] = 3;
        P.common[0x60] = 14; P.common[0x61] = 3;                  /* FM Depth */
        P.seq[1] = 1; P.seq[3] = 35; P.seq[54] = 80; P.seq[22] = 100;
        memset(P.free_eg, 138, 192);
        setup(); fm1anx_perf_note_on(&PF, 60, 100); advance_frames(9600);
        float fm = dual ? E.sm[1][AN1X_S_FM_DEPTH] : E.s.v[AN1X_S_FM_DEPTH];
        CHECK(fabsf(fm - 90.f) < 0.01f, "CC lane 80 + Free EG 10 = %.2f", fm);
    }
}

static int mode, posts;
static int worker(void (*fn)(uint32_t), uint32_t arg)
{
    if (mode == 1) fn(arg);
    return mode != 2;
}
static int join_worker(void) { return mode == 3; }
static void count_post(void *arg) { (void)arg; posts++; }

static void test_banks(void)
{
    float ref[2][256], l[256], r[256];
    CHECK(fm1anx_control_span(13, 32) == 19 && fm1anx_control_span(UINT32_MAX, 8) == 1, "control grid");
    for (mode = 0; mode < 4; mode++) {
        base_patch(); setup(); posts = 0;
        if (mode) { E.run2 = worker; E.wait2 = join_worker; }
        fm1anx_set_post(&E, count_post, 0);
        for (int i = 0; i < 10; i++) fm1anx_note_on(&E, 42 + i, 110);
        fm1anx_render_stereo(&E, l, r, 13);
        float held = E.lfo[0].sample.l2;
        fm1anx_render_stereo(&E, l + 13, r + 13, 19);
        CHECK(E.lfo[0].sample.l2 == held, "gate split holds LFO");
        fm1anx_render_stereo(&E, l + 32, r + 32, 224);
        CHECK(posts == 9 && E.frame == 256, "FX job count %d", posts);
        fm1anx_meters_t m = fm1anx_read_meters(&PF);
        CHECK(m.voices > 0, "voices counted");
        CHECK(m.fallback == (mode >= 2) && m.cap == E.nvoices, "diagnostic worker flag %d", mode);
        m = fm1anx_read_meters(&PF);
        CHECK(!m.fallback, "fallback flag reset");
        if (!mode) { memcpy(ref[0], l, sizeof l); memcpy(ref[1], r, sizeof r); }
        else CHECK(!memcmp(ref[0], l, sizeof l) && !memcmp(ref[1], r, sizeof r), "bank fallback mode %d", mode);
    }
}

static void home_and_patterns(void)
{
    base_patch();
    uint8_t *m = P.scene[0] + AN1X_S_MATRIX;
    m[0] = FM1ANX_SRC_KNOB1; m[1] = 29; /* FEG attack */
    m[3] = 41; m[4] = 35; m[5] = 84;
    P.scene[0][AN1X_S_FEG_A] = 59;
    P.common[0x14] = 48; P.common[0x15] = 4; P.common[0x31] = 28;
    setup();
    CHECK(!strcmp(fm1anx_perf_quick_name(&PF, 1), "FEG Attack") &&
          fm1anx_perf_knob_start(&PF, 1) == 59, "HOME scene pickup");
    CHECK(!strcmp(fm1anx_perf_quick_name(&PF, 8), "Dly Return") &&
          fm1anx_perf_knob_start(&PF, 8) == 28, "HOME common CC pickup");
    CHECK(!fm1anx_perf_quick_edit(&PF,&P,0,1,80) && P.scene[0][AN1X_S_VCF_CUTOFF] == 100, "preset route protected");
    CHECK(fm1anx_perf_quick_edit(&PF,&P,0,4,73) && P.scene[0][AN1X_S_FEG_D] == 73 &&
          P.scene[1][AN1X_S_FEG_D] == 73, "empty knob edits persist");
    fm1anx_perf_cc(&PF, 41, 127); run(.002);
    CHECK(E.over[AN1X_S_FEG_A] == 127 && E.over[AN1X_S_VCF_CUTOFF] < 0 &&
          E.mod[AN1X_S_RESONANCE] == 40.f, "all mapped routes, no fallback");
    fm1anx_perf_cc(&PF, 43, 82); run(.002);
    CHECK(E.over[AN1X_S_FEG_DEPTH] == 1 && E.over[AN1X_S_FEG_DEPTH+1] == 36, "two-byte fallback");
    fm1anx_perf_cc(&PF, 45, 127); run(.002);
    CHECK(E.over[AN1X_S_ALGORITHM] == 3, "algorithm range");
    fm1anx_perf_cc(&PF, 74, 64); fm1anx_perf_cc(&PF, 93, 93);
    fm1anx_perf_cc(&PF, 11, 0); run(.002);
    CHECK(E.vol == 0.f && E.mod[AN1X_S_VCF_CUTOFF] == 0 && E.over[AN1X_S_VAR_DRYWET] == 93, "expression, neutral cutoff and variation");
    fm1anx_perf_cc(&PF, 74, 53); run(.002);
    CHECK(E.mod[AN1X_S_VCF_CUTOFF] == -11, "CC74 relative cutoff");
    fm1anx_perf_set_patch(&PF,&P); run(.002);
    CHECK(E.over[AN1X_S_FEG_A] < 0 && E.mod[AN1X_S_RESONANCE] == 0.f, "no macro carryover");
    fm1anx_perf_set_morph(&PF, 1.f);
    CHECK(!strcmp(fm1anx_perf_quick_name(&PF,1),"VCF Cutoff"), "scene two fallback");
    for (int seq = 0; seq <= 1; ++seq) for (int mode = 0; mode < (seq ? 4 : 2); ++mode) {
        base_patch(); P.common[0x50] = 1; P.common[0x51] = seq; P.common[0x53] = mode;
        P.seq[6] = 50; P.seq[7] = 51; setup();
        fm1anx_perf_note_on(&PF, 60, 100);
        CHECK(active_voices() == 0, "direct input leaked %d/%d",seq,mode);
        run(.02);
        int step = PF.step; double left = PF.step_left; uint32_t age = E.age;
        fm1anx_perf_note_on(&PF, 67, 100);
        CHECK(PF.step == step && PF.step_left == left && E.age == age, "extra key restarted or doubled");
        fm1anx_perf_note_off(&PF,60);
        run(.115);
        int expect = seq ? 51 + 67 - (mode == 1 ? 48 : 60) : 67;
        CHECK(PF.step_note == expect, "shift %d/%d got %d expected %d",seq,mode,PF.step_note,expect);
        fm1anx_perf_note_off(&PF,67);
        CHECK(!PF.running && !active_voices(), "pattern gate stuck");
    }
    base_patch(); P.common[0x50] = 1; P.common[0x55] = 2; P.common[0x0C] = FM1ANX_LAYER_DUAL;
    setup(); fm1anx_perf_note_on(&PF,60,100);
    CHECK(!active_voices(), "dual dry key");
    run(.01); CHECK(active_voices() == 1 && PF.nact == 1, "dual pattern only");
}

int main(void)
{
    home_and_patterns();
    independent_levels();
    test_banks();
    recall_release();
    auto_clock();
    pattern_clock();
    free_eg_on_grid();
    free_eg_on_cc_lane();
    detuned_phase();
    dual_modulation();
    /* At 44.1 kHz a sixteenth takes 5512.5 frames. Neither the next
     * trigger nor the current gate may fire a render block early. */
    base_patch(); P.common[0x50] = 1;
    fm1anx_init(&E, 44100.f, 10); fm1anx_perf_init(&PF, &E, 0, 44100.f);
    fm1anx_perf_set_patch(&PF, &P); fm1anx_perf_note_on(&PF, 60, 100);
    for (int frame = 0; frame < 11026;) {
        int n = 29;
        const int edges[] = {4410,4411,5513,5514,11025,11026};
        for (int i = 0; i < 6; i++) if (frame < edges[i] && frame+n > edges[i]) n = edges[i]-frame;
        fm1anx_perf_process(&PF, L, R, n); frame += n;
        if (frame == 4410 || frame == 4411) CHECK(active_voices() == (frame == 4410), "gate at %d", frame);
        CHECK(PF.step == 1 + (frame > 5513) + (frame > 11025), "ARP timing at %d", frame);
    }
    /* Drive inserts retain stereo placement. Also check the +/-12 dB
     * gain bytes and a standard mid-band frequency. */
    static fm1anx_fx_t fx;
    for (int type = FX_VAR_DIST; type <= FX_VAR_AMPSIM; type++) {
        an1x_voice_init(&P);
        P.common[0x1A] = (uint8_t)type;
        int out = type == FX_VAR_AMPSIM ? 0x23 : 0x27;
        P.common[out - 1] = 0;
        P.common[out] = 0;
        fm1anx_fx_init(&fx, SR); fm1anx_fx_from_patch(&fx, &P);
        CHECK(fx.v_out == 0.f, "drive zero output %d", type);
        for (int k = 1; k <= 127; ++k) {
            fm1anx_fx_set_var_drywet(&fx, k);
            CHECK(fx.s.var_wet == (k < 64 ? 0.f : k == 64 ? 0.5f : 1.f), "drive switch %d", k);
        }
        P.common[out] = 80;
        P.common[0x29] = 52; P.common[0x2B] = 70; P.common[0x2E] = 76; P.common[0x2A] = 34;
        fm1anx_fx_init(&fx, SR); fm1anx_fx_from_patch(&fx, &P);
        CHECK(fx.s.eq_g[0] == -12.f && fx.s.eq_g[1] == 6.f && fx.s.eq_g[2] == 12.f && fx.s.eq_f[1] == 1000.f, "EQ bytes");
        fx.s.var_wet = 1.f; fx.s.dly_return = fx.s.rev_return = 0.f;
        float impulse[32] = {0.25f}, quiet[32] = {0};
        fm1anx_fx_process_stereo(&fx, impulse, quiet, L, R, 32);
        CHECK(fabsf(L[0]) > 1e-5f, "drive left");
        for (int i = 0; i < 32; i++) CHECK(R[i] == 0.f, "drive leaked right");
    }
    fm1anx_fx_init(&fx, SR);
    fx.s.var_type = FX_VAR_FLANGER;
    fx.s.var_wet = 1.f;
    fx.s.dly_return = fx.s.rev_return = 0.f;
    for (int raw = 0; raw <= 198; raw += 99) {
        fx.s.var_p[3] = raw;
        fm1anx_fx_apply(&fx);
        CHECK(fabsf(fx.v_fb - (raw - 99) / 100.f) < 1e-6f, "flanger feedback %d", raw);
    }
    fx.s.var_p[3] = 160;
    fm1anx_fx_apply(&fx);
    float dc[32];
    for (int i = 0; i < 32; i++) dc[i] = 0.125f;
    for (int i = 0; i < 1500; i++) fm1anx_fx_process_stereo(&fx, dc, dc, L, R, 32);
    CHECK(fabsf(L[31]) < 0.001f && fabsf(R[31]) < 0.001f, "flanger DC rejection");
    /* LCR synthetic single tap, no EQ, no reverb. A muted centre
     * still supplies the feedback timing, independent of P4. */
    memset(&P, 0, sizeof P);
    P.common[0x29] = P.common[0x2B] = P.common[0x2E] = 64;
    P.common[0x31] = 127;
    P.common[0x32] = 62 >> 7; P.common[0x33] = 62;
    P.common[0x35] = 43;
    P.common[0x36] = 4441 >> 7; P.common[0x37] = 4441 & 127;
    P.common[0x3A] = 1; P.common[0x3B] = 21;
    P.common[0x3F] = 60; P.common[0x43] = 25;
    fm1anx_fx_init(&fx, 44100.f); fm1anx_fx_from_patch(&fx, &P);
    CHECK(fx.s.dly_clevel == 0.f && fx.s.dly_fb == 0.5f, "centre and feedback independent");
    CHECK(fx.dly_tap[0] == 283 && fx.dly_tap[2] == 19603, "Chemical tap calibration");
    CHECK(fabsf(fx.s.rev_time - 2.8f) < 1e-5f && fm1anx_fx_rev_tenths(48) == 55 &&
          fm1anx_fx_rev_tenths(68) == 250 && fm1anx_fx_rev_tenths(69) == 300, "reverb table");
    float impulse[32] = {0.25f};
    for (int b = 0; b < 20000; b += 32) {
        fm1anx_fx_process_stereo(&fx, impulse, impulse, L, R, 32);
        impulse[0] = 0.f;
        for (int j = 0; j < 32; j++) {
            int k = b + j;
            float expected = k == 0 || k == 283 ? 0.23f : k == 19886 ? 0.115f : 0.f;
            CHECK(fabsf(L[j] - expected) < 0.0001f, "LCR impulse at %d", k);
        }
    }
    P.common[0x30] = FX_DLY_LR;
    P.common[0x39] = 80; P.common[0x3B] = 0;
    P.common[0x3D] = 22; P.common[0x3F] = 51;
    fm1anx_fx_from_patch(&fx, &P);
    CHECK(fx.dly_tap[3] != fx.dly_tap[2] && fabsf(fx.s.dly_fb - 0.29f) < 1e-6f &&
          fx.dly_lp_k > 0 && fx.dly_hp_k > 0, "LR times, feedback and filters");
    /* Push the LCR send above unity with EQ, then check that the
     * internal guard bit retains proportional delayed amplitudes. */
    fm1anx_fx_init(&fx, 44100.f);
    fx.s.dly_return = 0.25f;
    fx.s.dly_fb = fx.s.dly_clevel = 0.f;
    fx.s.dly_ms[0] = 10.f;
    fx.s.eq_g[2] = 12.f;
    fm1anx_fx_apply(&fx);
    float hot[32] = {0.5f};
    float first = fx.eq[0][2].b0 * hot[0];
    CHECK(first > 1.f && first < 2.f, "exercise delay headroom");
    for (int b = 0; b < 512; b += 32) {
        fm1anx_fx_process_stereo(&fx, hot, hot, L, R, 32);
        hot[0] = 0.f;
        int offset = (int)fx.dly_tap[0] - b;
        if (offset >= 0 && offset < 32)
            CHECK(fabsf(L[offset] - first * 0.25f * 0.92f) < 0.001f, "hot delay send");
    }
    unison_pitch();
    hi_q_reso_attack();
    hi_q_reso();
    silent_seq_retrigger();
    {   /* overload: the quietest voice fades in one block, the cap drops, held notes above it are released */
        an1x_voice_init(&P); setup();
        for (int k = 0; k < 10; k++) fm1anx_perf_note_on(&PF, 48 + k, 100);
        run(0.2);
        int on0 = 0; for (int i = 0; i < E.nvoices; i++) on0 += E.voice[i].aeg.stage != 0;
        fm1anx_shed(&E, 5); run(0.01);
        int on1 = 0; for (int i = 0; i < E.nvoices; i++) on1 += E.voice[i].aeg.stage != 0;
        CHECK(E.cap == 9 && on1 < on0, "shed: cap %d, voices %d -> %d", E.cap, on0, on1);
        float mx = 0.f; for (int i = 1; i < FM1ANX_BLOCK; i++) { float d = fabsf(L[i] - L[i - 1]); if (d > mx) mx = d; }
        CHECK(mx < 0.2f, "shed: no click (%.3f)", mx);
    }
    /* 1. arp Up Oct1, 1/16 at 120 BPM: C E G repeating, 8 notes per second */
    base_patch(); P.common[0x50] = 1; P.common[0x51] = 0; P.common[0x52] = 0; setup();
    nlog = 0;
    fm1anx_perf_note_on(&PF, 60, 100); fm1anx_perf_note_on(&PF, 64, 100); fm1anx_perf_note_on(&PF, 67, 100);
    run(2.0);
    printf("arp up: %d notes in 2 s:", nlog); for (int i = 0; i < 9 && i < nlog; i++) printf(" %d", log_notes[i]); printf("\n");
    CHECK(nlog >= 15 && nlog <= 17, "arp rate %d", nlog);
    CHECK(log_notes[0] == 60 && log_notes[1] == 64 && log_notes[2] == 67 && log_notes[3] == 60, "arp order");
    double dt = log_t[5] - log_t[4];
    CHECK(fabs(dt - 0.125) < 0.002, "arp step %.4f s", dt);
    fm1anx_perf_note_off(&PF, 60); fm1anx_perf_note_off(&PF, 64); fm1anx_perf_note_off(&PF, 67);
    run(0.3);
    CHECK(active_voices() == 0, "arp stops on release");

    base_patch(); P.common[0x50] = 1; setup();
    fm1anx_perf_note_on(&PF, 60, 100); run(.02);
    CHECK(PF.running && PF.step_flash && PF.step_note == 60, "arp LED pitch");
    P.common[0x50] = 0; fm1anx_perf_refresh(&PF);
    CHECK(!PF.running && !PF.step_flash && !PF.nact && !active_voices(), "PLAY off clears note gates");
    /* 2. arp Down Oct2 with hold: latched after release */
    base_patch(); P.common[0x50] = 1; P.common[0x52] = 4; P.common[0x54] = 1; setup();
    nlog = 0;
    fm1anx_perf_note_on(&PF, 60, 100); fm1anx_perf_note_on(&PF, 64, 100);
    fm1anx_perf_note_off(&PF, 60); fm1anx_perf_note_off(&PF, 64);
    run(1.0);
    printf("arp down oct2 hold:"); for (int i = 0; i < 6 && i < nlog; i++) printf(" %d", log_notes[i]); printf("\n");
    CHECK(nlog >= 7 && log_notes[0] == 76 && log_notes[1] == 72 && log_notes[2] == 64 && log_notes[3] == 60, "down oct2 / hold");

    /* 3. swing 66 (a step-SEQ play effect): long-short pairs */
    base_patch(); P.common[0x50] = 1; P.common[0x51] = 1; P.common[0x57] = 66; setup();
    nlog = 0; fm1anx_perf_note_on(&PF, 60, 100); run(1.0);
    double a = log_t[1] - log_t[0], b = log_t[2] - log_t[1];
    printf("swing 66: %.3f / %.3f s\n", a, b);
    CHECK(a > b * 1.6 && a < b * 2.4, "swing ratio %.2f", a / b);

    /* 4. step sequencer: 8 steps, notes 60..67, step 3 a rest, transposed by key */
    base_patch(); P.common[0x50] = 1; P.common[0x51] = 1;
    for (int i = 0; i < 8; i++) P.seq[6 + i] = (uint8_t)(60 + i);
    P.seq[22 + 3] = 0;
    setup(); nlog = 0;
    P.common[0x53] = 1; fm1anx_perf_set_patch(&PF, &P);   /* note-shift: keys left of the split transpose */
    fm1anx_perf_note_on(&PF, 41, 100);                 /* F1 = -7 relative to the base C2 (48) */
    run(1.05);
    printf("seq:"); for (int i = 0; i < nlog; i++) printf(" %d", log_notes[i]); printf("\n");
    CHECK(nlog == 7 + 1, "seq notes %d (8 steps, 1 rest, then step 0 again)", nlog);
    CHECK(log_notes[0] == 53 && log_notes[1] == 54 && log_notes[2] == 55 && log_notes[3] == 57, "seq transpose / rest");

    /* 4b. sel&norm / sel&shift: C1 = voice pattern, C#1.. = user patterns from "C#1 assign" (common 0x52) */
    static uint8_t upat[128 * 0x46];
    for (int n = 0; n < 128; n++) {
        uint8_t *q = upat + 0x46 * n; q[0] = 7; q[1] = 4;
        for (int i = 0; i < 16; i++) { q[6 + i] = (uint8_t)(40 + n); q[22 + i] = 100; q[38 + i] = 32; }
    }
    base_patch(); P.common[0x50] = 1; P.common[0x51] = 1; P.common[0x53] = 2; P.common[0x52] = 9; P.common[0x12] = 60;
    for (int i = 0; i < 8; i++) P.seq[6 + i] = 70;
    setup(); fm1anx_perf_set_user_patterns(&PF, upat);
    nlog = 0; fm1anx_perf_note_on(&PF, 38, 100); run(0.3);   /* D1 = C#1 + 1 -> user pattern 9 + 1 = 11 (0-based 10) */
    int sel_note = nlog ? log_notes[0] : -1;
    fm1anx_perf_note_off(&PF, 38); run(0.2);
    nlog = 0; fm1anx_perf_note_on(&PF, 36, 100); run(0.3);   /* C1 = voice pattern */
    int voice_note = nlog ? log_notes[0] : -1;
    fm1anx_perf_note_off(&PF, 36); run(0.2);
    nlog = 0;
    fm1anx_perf_note_on(&PF, 64, 100);
    CHECK(!active_voices(), "selector mode does not double the input");
    run(0.01);
    int normal_note = nlog == 1 ? log_notes[0] : -1;
    fm1anx_perf_note_off(&PF, 64);
    P.common[0x53] = 3; fm1anx_perf_set_patch(&PF, &P);
    nlog = 0; fm1anx_perf_note_on(&PF, 37, 100); fm1anx_perf_note_on(&PF, 74, 100); run(0.3);   /* C#1 + D4 */
    int shift_note = nlog ? log_notes[nlog - 1] : -1;
    printf("pattern select: D1 -> %d, C1 -> %d, E3 -> %d, sel&shift C#1+D4 -> %d\n", sel_note, voice_note, normal_note, shift_note);
    CHECK(sel_note == 50 && voice_note == 70 && normal_note == 74 && shift_note == 63, "pattern select / shift");

    /* 5. unison (poly): 2 voices per note, detuned and spread, as the AN1x */
    base_patch(); P.common[0x0C] = 1; setup();
    fm1anx_perf_note_on(&PF, 60, 100); run(0.05);
    CHECK(active_voices() == 2, "unison voices %d", active_voices());
    CHECK(E.voice[0].vco1_ratio < 1.f && E.voice[1].vco1_ratio > 1.f && fabsf(E.voice[0].vco1_ratio * E.voice[1].vco1_ratio - 1.f) < 1e-5f, "unison detune");
    CHECK(E.voice[0].pan == -E.voice[1].pan && E.voice[0].pan != 0.f, "unison pan");
    P.common[0x0F] = P.common[0x0E] = 0; fm1anx_perf_refresh(&PF);
    CHECK(E.voice[0].vco1_ratio == 1.f && E.layer_pan == 0.f, "held stack collapses");
    P.common[0x0F] = 10; P.common[0x0E] = 32; fm1anx_perf_refresh(&PF);
    CHECK(E.voice[0].vco1_ratio < 1.f && E.layer_pan == 1.f, "held stack widens");
    base_patch(); P.common[0x0D] = 1; P.common[0x0E] = 32; setup();
    for (int i = 0; i < 3; i++) {
        fm1anx_perf_note_on(&PF, 60+i, 100); run(.01);
        CHECK(E.voice[i].pan == (i == 0 ? -1.f : i == 1 ? 1.f : 0.f), "alternate L R C");
    }
    fm1anx_perf_cc(&PF, 10, 127); run(.05);
    CHECK(E.pan == 1.f, "CC10 persists right");
    fm1anx_perf_cc(&PF, 10, 0); run(.05);
    CHECK(E.pan == -1.f, "CC10 persists left");
    /* unison in mono: 5 voices a note; dual unison: in poly a dual, in mono 5 a scene */
    base_patch(); P.common[0x0C] = 1; P.scene[0][AN1X_S_VOICE_MODE] = P.scene[1][AN1X_S_VOICE_MODE] = 1; setup();
    fm1anx_perf_note_on(&PF, 60, 100); run(0.05);
    CHECK(active_voices() == 5, "mono unison voices %d", active_voices());
    base_patch(); P.common[0x0C] = 3; setup();
    fm1anx_perf_note_on(&PF, 60, 100); run(0.05);
    CHECK(active_voices() == 2, "poly dual unison voices %d", active_voices());
    base_patch(); P.common[0x0C] = 3; P.scene[0][AN1X_S_VOICE_MODE] = P.scene[1][AN1X_S_VOICE_MODE] = 1; setup();
    fm1anx_perf_note_on(&PF, 60, 100); run(0.05);
    CHECK(active_voices() == 10, "mono dual unison voices %d", active_voices());
    CHECK(E.voice[0].stack_trim == 1.f, "full stack unity gain");

    for (int cap = 9; cap >= 5; cap--) {
        E.cap = cap;
        fm1anx_perf_note_on(&PF, 61, 100);
        int half = cap / 2;
        CHECK(active_voices() == 2*half, "dual cap %d", cap);
        for (int sc = 0; sc < 2; sc++) {
            int a = sc*half, b = a+half-1;
            CHECK(E.voice[a].layer == sc && E.voice[b].layer == sc &&
                  fabsf(E.voice[a].vco1_ratio*E.voice[b].vco1_ratio-1.f) < 1e-5f, "dual balance");
        }
        fm1anx_perf_note_off(&PF, 61);
        CHECK(active_voices() == 2*half && E.voice[0].note == 60, "legato return under cap");
    }
    fm1anx_perf_note_off(&PF, 60);
    CHECK(active_voices() == 0, "no held tails above cap");

    /* Simulate an overload callback every 128 frames while a legato
     * Dual Unison sequence runs. Both sides must survive sustained load. */
    base_patch();
    P.common[0x0C] = FM1ANX_LAYER_DUAL_UNISON;
    P.common[0x0E] = 32;
    P.common[0x50] = P.common[0x51] = 1;
    P.scene[0][AN1X_S_VOICE_MODE] = P.scene[1][AN1X_S_VOICE_MODE] = 2;
    for (int i = 0; i < 16; ++i) {
        P.seq[6+i] = 36 + (i % 3);
        P.seq[38+i] = 80;
    }
    setup(); fm1anx_perf_note_on(&PF, 60, 100);
    float energy = 0.f;
    for (int b = 0; b < 1800; ++b) {
        if (b % 4 == 3) fm1anx_shed(&E, 5);
        fm1anx_perf_process(&PF, L, R, 32);
        if (b >= 1200) for (int i = 0; i < 32; ++i) energy += L[i]*L[i] + R[i]*R[i];
    }
    int sides[2] = {0};
    for (int i = 0; i < E.nvoices; ++i)
        if (E.voice[i].gate && E.voice[i].aeg.stage && E.voice[i].layer >= 0)
            sides[E.voice[i].layer]++;
    CHECK(E.cap == 5 && sides[0] == 2 && sides[1] == 2 && energy > 0.1f,
          "under load cap %d layers %d/%d energy %g", E.cap, sides[0], sides[1], energy);
    CHECK(E.voice[0].stack_trim > 1.57f && E.voice[0].stack_trim < 1.59f &&
          E.voice[0].stack_trim == E.voice[3].stack_trim, "balanced reduced-stack power");
    /* 6. dual: scene 1 + scene 2 layers; split: by note */
    base_patch(); P.common[0x0C] = 2; setup();
    fm1anx_perf_note_on(&PF, 60, 100); run(0.02);
    CHECK(active_voices() == 2 && E.voice[0].layer != E.voice[1].layer, "dual layers");
    base_patch(); P.common[0x0C] = 4; setup();
    fm1anx_perf_note_on(&PF, 48, 100); fm1anx_perf_note_on(&PF, 72, 100); run(0.02);
    int l48 = -9, l72 = -9;
    for (int i = 0; i < E.nvoices; i++) { if (E.voice[i].note == 48) l48 = E.voice[i].layer; if (E.voice[i].note == 72) l72 = E.voice[i].layer; }
    CHECK(E.voice[0].pan == -1.f && E.voice[1].pan == 1.f, "split separates scenes");
    CHECK(l48 == 0 && l72 == 1, "split layers %d %d", l48, l72);

    /* 7. Free EG: track 1 -> VCF cutoff (param 43), ramp 128..255 over 1 bar, loop forward */
    base_patch(); P.common[0x60] = 43; P.common[0x61] = 3; P.common[0x5E] = 3;
    for (int i = 0; i < 192; i++) P.free_eg[i] = (uint8_t)(128 + i * 127 / 191);
    setup(); fm1anx_perf_note_on(&PF, 60, 100);
    run(0.5); float m1 = E.mod[AN1X_S_VCF_CUTOFF];
    run(1.0); float m2 = E.mod[AN1X_S_VCF_CUTOFF];
    printf("free EG cutoff offset: %.1f after 0.5 s, %.1f after 1.5 s (bar = 2 s)\n", m1, m2);
    CHECK(m1 > 20.f && m1 < 50.f && m2 > 80.f && m2 < 110.f, "free EG ramp (knob steps 1:1)");
    /* trigger kbd (1): every note on restarts it; free (0): only the first key after selecting the voice */
    P.common[0x5C] = 1; setup(); fm1anx_perf_note_on(&PF, 60, 100); run(1.0);
    fm1anx_perf_note_on(&PF, 64, 100); run(0.1);
    CHECK(PF.fe_pos < 0.1, "free EG kbd: legato key restarts (%.2f)", PF.fe_pos);
    P.common[0x5C] = 0; setup(); run(0.5);
    CHECK(PF.fe_pos == 0.0 && PF.fe_wait, "free EG free: waits for the first key");
    fm1anx_perf_note_on(&PF, 60, 100); run(1.0); fm1anx_perf_note_off(&PF, 60); fm1anx_perf_note_on(&PF, 62, 100); run(0.1);
    CHECK(PF.fe_pos > 0.45, "free EG free: runs on (%.2f)", PF.fe_pos);

    /* 8. matrix: knob 5 (111) -> VCF cutoff (param 34), depth +20, knob fully open */
    base_patch(); P.scene[0][AN1X_S_MATRIX + 0] = 111; P.scene[0][AN1X_S_MATRIX + 1] = 34; P.scene[0][AN1X_S_MATRIX + 2] = 84;
    setup(); fm1anx_perf_set_source(&PF, FM1ANX_SRC_KNOB1 + 4, 1.f); run(0.01);
    printf("matrix MW->cutoff: %.1f\n", E.mod[AN1X_S_VCF_CUTOFF]);
    CHECK(fabsf(E.mod[AN1X_S_VCF_CUTOFF] - 40.f) < 0.5f, "matrix amount");

    /* ALGO, CC1 and the named MW source share a position and matrix response. */
    base_patch();
    for (int sc = 0; sc < 2; sc++) {
        P.scene[sc][AN1X_S_MATRIX] = sc ? FM1ANX_SRC_MW : 1;
        P.scene[sc][AN1X_S_MATRIX + 1] = 34;
        P.scene[sc][AN1X_S_MATRIX + 2] = 84;
    }
    setup();
    fm1anx_perf_set_morph(&PF, 73.f / 127.f); run(0.01);
    float cutoff = E.mod[AN1X_S_VCF_CUTOFF];
    CHECK(PF.cc_val[1] == 73 && PF.moved[1] && PF.moved[FM1ANX_SRC_MW] && fabsf(cutoff - 40.f * 73.f / 127.f) < .001f, "local wheel matrix");
    fm1anx_perf_set_source(&PF, FM1ANX_SRC_MW, 1.f);
    CHECK(E.morph == 1.f && PF.cc_val[1] == 127, "MW drives scene 2");
    fm1anx_perf_cc(&PF, 1, 73); run(0.01);
    CHECK(E.morph == 73.f / 127.f && fabsf(E.mod[AN1X_S_VCF_CUTOFF] - cutoff) < .001f, "MIDI matches ALGO");
    P.common[0x0B] = 3; fm1anx_perf_set_patch(&PF, &P);
    CHECK(E.morph == 73.f / 127.f && !PF.moved[1] && !PF.moved[FM1ANX_SRC_MW], "recall without Dirct");
    P.common[0x0B] = 2; fm1anx_perf_set_patch(&PF, &P);
    CHECK(PF.cc_val[1] == 127 && E.morph == 1.f, "scene endpoint");
    PF.scene_cc = 4; fm1anx_perf_cc(&PF, 1, 0);
    CHECK(E.morph == 1.f && PF.cc_val[1] == 0, "independent assigned controller");

    /* 8b. direct control: knob 5 -> VCF cutoff at depth 0 ("Dirct"): inactive until moved, then absolute */
    base_patch(); P.scene[0][AN1X_S_MATRIX + 0] = 111; P.scene[0][AN1X_S_MATRIX + 1] = 34; P.scene[0][AN1X_S_MATRIX + 2] = 64;
    setup(); run(0.01);
    int before = E.over[AN1X_S_VCF_CUTOFF];
    fm1anx_perf_set_source(&PF, FM1ANX_SRC_KNOB1 + 4, 0.25f); run(0.01);
    int p_; int d_; const char *nm;
    fm1anx_perf_knob_info(&PF, 5, &p_, &d_, &nm);
    printf("direct: knob 5 = %s (depth %d), cutoff override %d -> %d\n", nm, d_, before, E.over[AN1X_S_VCF_CUTOFF]);
    CHECK(before == -1 && E.over[AN1X_S_VCF_CUTOFF] == 32 && d_ == 0, "direct control");

    /* 9. portamento: pitch glides from the last note (common switch, scene time, full-time mode) */
    base_patch(); P.common[0x13] = 1;
    for (int sc = 0; sc < 2; sc++) { P.scene[sc][AN1X_S_VOICE_MODE] = 1; P.scene[sc][AN1X_S_PORT_TIME] = 90; P.scene[sc][AN1X_S_PORT_MODE] = 0; }
    setup();
    fm1anx_perf_note_on(&PF, 48, 100); run(0.05); fm1anx_perf_note_on(&PF, 72, 100); run(0.05);
    float g = E.voice[0].glide_freq;
    printf("portamento: %.1f Hz on the way from 130.8 to 523.3 Hz\n", g);
    CHECK(g > 135.f && g < 500.f, "portamento");

    printf(fails ? "%d FAILED\n" : "all performance tests passed\n", fails);
    return fails != 0;
}

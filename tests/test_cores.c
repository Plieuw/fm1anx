/* Host-only worker. Compare the complete stereo stream across schedules. */
#define _POSIX_C_SOURCE 200809L
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "fm1anx_perf.h"
#include "an1x_presets.h"

static atomic_int state;
static void (*work)(uint32_t);
static uint32_t arg;
static int fault, cancelled;
static unsigned sends;
static fm1anx_engine_t engine;
static fm1anx_perf_t perf;
static fm1anx_fx_t fx;

static void *worker(void *unused)
{
    (void)unused;
    for (;;) {
        int s = atomic_load(&state);
        if (s == 2) return NULL;
        if (s == 1) {
            work(arg);
            atomic_store(&state, 0);
        }
    }
}

static int submit(void (*fn)(uint32_t), uint32_t a)
{
    if (atomic_load(&state) || cancelled) abort();
    sends++;
    if (fault && sends % 7 == 0) return 0;
    if (fault && sends % 11 == 0) { cancelled = 1; return 1; }
    work = fn;
    arg = a;
    atomic_store(&state, 1);
    return 1;
}

static int join(void)
{
    if (cancelled) { cancelled = 0; return 1; }
    while (atomic_load(&state)) {}
    return 0;
}

enum { N = 8192 };
static float ref[2][N], got[2][N];

static void render(int preset, int mode, float out[2][N])
{
    an1x_voice_t patch;
    if (!an1x_preset(preset, &patch)) abort();
    fm1anx_init(&engine, 44100.f, FM1ANX_MAX_VOICES);
    fm1anx_fx_init(&fx, 44100.f);
    fm1anx_perf_init(&perf, &engine, &fx, 44100.f);
    fm1anx_perf_set_patch(&perf, &patch);
    fault = mode == 2;
    if (mode) fm1anx_set_worker(&engine, submit, join);
    for (int i = 0; i < 32; ++i) {
        if (i >= 1 && i <= 10) fm1anx_perf_note_on(&perf, 42+i, 90+i);
        if (i >= 20 && i < 30) fm1anx_perf_note_off(&perf, 43+i-20);
        int start = i*256, cut = i+1;
        fm1anx_perf_process(&perf, out[0]+start, out[1]+start, cut);
        fm1anx_perf_process(&perf, out[0]+start+cut, out[1]+start+cut, 256-cut);
    }
    if (atomic_load(&state) || cancelled) abort();
}

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

int main(int argc, char **argv)
{
    pthread_t thread;
    if (pthread_create(&thread, NULL, worker, NULL)) return 2;
    int bench = argc > 1 && !strcmp(argv[1], "--bench");
    int dump = argc > 1 && !strcmp(argv[1], "--dump");
    double begin = now();
    for (int i = 0; i < AN1X_PRESETS; i++) {
        if (!bench) render(i, 0, ref);
        for (int m = 1; m <= (bench ? 1 : 2); ++m) {
            render(i, m, got);
            if (!bench && memcmp(ref, got, sizeof got)) {
                fprintf(stderr, "Stereo mismatch on A%03d mode %d\n", i+1, m);
                return 1;
            }
        }
        if (dump && fwrite(ref, sizeof ref, 1, stdout) != 1) return 2;
    }
    atomic_store(&state, 2);
    pthread_join(thread, NULL);
    fprintf(stderr, "%s %d presets, %u dispatch attempts, %.3f seconds\n",
            bench ? "Timed" : "Verified", AN1X_PRESETS, sends, now()-begin);
    return sends ? 0 : 1;
}

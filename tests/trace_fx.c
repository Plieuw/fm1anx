/* Compile with either the factory sweep or tests/song.c. */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include "fm1anx_trace.h"
#include "fm1anx_perf.h"
#include "an1x_presets.h"

static double energy[TAPS];
static float peak[TAPS];
static unsigned long count[TAPS], knee, stores, saturated[3];
static const fm1anx_fx_t *active;
static const char *names[] = {"pretrim","input","bus24","variation","low","mid","eq","delay","reverb","sum","output"};

void trace_begin(const void *fx) { active = fx; }

void trace_store(const void *line, float v)
{
    if (!isfinite(v)) abort();
    stores++;
    if (v > 32767.f || v < -32768.f) {
        if (line == &active->var_l || line == &active->var_r) saturated[0]++;
        else if (line == &active->dly_l || line == &active->dly_r) saturated[1]++;
        else saturated[2]++;
    }
}

static void report(const char *id)
{
    for (int i = 0; i < TAPS; i++) {
        if (!count[i]) abort();
        printf("%s,%s,%lu,%.7g,%.7g,%lu,%lu,%lu,%lu,%lu\n",id,names[i],count[i],peak[i],
               sqrt(energy[i]/count[i]),knee,saturated[0],saturated[1],saturated[2],stores);
        energy[i] = peak[i] = count[i] = 0;
    }
    knee = stores = 0;
    memset(saturated,0,sizeof saturated);
}

#ifdef TRACE_SONG
static void finish(void) { report("demo"); }
#endif

void trace_pair(int i, float l, float r)
{
#ifdef TRACE_SONG
    static int started;
    if (!started) { started = 1; atexit(finish); }
#endif
    if (!isfinite(l) || !isfinite(r)) abort();
    energy[i] += (double)l*l + (double)r*r;
    count[i] += 2;
    if (fabsf(l) > peak[i]) peak[i] = fabsf(l);
    if (fabsf(r) > peak[i]) peak[i] = fabsf(r);
    if (i == SUM) knee += (fabsf(l) > .75f) + (fabsf(r) > .75f);
}

#ifndef TRACE_SONG
int main(int argc, char **argv)
{
    int bank = argc == 2 && !strcmp(argv[1], "--stdin");
    if (argc == 2 && !strcmp(argv[1], "--eq")) {
        for (int i = 0; i <= 60; ++i) printf("%.0f%c",fm1anx_fx_xg_freq(i),i == 60 ? '\n' : ' ');
        for (int band = 0; band < 2; ++band) {
            static fm1anx_fx_t fx;
            an1x_voice_t a;
            if (!an1x_preset(0,&a)) return 1;
            fm1anx_fx_init(&fx,44100.f);
            for (int i = -12; i <= 12; ++i) {
                a.common[0x29 + band*2] = 64 + i;
                fm1anx_fx_from_patch(&fx,&a);
                printf("%.0f%c",fx.s.eq_g[band],i == 12 ? '\n' : ' ');
            }
        }
        return 0;
    }
    if (argc > 1 && !bank) return 2;
    static fm1anx_engine_t e;
    static fm1anx_perf_t pf;
    static fm1anx_fx_t fx;
    puts("preset,tap,channel_samples,peak,rms,sum_above_knee,var_clamps,dly_clamps,rev_clamps,line_writes");
    for (int i = 0; i < AN1X_PRESETS; i++) {
        an1x_voice_t a;
        if (bank) {
            if (fread(a.common,1,sizeof a.common,stdin) != sizeof a.common ||
                fread(a.free_eg,1,sizeof a.free_eg,stdin) != sizeof a.free_eg ||
                fread(a.scene,1,sizeof a.scene,stdin) != sizeof a.scene ||
                fread(a.seq,1,sizeof a.seq,stdin) != sizeof a.seq) return 2;
            a.have = 31;
        } else if (!an1x_preset(i, &a)) return 1;
        char id[32];
        snprintf(id, sizeof id, "%03d %.10s",i+1,(char *)a.common);
        for (char *p = id; *p; ++p) if (*p == ',') *p = ' ';
        fm1anx_init(&e,44100.f,FM1ANX_MAX_VOICES);
        fm1anx_fx_init(&fx,44100.f);
        fm1anx_perf_init(&pf,&e,&fx,44100.f);
        fm1anx_perf_set_patch(&pf,&a);
        fm1anx_perf_note_on(&pf,48,100);
        for (int j = 0; j < 5512; j++) {
            float l[32], r[32];
            if (j == 4134) fm1anx_perf_note_off(&pf,48);
            fm1anx_perf_process(&pf,l,r,32);
        }
        report(id);
    }
    return 0;
}
#endif

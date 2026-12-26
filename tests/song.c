#define _POSIX_C_SOURCE 199309L
/* fm1anx: plays one of the AN1x's demo songs (an event list from tools/an1x_extract.py demos) through the engine
 * with the demo voices, for comparing with a recording of the AN1x playing it:
 *   ./build/song demovoices.syx patterns.syx Song.txt out.wav [ticks a second]
 * Events: "tick status data..." (SysEx as one event). The demo sets the AN1x's receive channels 1 and 2 (system
 * 00 00 08 / 09): when they differ, a dual / split voice plays its scene-1 layer from channel 1, scene 2 from 2. A program change picks a demo voice; AN1x parameter changes edit it; other
 * makers' SysEx (the CS1x / XG lines) is skipped. The songs' ticks are a fixed 1/384 s (the tempo is written into
 * them: a 16th is 48 ticks at 120 BPM, 40 at 145), checked against recordings of the AN1x; [rate] overrides it.
 * plieuwski */
#include <math.h>
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include "an1x_sysex.h"
#include "fm1anx_engine.h"
#include "fm1anx_fx.h"
#include "fm1anx_perf.h"
#define SR 44100

static an1x_voice_t voices[128], cur;
static uint8_t upat[128 * AN1X_SEQ_SIZE];
static void (*pend)(uint32_t); static uint32_t pend_a;   /* a stand-in second core (TWO=1): the job runs at wait() */
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
/* CPU=1: the block's time as two cores would take it: each handoff costs the longer of the main core's span (run to
 * wait) and the job; the rest is serial */
static double t_run, t_crit, t_main, t_work;
static int fake_run(void (*fn)(uint32_t), uint32_t a) { pend = fn; pend_a = a; t_run = now_s(); return 1; }
static int fake_wait(void)
{
    double t0 = now_s(), span = t0 - t_run;
    if (pend) pend(pend_a);
    pend = 0;
    double job = now_s() - t0;
    t_main += span; t_work += job; t_crit += (span > job ? span : job) - span;   /* the main span is counted below */
    return 0;
}
static void load(const char *path, int patterns)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(1); }
    static uint8_t buf[AN1X_SYSEX_MAX];
    an1x_sysex_rx_t rx; an1x_sysex_rx_init(&rx, buf, sizeof buf);
    static an1x_voice_t tmp; an1x_sysex_info_t in; int c;
    while ((c = fgetc(f)) != EOF) {
        if (!an1x_sysex_rx_byte(&rx, (uint8_t)c, &tmp, &in) || in.result != AN1X_OK) continue;
        if (!patterns && in.user_voice >= 0) voices[in.user_voice] = tmp;
        if (patterns && in.user_pattern >= 0) memcpy(upat + AN1X_SEQ_SIZE * in.user_pattern, in.data, AN1X_SEQ_SIZE);
    }
    fclose(f);
}

typedef struct { long tick; int n; uint8_t b[64]; } ev_t;

int main(int argc, char **argv)
{
    if (argc < 5) { fprintf(stderr, "usage: %s voices.syx patterns.syx song.txt out.wav [ticks a second]\n", argv[0]); return 1; }
    load(argv[1], 0);
    load(argv[2], 1);
    FILE *f = fopen(argv[3], "r");
    static ev_t ev[20000]; int ne = 0; char line[512];
    while (ne < 20000 && fgets(line, sizeof line, f)) {
        char *p = line; ev[ne].tick = strtol(p, &p, 10); ev[ne].n = 0;
        while (*p && ev[ne].n < 64) { char *q; long v = strtol(p, &q, 16); if (q == p) break; ev[ne].b[ev[ne].n++] = (uint8_t)v; p = q; }
        if (ev[ne].n) ne++;
    }
    fclose(f);
    double tps = argc > 5 && atof(argv[5]) > 0 ? atof(argv[5]) : 384.0;
    static fm1anx_engine_t eng; static fm1anx_fx_t fx; static fm1anx_perf_t pf;
    fm1anx_init(&eng, SR, FM1ANX_MAX_VOICES); if (getenv("TWO")) fm1anx_set_worker(&eng, fake_run, fake_wait); fm1anx_fx_init(&fx, SR); fm1anx_perf_init(&pf, &eng, getenv("NOFX") ? 0 : &fx, SR);
    fm1anx_perf_set_user_patterns(&pf, upat);
    for (int k = 0; k < 128; k++) for (int c = 0; c < 2; c++) {
        if (getenv("NOFB")) voices[k].scene[c][AN1X_S_VCA_FEEDBACK] = 0;
        if (getenv("NORING")) voices[k].scene[c][AN1X_S_RING] = 0;
    }
    if (getenv("DUMP")) { int k = atoi(getenv("DUMP"));
        for (int c = 0; c < 2; c++) { printf("S%d:", c + 1); for (int j = 0; j < AN1X_SCENE_SIZE; j++) printf(" %02x:%d", j, voices[k].scene[c][j]); printf("\n"); }
        printf("have %d\n", voices[k].have); printf("FE:"); for (int j = 0; j < 24; j++) printf(" %d", voices[k].free_eg[j]); printf("\n"); printf("C:"); for (int j = 0; j < AN1X_COMMON_SIZE; j++) printf(" %02x:%d", j, voices[k].common[j]); printf("\n"); return 0; }
    cur = voices[0];
    fm1anx_perf_set_patch(&pf, &cur);
    float bpm = 120.f;
    long last = ev[ne - 1].tick;
    double spt = 1.0 / tps;
    /* the song's length in samples: found as it plays (tempo may change), with 4 s of tail */
    size_t cap = (size_t)SR * 400, ns = 0;
    int16_t *pcm = malloc(cap * sizeof(int16_t));
    static float l[FM1ANX_BLOCK], r[FM1ANX_BLOCK];
    int rcv[2] = {0, 0};                                 /* receive channels 1 / 2 (dual / split: one layer each) */
    double t_now = 0.0; int ei = 0; long tick_at = 0; double t_tick = 0.0;
    while (ns + FM1ANX_BLOCK < cap) {
        double t_end = t_now + (double)FM1ANX_BLOCK / SR;
        while (ei < ne && t_tick + (double)(ev[ei].tick - tick_at) * spt <= t_end) {
            const ev_t *e = &ev[ei];
            t_tick += (double)(e->tick - tick_at) * spt; tick_at = e->tick;
            uint8_t st = e->b[0] & 0xF0;
            int ch = e->b[0] & 15;
            pf.e->layer_only = (int8_t)(rcv[0] == rcv[1] ? -1 : ch == rcv[0] ? 0 : ch == rcv[1] ? 1 : -1);
            if (getenv("LAYER")) pf.e->layer_only = (int8_t)atoi(getenv("LAYER"));
            if (e->b[0] == 0xF0) {
                if (e->n == 9 && e->b[1] == 0x43 && (e->b[2] & 0xF0) == 0x10 && e->b[3] == AN1X_MODEL_ID && e->b[4] == 0 && e->b[5] == 0
                    && (e->b[6] == 8 || e->b[6] == 9)) rcv[e->b[6] - 8] = e->b[7];   /* system: receive channel 1 / 2 */
                else if (e->n > 3 && e->b[1] == 0x43 && e->b[3] == AN1X_MODEL_ID) {
                    an1x_sysex_info_t in = an1x_sysex_parse(e->b, (size_t)e->n, &cur);
                    if (in.result == AN1X_OK && in.updated) fm1anx_perf_refresh(&pf);
                }
            } else if (st == 0xC0) {
                cur = voices[e->b[1] & 127];
                fm1anx_perf_set_patch(&pf, &cur);
                bpm = (float)((cur.common[0x10] << 7) | cur.common[0x11]);
                if (getenv("KNOBS")) for (int k = 1; k <= 8; k++) { int pa, de; const char *nm;
                    if (fm1anx_perf_knob_info(&pf, k, &pa, &de, &nm)) fprintf(stderr, "knob%d -> %s depth %d\n", k, nm, de); }
                if (getenv("KNOBS")) for (int k = 0; k < 16; k++) if (pf.mx[0][k].dest) fprintf(stderr, "mx S1 src %d dest %d depth %.0f\n", pf.mx[0][k].src, pf.mx[0][k].dest, (double)pf.mx[0][k].depth);
            } else if (st == 0x90 && e->b[2]) fm1anx_perf_note_on(&pf, e->b[1], e->b[2]);
            else if (st == 0x80 || st == 0x90) fm1anx_perf_note_off(&pf, e->b[1]);
            else if (st == 0xB0) { if (!(getenv("NOKNOB") && e->b[1] >= 41 && e->b[1] <= 48) && !(getenv("NOPAN") && e->b[1] == 10)) fm1anx_perf_cc(&pf, e->b[1], e->b[2]); }
            else if (st == 0xD0) fm1anx_perf_aftertouch(&pf, e->b[1]);
            else if (st == 0xE0) fm1anx_perf_pitchbend(&pf, e->b[1] | e->b[2] << 7);
            ei++;
        }
        pf.independent_rx = rcv[0] != rcv[1] && rcv[0] < 16 && rcv[1] < 16;
        pf.e->layer_only = -1; /* End packet routing before sequencer playback. */
        static int cpu = -1; if (cpu < 0) cpu = getenv("CPU") != 0;
        double t0 = cpu ? now_s() : 0.0; t_crit = t_main = t_work = 0.0;
        fm1anx_perf_process(&pf, l, r, FM1ANX_BLOCK);
        if (cpu) {                                       /* the block on two cores (and the worker's share), % of real time */
            static double sc, sw, wc; static int nb, vmax; static double tot_c, tot_t; double tb = (double)FM1ANX_BLOCK / SR;
            double all = now_s() - t0, crit = all - t_work + t_crit;            /* serial + main + the jobs' excess */
            sc += crit; sw += t_work; if (crit > wc) wc = crit; tot_c += crit; tot_t += tb;
            int nv = 0; for (int k = 0; k < eng.nvoices; k++) nv += eng.voice[k].aeg.stage != 0; if (nv > vmax) vmax = nv;
            if (++nb * tb >= 0.5) { fprintf(stderr, "cpu %5.2f s two-core %5.1f%% (worst block %5.1f%%) worker %5.1f%% voices %d\n", t_now, 100 * sc / (nb * tb), 100 * wc / tb, 100 * sw / (nb * tb), vmax); sc = sw = wc = 0; nb = vmax = 0; }
            static double tm_s, tw_s, ts_s; static long hand; tm_s += t_main; tw_s += t_work; ts_s += all - t_work - t_main; hand += t_main > 0;
            if (ei >= ne && t_now > t_tick + 3.9) fprintf(stderr, "cpu mean two-core %.2f%% serial %.2f%% main spans %.2f%% jobs %.2f%% (blocks with a handoff %ld)\n",
                100 * tot_c / tot_t, 100 * ts_s / tot_t, 100 * tm_s / tot_t, 100 * tw_s / tot_t, hand);
        }
        if (getenv("VDBG")) { static double nxt = 0; if (t_now >= nxt) { nxt += 0.5; fprintf(stderr, "%5.1f", t_now);
            for (int k = 0; k < eng.nvoices; k++) { fm1anx_voice_t *v = &eng.voice[k]; if (v->note >= 0) fprintf(stderr, " n%d/L%d g%d a%.2f f%.2f", v->note, v->layer, v->gate, (double)v->aeg.level, (double)v->feg.level); }
            fprintf(stderr, "\n"); } }
        for (int i = 0; i < FM1ANX_BLOCK; i++) {
            float m = 0.5f * (l[i] + r[i]);
            m = m > 1.f ? 1.f : m < -1.f ? -1.f : m;
            pcm[ns++] = (int16_t)lrintf(m * 32767.f);
        }
        t_now = t_end;
        if (ei >= ne && t_now > t_tick + 4.0) break;
    }
    (void)last;
    FILE *o = fopen(argv[4], "wb");
    uint32_t bytes = (uint32_t)(ns * 2), x;
    fwrite("RIFF", 1, 4, o); x = 36 + bytes; fwrite(&x, 4, 1, o); fwrite("WAVEfmt ", 1, 8, o);
    x = 16; fwrite(&x, 4, 1, o); uint16_t h = 1; fwrite(&h, 2, 1, o); fwrite(&h, 2, 1, o);
    x = SR; fwrite(&x, 4, 1, o); x = SR * 2; fwrite(&x, 4, 1, o); h = 2; fwrite(&h, 2, 1, o); h = 16; fwrite(&h, 2, 1, o);
    fwrite("data", 1, 4, o); fwrite(&bytes, 4, 1, o); fwrite(pcm, 2, ns, o); fclose(o);
    printf("%s: %.1f s at %.0f BPM, %d events\n", argv[3], (double)ns / SR, bpm, ne);
    return 0;
}

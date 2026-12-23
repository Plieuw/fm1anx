/* Host-only probe. Use production conversions, including their rounding. */
#include <math.h>
#include <stdio.h>
#include "../firmware/engine/fm1anx_engine.c"

int main(void)
{
    edge_init();
    for (int i = 0; i < 128; ++i) {
        printf("coarse %ld\n", lround(log2((double)osc_ratio(i,64))*4096));
        if (i <= 100)
            printf("fine %ld\n", lround(log2((double)osc_ratio(64,i+14))*4096));
        printf("sync %ld\n", lround(sync_pitch(i)*4096./24));
        printf("eg %d\n", (int)env_code(i));
        printf("cutoff %d\n", cutoff_word(i));
        if (i)
            printf("hpf %d\n", grid(32768.f*(1.f-expf(-2.f*PI_F*hpf_hz(i)/44100.f))));
    }
    /* Force codes 1..1024 at constant volume, isolating the mantissa. */
    for (int i = 1; i <= 1024; ++i)
        printf("vca %ld\n", lround(h8_vca(127.f,i/32.f,95)*32768.));
    for (int i = 0; i < 4096; ++i) {
        printf("sine %ld\n", lround(voice_sine((uint32_t)i<<20)*32767.));
        printf("octave %d\n", -(int)(16384.f*pitch_ratio(i)));
    }
    for (int i = 0; i < 256; ++i)
        printf("lfo %u\n", (unsigned)(lfo_step(i+1,44100)>>12));
    return 0;
}

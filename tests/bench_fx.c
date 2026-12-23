/* Host A/B for FX edits. --dump emits interleaved blocks of L then R
 * floats. Compare both revisions using identical compiler and flags. */
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include "fm1anx_fx.h"

static fm1anx_fx_t fx;
int main(int argc, char **argv)
{
    int dump = argc == 2 && !strcmp(argv[1], "--dump");
    clock_t start = clock();
    unsigned frames = 0;
    for (int i = 0; i < 36; ++i) {
        fm1anx_fx_init(&fx, i < 18 ? 44100.f : 48000.f);
        fx.s.dly_type = i % FX_DLY_COUNT;
        fx.s.rev_type = i % FX_REV_COUNT;
        fx.s.var_type = i % FX_VAR_COUNT;
        fx.s.var_wet = 0.375f;
        fx.s.dly_return = fx.s.rev_return = 0.55f;
        fx.s.rev_er = 0.f;
        fx.s.dly_note = 5;
        fm1anx_fx_apply(&fx);
        for (int block = 0; block < 4096; block++) {
            if (block == 1024) fm1anx_fx_set_tempo(&fx, 155.f);
            if (block == 2048) {
                fx.s.rev_predelay_ms = 87.5f;
                fx.s.dly_ms[0] = 18.5f;
                fm1anx_fx_apply(&fx);
            }
            if (block == 3072) fm1anx_fx_set_tempo(&fx, 90.f);
            float l[32] = {0}, r[32] = {0}, out[2][32];
            if (block % 17 == 0) { l[0] = .45f; r[1] = -.25f; }
            int n = block % 101 ? 32 : 7;
            fm1anx_fx_process_stereo(&fx,l,r,out[0],out[1],n);
            for (int ch = 0; ch < 2; ch++) {
                for (int j = 0; j < n; ++j) if (!isfinite(out[ch][j])) return 1;
                if (dump && fwrite(out[ch],sizeof(float),n,stdout) != (size_t)n) return 2;
            }
            frames += n;
        }
    }
    fprintf(stderr,"%u frames %.4f s\n",frames,(double)(clock()-start)/CLOCKS_PER_SEC);
    return 0;
}

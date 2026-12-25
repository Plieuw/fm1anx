/* fm1anx: the built-in voices of bank A = Voltwerk 128 (build/gen_presets from app/site/Voltwerk128.syx). plieuwski */
#ifndef AN1X_PRESETS_H
#define AN1X_PRESETS_H
#include "an1x_voice.h"
#define AN1X_PRESETS 128
int an1x_preset(int n, an1x_voice_t *v);   /* n 0..127: 1 = done; 0 = none (v untouched) */
#endif

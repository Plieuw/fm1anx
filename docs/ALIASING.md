# Period-style oscillator aliasing

The four unique demo recordings were confirmed by the user to have the same recording gain. Their relative levels are useful; absolute digital gain is not independently calibrated. Other recordings may have unequal levels or recording distortion. Do not fit oscillator foldback to clipping in a full demo. The isolated-oscillator estimates in CALIBRATION.md are provisional targets, not a reconstruction of Yamaha DSP code.

## Host regression at 44.1 kHz

65536 samples, coherent fundamental, strongest non-harmonic component below 16 kHz relative to the strongest harmonic. The test includes the existing oscillator/mixer response. These synthetic settings are not necessarily the exact reference recording settings.

| Wave / setting | Previous | New |
|---|---:|---:|
| Saw 261.76 Hz | -65.1 dB | -65.1 dB |
| Square 440.76 Hz | -61.7 dB | -61.7 dB |
| Pulse 440.76 Hz, PW 10% | -50.6 dB | -43.1 dB |
| Saw sync 440.76 Hz, ratio 2.37 | -52.1 dB | -40.7 dB |
| Saw sync 1510.69 Hz, ratio 12.7 | -32.1 dB | -13.7 dB |

No gain correction, limiter, added noise, oversampling or DAC/MASTER changes are introduced by this oscillator revision. Existing output headroom protection stays in place. Four representative settings are guarded by broad ranges in tests/test_osc.c, not exact FFT amplitudes. Actual FM-1 CPU load and similarity to the physical AN1x still require hardware testing.

For further calibration, record isolated saw, narrow pulse and sync at known pitches, widths and slave ratios, with filters open, effects off, and a constant unclipped recording gain. Use the same settings on FM-1. Compare harmonic-relative alias energy and the musical level differences before adjusting any output gain.

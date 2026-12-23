# DSP 2.5 listening build

Based on 2.1 diagnostics. Retains the five meters, worker indicator, Master and final DAC. The 2.0 installer stays separate. No Yamaha binary, patches or audio are needed to build.

* 2.2 rounds VCO pitch and Fine separately at 4096 units per octave. Sync pitch uses a 4096/24 word per semitone and keeps the existing audible ratio. The two Edge control curves are approximated in the existing oscillator.
* 2.3 uses linear oscillator gains normalized to the old full-scale reference. Noise retains its measured gain curve. Feedback uses the H8 171 multiplier with a provisional scale of 19000. Feedback is still tapped before trim and pan.
* 2.4 uses rounded cutoff words, an HPF coefficient model and a 35 percent blend of exponential interpolation between the existing resonance anchors. At the top two settings the oscillator floor now reaches 0.05, fading with other sources. No autonomous excitation.
* 2.5 models FM depth as signed square times eight with the existing peak index. EG codes follow round(13 + 241 * (x/127)^0.7). The conversion to seconds is interpolated between calibrated anchors. LFO rate uses a piecewise fit with an estimated clock divisor.

Based on observations on a private v1.04 image and the step mapping at https://github.com/musicastudio/VOP3/blob/main/docs/an1x_param_map.md . These transfer functions feed the FM1 engine. Physical CPU performance and authenticity remain unverified.

Host tests: all 128 ROM voices finite with signal present at MIDI 60, velocity 100, maximum master over 1380 blocks. Peak 0.993782. For listening, compare 007, 071, 119, 013, 039, 057 and 095 at low monitoring level first. Factory 039 is considerably louder. Monitor the voice budget and xruns.

Mean absolute normalized seven-band errors in dB (2.0 to 2.5, lower is closer) were 2.77 to 3.73 for Slapper, 3.08 to 2.30 for Hardcore, 4.11 to 5.33 for Sprinkler and 1.70 to 1.34 for Wonder. Two regressions remain for the next listening pass.

# fm1anx effects (AN1x / XG-era Yamaha)

Code: `firmware/engine/fm1anx_fx.[ch]`, written from scratch.
The chain follows the AN1x's four blocks:

```
engine (stereo) ─► Variation (insertion, D:W per scene) ─► 3-band EQ ─┬──────────────► out L/R
                                                                    ├─► Delay  ─ return ─┤
                                                                    └─► Reverb ─ return ─┘
                                                  (delay → reverb when serial)
```

## 1997 effect-DSP style
- **16-bit delay memory** that saturates on write, like the DRAM of Yamaha effect DSPs of that time.
- Chorus/flanger taps with linear interpolation. LFOs at block rate (32 samples) with linear interpolation, coefficients precomputed.
- **Reverb:** Dattorro tank (J. Dattorro, *Effect Design Part 1*, JAES 1997), sized per type, with a modulated allpass, damping, early-reflection taps for halls/rooms/stages, and reverb HPF/LPF.
- Pitch change: two-tap pitch shifter with triangular crossfade, as hardware of that time used.
- Denormal guard per block, independent of FPU mode.

## Types
| Block | Types |
|---|---|
| Variation (17) | Chorus 1/2, Flanger, Symphonic, Phaser, Auto Pan, Rotary Sp, Pitch Change, Aural Exciter, Compressor, Wah, Dist, Overdrive, Amp Sim, Dist→Rotary, Comp→Dist, Wah→Dist (see below) |
| Delay (9) | Delay LCR, Delay LR, Echo, Cross Delay, Tempo Delay, Early Ref 1/2, Gate Reverb, Reverse Gate |
| Reverb (12) | Hall 1/2/3, Room 1/2, Stage 1/2, Plate, White Room, Tunnel, Canyon, Basement |

## Variation, built like an XG variation block (1997)

The variation follows the XG effect structure of the Yamaha generation of that time (MU90 / AN1x):
every type has fixed parameters in XG order, as 7-bit data that goes through the official XG data tables:

- **table #1 LFO frequency** (0.00 to 39.7 Hz, 128 steps; resolution gets coarser at higher speeds) and **table #2 modulation delay offset** (0.1 ms steps up to 10 ms, then up to 50 ms): taken exactly from Yamaha's XG data list.
- **table #3 EQ frequency** (20·10^(i/20) Hz, matching the published points 32 Hz, 500 Hz, 2 kHz, 10 kHz, 16 kHz).
- The LFO reads a **256-entry sine ROM table** from a 32-bit phase, updated per block and interpolated.
- Wet paths through **16-bit delay memory**, feedback saturated like a fixed-point accumulator.
- Modulation types have their own **2-band shelving EQ** on the wet signal (XG P6–P9), flat unless set.
- Distortion **without oversampling** (aliasing as on hardware of that time), with XG "edge" (clip curve soft → hard) and AC coupling afterwards.
- Rotary: the **single-rotor** XG rotary speaker (Doppler + AM, rotation from table #1), not a later 2-way Leslie.

| Type | Parameters (XG order, from the AN1x common block) |
|---|---|
| Chorus 1/2, Flanger | P1 LFO freq, P2 LFO depth, P3 FB level (−63..+63), P4 delay offset (table #2). Chorus 1 L/R 90°, Chorus 2 180° |
| Symphonic | P1 LFO freq, P2 depth, P3 delay offset (4-phase celeste) |
| Phaser | P1 LFO freq, P2 depth, P3 phase shift offset, P4 FB level. Stereo, 8 stages, L/R 90° |
| Auto Pan | P1 LFO freq, P2 L/R depth, P3 F/R depth, P4 direction (L↔R, L→R, L←R, Lturn, Rturn, L/R) |
| Rotary | P1 rotation (table #1), P2 depth |
| Pitch Change | P1 pitch (−24..+24), two taps with triangular crossfade |
| Aural Exciter | P1 HPF cutoff (table #3), P2 drive, P3 mix |
| Compressor | P1 attack, P2 release, P3 threshold (dB), P4 ratio (1.0/1.5/2/3/5/7/10/20), P5 output level, plus make-up |
| Wah | P1 LFO freq, P2 depth, P3 cutoff offset, P4 resonance (Chamberlin, 2×) |
| Dist / Overdrive / Amp Sim | P1 drive, P2 EQ low freq, P3 EQ low gain, P4 LPF cutoff, P5 output, P6 edge. Amp Sim: stack/combo/tube voicing |

**Correction from the AN1x Data List:** the variation parameters are AN1x-specific 2-byte values (full value, signed ones with offset 128):
Chorus = Mod Freq, PM Depth 0–100, AM Type, Dly Offset 0–50.0 ms; Flanger = Mod Freq, Depth, Dly Offset 0–15.5 ms, FB −99..+99;
Symphonic = Mod Freq, Depth, Dly Offset 0–45 ms; Rotary = Speed, Depth, HPF, LPF; Compressor = Attack, Release, Threshold, Ratio, Out Level;
Distortion = Drive, Mid Freq, Mid Gain, High Freq, High Gain, Out Level. Example: chorus delay offset 194 = 19.4 ms, flanger FB 167 = +39.
The table above lists the XG order; for the types in this list fm1anx follows the AN1x order.
Test: all 17 types on a saw (no NaN, levels −7 to +5 dB, tails die out); all 128 voices with FX are stable.

## AN1x parameters → effects

| Byte | Meaning | Status |
|---|---|---|
| scene 0x42 | **Variation dry/wet** (1 dry, 64 D=W, 127 wet), morphs with the scene | sure: Init Normal 1, Strings/EP 64, Organ 127 |
| common 0x1A | Variation type (list above, 0-based) | sure: Init Organ = 6 = Rotary |
| 0x1C… 2-byte pairs | Variation P1–P6 in XG order, low byte = XG data (see table above) | likely, matches XG order for all types in the backup |
| 0x28–0x2E | EQ: low freq, low gain, mid freq, mid gain, mid Q, high freq, high gain (rounded 20 Hz–20 kHz selectors, gain 52–76 = −12 to +12 dB in 1 dB steps) | likely: Init Strings/Brass boost low/high |
| 0x2F | Dly-Rev connection: 0 serial, 1 parallel | sure (Data List) |
| 0x30 / 0x31 | Delay type / return | sure (types 0–4 in use, return varies) |
| 0x32… 7×14-bit | Delay params per type: LCR = L, R, C (0.1 ms), FB delay, FB level, C level; LR = L, R, FB1, FB2, FB level; Echo/Cross = L dly, L FB, R dly, R FB; Tempo = note value, FB | times sure (Init Sync 250/500 ms), levels estimated, FB clamped at 85% |
| 0x40 / 0x41 | Reverb type / return | sure |
| 0x43, 0x45, 0x47 | Rev time (XG index → 0.3 to 30 s), high damp (1–10), diffusion (0–10) | likely, matches the LCD order |
| 0x48/0x49 | Initial delay (14-bit, 0.1 ms) | likely |
| 0x4B, 0x4D, 0x4F | Er:Rev balance, HPF, LPF (freq index) | likely |

## Tests
- `./build/render backup.syx N out.wav` renders in stereo with the patch's effects (`dry` as a 4th argument turns them off).
- All 128 voices from a real backup with FX: no NaN, all tails die out. Long tails come only from patches with reverb times of 21–25 s or with delay feedback of 86–97%.
- Speed on x86: 87–300× realtime including FX. The reverb is the heaviest part. On the FM-1 the FX may need to run at half rate if the CPU budget is tight.

## Memory
~270 KB at 48 kHz (delay 2 × 0.75 s, reverb 60k samples, variation 2 × 4096, all 16-bit). Can be reduced with `FM1ANX_FX_*_LEN`.

### Stereo drive and synthesis reference

[OpenAM-AN1x](https://github.com/alanmarcero/OpenAM-AN1x/tree/005a31608b5695e97099f0e8ddda224f6521b94c/src/hw) informs the EQ decoding and independent left/right drive paths. Distortion, Overdrive and Amp Sim now retain stereo through their input, clipping, cabinet and EQ stages. Overdrive adds asymmetric shaping and a 4.2 kHz roll-off. The AN1x manual (p. 79) places delay and reverb after EQ, so FM1 retains that order.

The ladder feedback shoulder approximates VOP3 soft saturation with the existing FM1 ceiling. Fast amplitude envelope segments advance per sample to a crossing target. Filter modulation uses the average of the two envelope endpoints per control interval. Segment times come from the project's previous recordings. These are models, not ROM-derived coefficients.

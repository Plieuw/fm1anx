# fm1anx effects (AN1x / XG-era Yamaha)

Code: `firmware/engine/fm1anx_fx.[ch]`, written from scratch.
The chain follows the AN1x's four blocks:

```
engine (mono) ─► Variation (insertion, D:W per scene) ─► 3-band EQ ─┬──────────────► out L/R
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
| Variation (17) | Chorus 1/2, Flanger, Symphonic, Phaser (8 stages), Auto Pan, Rotary Sp (horn/drum split at 800 Hz, Doppler + AM, slow/fast with inertia), Pitch Change, Aural Exciter, Compressor, Wah (auto), Dist, Overdrive, Amp Sim, Dist→Rotary, Comp→Dist, Wah→Dist |
| Delay (9) | Delay LCR, Delay LR, Echo, Cross Delay, Tempo Delay, Early Ref 1/2, Gate Reverb, Reverse Gate |
| Reverb (12) | Hall 1/2/3, Room 1/2, Stage 1/2, Plate, White Room, Tunnel, Canyon, Basement |

## AN1x parameters → effects

| Byte | Meaning | Status |
|---|---|---|
| scene 0x42 | **Variation dry/wet** (1 dry, 64 D=W, 127 wet), morphs with the scene | sure: Init Normal 1, Strings/EP 64, Organ 127 |
| common 0x1A | Variation type (list above, 0-based) | sure: Init Organ = 6 = Rotary |
| 0x1C… 14-bit pairs | Variation P1 rate (XG LFO index), P2 depth, P3 feedback (not decoded yet, 0.15), P4 delay offset (0.1 ms) | likely |
| 0x28–0x2E | EQ: low freq, low gain, mid freq, mid gain, mid Q, high freq, high gain (freq index → 20·10^(i/20) Hz, gain 64 = 0, ±12 dB) | likely: Init Strings/Brass boost low/high |
| 0x2F | delay → reverb serial | estimate |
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

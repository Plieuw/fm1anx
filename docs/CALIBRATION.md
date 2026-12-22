# Calibration against AN1x recordings

Rule: documentation first, recordings as reference only (they carry the DAC, output stage and noise floor,
which are not modelled). Curves the manual leaves open are fitted, everything else follows the manual.

Recordings made by the user on their own AN1x (Dec 2026, 44.1 kHz mono). Not committed; analysed locally.
Settings (confirmed by the user): Init Normal (saw, LPF24), middle C (MIDI 60), cutoff 0, FEG depth +127,
attack 0 / decay 127 / sustain 0 / release 0 for the decay sweeps; the attack sweep the same with attack 127.

## What was measured

| Recording | Finding | Engine change |
|---|---|---|
| filter decay max, res +102 | Self-oscillation tracks the cutoff: log-frequency falls as `base + D·e^(−t/τ)` with τ = 10.6 s, D = 15.9 oct, start clipped at ~18 kHz | decay τ = 1.05·t(v); FEG depth +127 = 15.9 oct; top ~18 kHz; ladder tuned so it self-oscillates at the cutoff |
| Init EP (AEG decay 92, sustain 0) | amplitude falls ~11 dB/s → τ ≈ 0.8 s | same law: t(92) = 0.79 s |
| filter attack max (sustain 0, decay 127) | cutoff reaches the 18 kHz top ~3 s after the key (env ≈ 0.69 with depth +127); rise is close to linear in octaves | attack τ = 0.37·t(v) (overshoot to 1.25); matches from 2 s on, the first second rises a bit faster on the AN1x |
| decay sweeps res −12 / 0 / +50 / +90 / +102 | the fundamental stays at the same level at every resonance (no bass loss); peak +0.5 / +13 / ~+30 dB, self-oscillation only at +102; res −12 puts the −12 dB point ~0.65 oct lower than res 0 | passband compensation; feedback table per displayed resonance |
| same | at res 0 the −12 dB point sits ~0.8 oct above the res +102 oscillation pitch | resonance pulls the ladder frequency down by up to 0.28 oct |
| Init Bass (cutoff 62, res 0, C3) | −12 dB point ≈ 400 Hz, slope h2 −6, h3 −11, h4 −18, h6 −30 dB | cutoff map 7.6 Hz·2^(v·10.5/127); ours now 0 −6 −12 −19 −28 −33 dB |
| res +102, VCA feedback 105 | +22 dB louder, symmetric clipping (odd harmonics), level falls as the filter closes | positive feedback into a saturating mixer (4× VCO headroom, after the DC cut) |
| Init 1–8 | used as a check (envelopes, brightness) | |
| waveforms saw / pulse / saw2 / mix (Init Normal, C4) | saw falls (ramp down, jump up); pulse +4.9 dB; saw2 identical to saw at PW 50 %; mix = falling ramp until PW, then flat (odd harmonics as the saw, even ones ~7 dB lower), +1.9 dB | saw polarity flipped; saw2 = saw with a knee at PW; mix rebuilt; slope changes are integrated (naive corner) |
| PW sweeps: pulse, saw2, mix (PWM by FEG) | pulse width runs to silence at the extremes; saw2 = saw + a second jump 0.4× as big at (PW − 50 %) (fits within 0.7 dB at every point of the sweep, −3.8 dB at the extreme); mix = saw + 0.65 × pulse(PW) (0.6 dB fit, −5.7 dB at the extremes). The flat half seen earlier in the mix waveform was the recording chain sagging square tops | saw2 and mix rebuilt, PW clamp widened to 0.2–99.8 % |
| FEG depth +24 / +32 (cutoff 0, decay 127) | fundamental attenuation at the key → +24 ≈ 3.3 oct, +32 ≈ 4.1 oct, +127 ≈ 16.1 oct: linear, 0.127 oct per step | FEG depth = 0.127 oct/step |
| sync pitch 9 → 63 (Init Sync) | at value 63 the slave sits at 38× the master (= +63 semitones), at 9 at ~1.7×: the value is semitones above the master | already so (sync pitch = value − 64 semitones) |
| ring mod (VCO2 +7) | both oscillator fundamentals are as loud as the difference tone: the ring works on unipolar signals, (s1+1)(s2+1); −2.9 dB vs one saw | ring = (s1·s2 + s1 + s2) × 0.47 |
| FM depth 9 → 63 (VCO2 +12 as modulator) | the strongest component climbs from 264 to 538 Hz before the spectrum turns chaotic: the modulator is unipolar, so depth also raises the carrier pitch; depth 9 barely changes anything | oscillator modulators unipolar (0..1); depth curve cubic (estimate until the value-to-time steps are known) |
| aliasing (saw C4, narrow pulse, sync) | ~−60 dB alias products on a C4 saw, ~−43 dB on a narrow pulse, ~−12 dB at high sync | BLIT kernel half-width 4 (−61 dB on a C4 saw), naive sync reset |
| LFO / pmod from Init | Init LFO1 (speed 88) cycles at ~1.7–1.9 Hz; pmod 64 swings several octaves | LFO power curve (88 → 1.9 Hz), pmod ±127 → ±8 octaves with a finer vibrato range (estimates) |
| saw edge sweep (manual) | harmonic k falls as r^(k-1) (geometric) from saw to a pure sine (2nd harmonic −65 dB); the fundamental rises +8.8 dB towards the sine | closed-form smooth saw (sum r^(k-1) sin kφ / k) where band-limited, else the BLIT wave through 2 one-poles; fundamental gain table; edge 100 = −0.05 dB/harmonic, edge 0 = sine, exponential in between (estimate) |
| saw + noise 127 | noise ~13 dB louder than the saw, near-Gaussian, peaks at the mixer ceiling, flat to 16 kHz | noise = sum of 4 uniforms, gain 2.9 at 127; mixer ceiling 8 (~14× saw rms) |
| all of the above | absolute levels: saw −29 dB rms, ceiling ~−6 dB peak | output gain 0.077: renders now sit at the same level as the recordings (saw −29.3 dB, VCA feedback −8.7, self-oscillation ≈ −19 dB) |
| factory presets 2, 5, 7, 55, 57, 59, 80, 83, 85, 123 | Uni-Bass loop 2.18 s and Csus4 loop 2.00 s match; Terraform runs in keyboard mode 3 (pattern select): the AN1x plays a preset pattern chosen by the key, ours plays the voice's own pattern | user patterns and the select/shift keyboard modes are now in (PERFORMANCE.md); the recorded Terraform pitches match its voice pattern 2 octaves down |

## Still different / open

- Res +102 together with strong VCA feedback: the previous build kept self-oscillating in the external feedback loop, whereas the AN1x recordings show suppression with saturation. The new provisional ladder correction reduces resonant feedback progressively under simultaneous high external feedback and internal drive; zero-feedback and zero-resonance test cases are sample-equivalent. A 44.1 kHz synthetic loop at cutoff 1 kHz, resonance +102 and VCA feedback 105 produces internal RMS 4.693 → 1.850. Exact interaction and Slapper's patch settings still require controlled A/B recordings.
- FM: the audible Edge boost formerly entered the unipolar oscillator FM tap unchecked. In particular Edge 0 on a saw yields a sinusoid with peak 1.753, which made the old control extend outside 0–1. Normalize the tap by its nominal boosted fundamental and bound it to 0–1; keep the oscillator's audio level, signed linear frequency-increment FM, and average pitch shift. The depth law, source waveform details and pitch scaling remain provisional, not DX7 phase modulation.
- Factory presets come out 5–13 dB quieter and somewhat darker than the recordings (WarmPoly, PolyTen, Sweep&S/H); Init voices match. Suspects: filter types other than LPF24 (LPF12/LPF18 not measured), FEG sustain curve, unison stacking.
- AEG sustain: aeg_ (from Init, sustain 64) gives level^1.8, now used; the preset level gap is therefore elsewhere.
- Sustain level curve: linear assumed.
- EG curve between the measured points (attack 127, decay 92 and 127) is the exponential law t(v); more points
  (e.g. decay 32 and 64) would confirm it.
- HPF uses the same cutoff map (not measured).
- Edge on pulse/mix/saw2: no recording; they use the 2-pole approximation (pulse at edge 0 is dark, not a pure sine).
- Step-SEQ shift base: manual says C2 (mode 1) and C4 (mode 3); the recordings fit if the keys pressed were known.

Tools used (local, not in the repo): spectral peak tracking per 0.5 s, harmonic-amplitude response with the
saw's 1/k removed, and renders of the same settings through the engine for side-by-side numbers.

## Silent sequencer / unison retrigger

A user reported a modem-like tone following MASTER level, especially on Uni-Bass with oscillator levels and resonance off. A synthetic host test reproduced stale state from a released resonant voice: the VCF, HPF and DC-coupling states stopped ticking when the AEG went idle, but remained in memory. A new sequencer note could replay this state with no sources active. At 48 kHz, the regression in tests/test_perf.c measures a peak of 0.07556 (single voice) and 0.37778 (mono unison), reduced to 0.000022 (the existing modeled DAC hiss) by clearing those states at the existing cold retrigger boundary. Audible and legato voices retain their state. The original factory Uni-Bass patch and FM-1 analog output have not been independently retested.

## Oscillator beating and the hardware budget

The [AN1x service manual](https://analogpolyphonic.com/public/files/yamaha-an1x-service-manual.pdf) shows two VOP3 tone generators and a separate MEG effects stage. The [owner's manual](https://data.yamaha.com/files/download/other_assets/3/333543/AN1xE1.PDF) documents voice allocation (p. 22), sync-dependent VCO1 waves (p. 61), Fine in cents (p. 62) and Unison Detune on VCO1 (p. 76).

- Retain ten voice slots, two voices per poly unison note or five per mono unison scene. Compute the static VCO1 ratio at note allocation and shared tuning once per render block. VCO2 retains its own Fine, PEG and pitch modulation. Plain Dual no longer receives the unison offset. Sync master and slave share VCO1 tuning. Existing 32-bit phase, block size, retrigger behavior and 1.5-cent total spread per detune unit are implementation choices. Hardware phase precision, reset policy and detune curve remain unverified.
- Sync VCO1 codes 2/3/4 select Inner 1/2/3. Their new PW response moves the internal edge about its old centre position. The shapes remain estimates. An old FM1-specific sync code 4 now means Inner 3. No sample or patch-name switch is used.
- Synthetic A4, Detune 10, VCO2 Fine +3 cents at 44.1 kHz: VCO1 438.098 and 441.910 Hz, VCO2 440.763 Hz in both voices. Plain Dual with identical scenes gives 440 and 440.763 Hz in each scene. The same test runs at 48 kHz. At max MASTER the 128-preset test has 12810 channel samples above the output knee vs 7357 before, with unchanged bounded peak 0.987577. Reese is 2.7 dB louder in the test. No global gain change.
- User references (44.1 kHz mono). Acid2 C3 over 0–5 s has peaks near 127.5 and 132.2 Hz and near 256.6, 261.3 and 265.9 Hz. Alan (multiple C notes) has peaks near 93.4, 98 and 102.3 Hz over 14–20 s. These repeated spacings may include modulation or effects. We All Die, Chemical and Plastik also contain moving spectral peaks. None establishes a universal beat frequency, chip bit depth, or fixed drift amount. Confirm with isolated dry VCO pairs and repeat notes before changing these.

## Demo comparison and timing (builds 65–66)

Local test material only. Match the four mono recordings to the 1.04 ROM demo
events, extra voices and user patterns with tools/an1x_extract.py. Use
tests/song.c at 384 ticks/s and 44.1 kHz. Capture floats after the output
model and average L/R before WAV quantization. No Yamaha data is included.

For each recording and render, start at the first magnitude over 0.002
(recording) or 0.0047 (render), then compare a span of the recording's
duration minus two seconds. Use Welch PSD (8192-sample Hann, half overlap),
split at 150, 500, 2000, 6000, 12000 and 17000 Hz. Convert each band's
fraction of total power to dB and average absolute differences. This measures
spectral balance only. It cannot identify oscillator start phase, absolute
gain, stereo image or timing accuracy. Three recordings reach a ceiling
near -6 dBFS. Do not copy that ceiling into the synth.

| Recording | Build 64 | Build 66 |
|---|---:|---:|
| Slapper | 8.07 dB | 2.95 dB |
| Hardcore | 2.26 dB | 2.21 dB |
| sprinklr (Splinklr) | 12.62 dB | 4.11 dB |
| Wonder | 1.56 dB | 1.70 dB |

- OpenAM-AN1x src/hw/Vop3Dsp.cpp runSample advances LFO phase by a ten-bit rate shifted left 12 at 44100 Hz. FM1 advances the same grid in batches. The panel curve remains an estimate. Control values are evaluated per slice, audio FM and sync per sample.
- Each active Dual/Split scene has its own LFO and matrix. Negative PEG decay moves toward the specified pitch (AN1x manual p.55). CC13 uses a centred ribbon for modulation. Direct control remains absolute.
- Digital mix and effects precede MASTER, followed by the DAC reconstruction model and the FM-1 PCM guard. The two-sample EDGE sine delay follows the same phase history as the oscillator correction.
- Idle phase continuation is a hypothesis for slightly detuned pairs (under 10 percent apart) without sync or FM. Reuse advances the last increments modulo 2^32. No random phase, gain boost or per-demo preset changes. Compare repeated dry notes on hardware to refine it.

## Pulse edges and HPF12 on Ice Pad

ROM voice 071 uses two pulses with sync off and zero FM depth. Scene 1
has ring level 50, scene 2 has zero. In a 44.1 kHz host render of scene 1
(MIDI 60, velocity 100, left channel, seconds 1–3), disabling ring lowered
the old output by about 14 dB. The final DAC model accounted for only
0.2 dB of attenuation. MASTER, DAC placement and preset values stay intact.

The pulse edge now blends 22% of the shorter residual at half duty,
rising to the previous 35% for narrow pulses. HPF12 blends the two high
outputs within each sample to reduce loss from the second update on held
input. At 14 kHz with cutoff request 8 kHz and resonance +17, small-signal
gain moved from 0.58 to 0.95. Both filter state updates still run.
Ice Pad C4 rose about 0.2 dB RMS and its 16–22 kHz share rose about 1.3 dB.
These are host comparisons with build 67. The blend weights are estimates
pending a matching hardware recording, not recovered chip coefficients.

## Stakka 057 pitch modulation

On MIDI 60 with velocity 100, both Dual scenes run independent LFO1
rates. VCO2 has Pmod +15 and +4 respectively. In a 44.1 kHz host render
the first oscillator pair is spaced about three semitones apart, outside
the idle phase continuation window. VCO2 phase increments in scene 1
gave 241.73–282.18 Hz in build 68 and 257.35–265.05 Hz after the change.
Scene 2 moved from ±9.52 to ±4 cents. The new low-depth curve is an
estimate pending a dry hardware reference. It applies to both VCOs in
all voices. Magnitudes 64 through 127 retain their original excursion.

## We All Die, Chemical and Acid 2 compared with build 69

Host runs used 44.1 kHz, velocity 100, mono average, factory ROM values
and MIDI 60 for We All Die, 48 for Chemical and the Acid 2 sequencer.
These are test triggers. The recordings contain no matching MIDI log.
Compare spectral shape independently of recording gain using Welch spectra
(8192 samples), normalized above 30 Hz. Band edges in Hz were 30, 150,
300, 500, 1000, 2000, 4000, 6000, 12000 and Nyquist.

- 119 We All Die. The pattern repeats every 2.67 s. Scaling VCO2 FM
  deviation down with negative slave sync pitch in algorithm 3 reduced
  mean absolute band error from 16.0 to 3.0 dB over seven seconds.
  This is an empirical model. The prominent 1.93 kHz peak still differs
  from the recording and band averages cannot establish intelligibility.
- 013 Chemical. Flanger P4 uses 0–198 for −99 to +99 per Yamaha AN1x
  Data List, FLANGER1. Raw 160 now displays +61. A 25 Hz coupling filter
  in the wet loop is an estimate. Below-30 Hz energy relative to the rest
  fell about 10 dB over 18 seconds (44100-point Welch). Above 30 Hz the
  17-second band error went from 3.06 to 3.48 dB. The sweep remains open.
- 039 Acid 2. A 0.643 s cycle agrees with six 16ths at 140 BPM. The
  rendered sequencer still has too much energy near 1.31 kHz relative to
  the recording around 130 Hz. A separate delay feedback experiment
  worsened the Hardcore demo and was excluded. The Acid 2 trigger renders
  identically to build 69. No oscillator drift was added.

## Echo timing and reverb decay (after build 70)

[Yamaha AN1x Data List](https://data.yamaha.com/files/download/other_assets/8/318228/AN1xNl.pdf)
documents Delay L,C,R and Delay L,R P1–7 and reverb time Table 3.
LCR P4 is the centre level, LR P4 is the second feedback delay.
Both use P5 centred at 99 and P6/P7 for HPF/LPF. The LCR centre
feeds the repeat loop even at zero centre output. That routing and
the single-pole wet filters are model choices. Other delay modes keep
their previous decoding. The device uses the 660 ms range.

Reference method: 44.1 kHz mono, real cepstrum of averaged log magnitudes,
65536-point Hann windows, 16384-sample hop. Inspect peaks near the nominal
taps and compare with host renders with delay return muted. Measure the first
six seconds for Acid 2 and twelve for Chemical. Timing fit for these two
delay types is nominal milliseconds times 1.00045 plus 0.11 ms, rounded to
frames. This may include recorder clock error. It is not a chip clock claim.

| Recording | Reference ms | Build 70 ms | Revised ms |
| --- | ---: | ---: | ---: |
| Acid 2 | 214.603 | 214.263 | 214.603 |
| Chemical short | 6.417 | 6.168 | 6.417 |
| Chemical long | 444.512 | 444.059 | 444.512 |

For Acid 2 the signed seven-bin cepstral sum around the first peak was
0.197 in the reference, 0.202 on the revised left channel and 0.009 with
delay muted. Chemical's short peak is weaker (0.077 vs 0.139). Mono
references cannot resolve the stereo taps uniquely. The four demo renders
give normalized seven-band errors of 2.77, 3.08, 4.11 and 1.70 dB for
Slapper, Hardcore, Splinklr and Wonder. Hardcore RMS is now −22.7 dBFS
(reference −21.5, previously −14.4), but spectral error rose from 2.22 dB.

We All Die has zero stored delay return. Bypassing reverb barely changes
its first syllable's early drop. With Hall 1, 2.8 s, damp 0.5 and full
diffusion, a 0.9 impulse gave a decay extrapolated from 100 ms RMS windows
(−3 to −23 dB relative to the strongest window after 100 ms) of about
1.44 s before and 2.66 s after accounting for both decay multiplies.
A sub-LSB deadband at allpass writes prevents a persistent rounding tail.

## Uni-Bass overload and FX sends

Host reproduction with ROM 007, MIDI 60 velocity 100, 44.1 kHz, eight
seconds, 32-frame slices. Repeatedly call fm1anx_shed with floor 5 once
per 128 frames to simulate a sustained warning from the audio callback.
This is a stress test, not a measured device load. Without warnings the
mono RMS was 0.408 in build 70 and 0.401 in build 71. Under simulated
warnings build 71 fell to 0.066 with some steps almost silent. The
first two seconds of left-channel FX input fell from 0.490 to 0.048 RMS.

The allocator now fades only excess voices and counts survivors across
all slots. It prefers released voices, then the more populated scene.
A reused slot cannot inherit a pending fade. Under the same stress
the new mono RMS was 0.199, with two voices per scene on new Dual
Unison triggers. Normal load still measured 0.401.

Post-EQ levels could exceed the signed delay store even when the synth
bus itself was in range. Halve delay and reverb sends, restore gain at
the returns, and keep the dry path, distortion drive, MASTER and DAC
unchanged. In the first million 16-bit delay-line writes of the normal
Uni-Bass run, over-range inputs fell from 970 to zero. This trades one
bit of internal effect resolution for 6 dB of headroom. It is an FM1
implementation choice, not a measurement of Yamaha's internal bus.

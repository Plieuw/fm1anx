# fm1anx engine (v0.1, host)

Written from scratch in C99 floats, with no hardware or malloc. Code: `firmware/engine/fm1anx_engine.[ch]`.
The engine reads an `an1x_voice_t` (a loaded AN1x patch) directly and morphs between scene 1 and scene 2.

See [1997-style DSP blocks and output calibration](DSP_1997.md) for the current signal-chain audit and the FM-1 MASTER/PCM output stage.

```
VCO2 ──┬───────────────► mix ─► HPF ─► VCF (LPF24/18/12, BPF, HPF12, BEF) ─► VCA ─┬─► out
       └─ FM ─► VCO1 ──► (sync to master) ─┘   ▲                                │
                ring = VCO1·VCO2, noise ───────┘   └──── VCA feedback ◄───────────┘
```

## Testing

```
make render
./build/render backup.syx 87 out.wav   # chord, melody, held note with morph scene 1→2
```
Prints peak, RMS, NaN count and speed. Patches 1, 2, 6, 20, 69, 86, 87, 90, 105, 117 and 128 from a real backup: no NaN, peaks of 0.46 to 0.91, and 190 to 880× realtime on x86 with 8 voices.

## Morph
Per block (32 samples) all 116 scene bytes are blended: `v = s1 + (s2 − s1)·morph`.
Switches (wave, filter type, algorithm, sources, voice mode) jump at morph 0.5.
On the FM-1 the mod wheel or a knob drives the morph.

The shared derived DSP parameters are cached separately for the morph and both fixed layers. The cache compares
actual clipped, smoothed, modulated scene values and invalidates on sample-rate or coefficient-calibration changes.
Stable scene parameters therefore avoid redundant conversions, while LFOs, envelopes, per-voice modulation and
oscillator/filter state continue to run normally. The existing shared scene buffers are reused; the cache adds
32 bytes of static state and a temporary scene for the non-morph layer path. `test_osc` verifies sample-exact
stereo output with the cache enabled versus forced re-derivation across edits, morph, dual/split and modulation.

## AN1x parameters → engine
The scene layout and ranges come from the AN1x Data List (see VOICE_FORMAT.md). Translated into sound:

| Parameter | Engine | Status |
|---|---|---|
| PEG depth / decay | ±64 semitones / decay time from |value| | range sure, curve estimated |
| LFO1 | 21 waves (sine/tri with offset and 180° variants, square, saws, S/H, smooth S/H), delay as fade-in per voice, reset on key-on | waves sure, "up" offset estimated |
| LFO2 | triangle; PWM sources 5/6 = LFO2 phase-shifted / fast | sure / estimated |
| LFO speed 1–256 | quadratic up to 50 Hz (32 ≈ 0.8 Hz, 88 ≈ 5.9 Hz) | estimate |
| Algorithm | 0 FM to VCO1 without sync, 1 sync + FM on master and slave, 2 FM master, 3 FM slave | sure |
| FM source 1 / 2 | depth × (fixed/PEG/FEG/LFO1/LFO2); modulator VCO2 / VCO1 / VCO1-sub / PEG / FEG / LFO1 / LFO2 | sure |
| Sync pitch-mod switch | LFO1 pitch mod to master / slave / both | sure |
| VCO waves / edge | saw (falling), pulse (to silence at the PW extremes), saw2 (saw + 0.4× jump at PW−50 %), mix (saw + 0.65 × pulse), inner 1–3; edge = table-driven 2-pole + ROM sine below 24 (0 = sine), fundamental +8.8 dB at the dark end | manual + recordings, inner waves estimated |
| VCO fine / PW / pmod | ±50 cents / 0–99 % / 2 bytes ±127 (quadratic up to 12 semitones) | range sure, curve estimated |
| Resonance | 0x0D–0x7F = −12..+102 → ladder feedback via a table fitted to recordings (0: +0.5 dB bump, +50: +13 dB, +90: ~+30 dB, +102: self-oscillation, −12: negative feedback) | measured (CALIBRATION.md) |
| FEG depth | 2 bytes −128..+127 → +127 = 15.9 octaves | measured, assumes depth was at max in the recording |
| Cutoff | 0–127 → 7.6 Hz · 2^(v·10.5/127), top limited at ~18 kHz | measured (Init Bass + sweep) |
| EG times | attack τ = 0.37 · t(v), decay/release τ = 1.05 · t(v), t(v) = 1 ms · 2^(v·13.3/127) | measured at decay 127, AEG decay 92, attack 127 |
| VCA feedback | VCA output back into the mixer (positive, loop gain < 1), mixer saturates at 4× a full VCO | measured (res 0), res +102 with feedback still differs |
| Key track, velocity sense, mod depths | 64 = 0 | sure |
| Portamento | common switch, time/mode per scene, fingered = only when legato | sure, curve estimated |
| Pitch bend | range up/down per scene | sure |

## Oscillators and FM: 1996/97 DSP style

- **BLIT-SWS** after Stilson & Smith, *Alias-Free Digital Synthesis of Classic Analog Waveforms* (CCRMA, ICMC 1996).
  Every waveform = a constant slope plus jumps. Each jump becomes a band-limited impulse
  from a Blackman-windowed sinc table: 8 taps (half-width 4) × 32 phases, cutoff 0.9 × Nyquist. Short on purpose: it leaves about −60 dB of aliasing on a C4 saw and more on high notes, like the AN1x (a 1997 DSP). Hard-sync resets are written as plain steps, so sync aliases strongly, as on the instrument.
  The impulses go through a leaky integrator (0.9995, ~4 Hz).
  Result: aliasing below 16 kHz at −127 dB (saw) and −138 dB (pulse), with a soft top end and some fold-back only near Nyquist.
- **32-bit integer phase accumulator**, as on an integer DSP. Hard sync resets the phase at the exact fraction of a sample with the right jump.
  FM works on the phase increment and may go **through zero**: the oscillator then runs backwards and crosses its jumps in reverse.
- **DC cut (~10 Hz) after the mixer**: ring mod of correlated VCOs and sync+FM really do produce DC, and hardware of that time removed it.
- Test: `make test` (`tests/test_osc.c`: aliasing, DC, sync, FM through zero, sync+FM).
  All 128 voices from a real backup: no NaN, no DC (|mean| < 0.05).

## VCF: 90s Yamaha DSP style

The AN1x filter runs in Yamaha's DSP chip, not in the H8 firmware. The H8 only passes 7-bit values through.
In the firmware I found control curves (for example a bipolar depth S-curve at 0xCAB3E, read by code at 0x4A6CA), but no filter code.
The same AN generation of filters is in the **AN200** and **RS7000**. The AN200 even accepts AN1x dumps.
So the filter is rebuilt with DSP techniques from that time:

- **LPF24 / LPF18:** a digital Moog ladder after Stilson & Smith (CCRMA, ICMC 1996). Four one-pole sections `y = g(x + 0.3·x[n-1]) + (1 − 1.3g)·y`, feedback from the previous output sample (no zero-delay solve, as filters were built then), the feedback clipped like a saturating fixed-point DSP. Each section is tuned to exactly −3 dB at the cutoff, so the ladder is −12 dB there and self-oscillates at the cutoff. Passband compensation keeps the fundamental level at any resonance (as the AN1x recordings show), and resonance pulls the frequency down by up to ~0.28 octave. LPF18 = the 3rd tap.
- **LPF12 / BPF / HPF12 / BEF:** Chamberlin state-variable filter (1985), 2× oversampled, band state clipped. Top cutoff capped by the stability limit f < 2 − q, as on old digital filters.
- Resonance: see the table above; self-oscillation only at +102. Details and measurements: CALIBRATION.md.

Listening test: `make build/reso_demo && ./build/reso_demo x reso.wav` (saw C2, cutoff sweep at resonance 0/40/80/110/127 LPF24, then LPF12 and BPF).
**Next step for authenticity:** a recording of the same sweep on an AN200 or RS7000, so the curve and drive can be matched to it.

## Layers, stereo, portamento
The engine renders in stereo (`fm1anx_render_stereo`). Every voice has a layer (follows the morph, or fixed to scene 1/2), detune and pan,
so unison, dual and split are handled in the voice allocation itself. Portamento runs in the log domain.
The matrix and Free EG come in as offsets per scene byte (`e->mod`) or per voice (`e->vmod`). See PERFORMANCE.md.

## Not yet built
- FM-1 platform layer: audio output, keys, knobs, display, BLE MIDI, written new

## Principles

- The owner's manual and Data List come first; the user's recordings are a reference for curves the manual does not give.
- The recordings include the AN1x's DAC, output stage and a fairly high noise floor. None of that is modelled: no output
  coloration, no noise floor, no sagging of square tops.
- 1997 DSP: short tables, fixed curves from tables, saturating accumulators, audible aliasing; no oversampled
  "modern" anti-aliasing.
- Edge: 2-pole lowpass per oscillator (coefficient from a 128-entry table, fundamental kept), crossfading into a ROM
  sine below 24 so that 0 is a sine, as the manual says.

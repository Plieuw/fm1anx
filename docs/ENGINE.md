# fm1anx engine (v0.1, host)

Written from scratch in C99 floats, with no hardware or malloc. Code: `firmware/engine/fm1anx_engine.[ch]`.
The engine reads an `an1x_voice_t` (a loaded AN1x patch) directly and morphs between scene 1 and scene 2.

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

## AN1x parameters → engine

| AN1x (scene byte) | Engine | Status |
|---|---|---|
| 0x00 voice mode | 0 poly, 1 mono, 2 legato (key stack) | from backup (0..2) |
| 0x03/0x04 PEG decay/depth | pitch EG, ±24 semitones, 64 = 0 | likely |
| 0x05 PEG target | 1 VCO1, 2 VCO2, 3 both | from backup (1..3) |
| 0x07 / 0x0B LFO1/LFO2 speed | 0.05 to 50 Hz exp. LFO1 = triangle, LFO2 = sine | wave not yet found |
| 0x0F algorithm | 0 FM only, 1 to 3 hard sync VCO1 + FM | sync variants (bth/mst/slv) all the same for now |
| 0x10/0x11/0x12 sync pitch/depth/src | VCO1 = slave, semitones, 64 = 0. Src: 1 PEG 2 FEG 3 LFO1 4 LFO2 | src order estimated |
| 0x14 FM depth | linear FM VCO2 → VCO1 on the integer phase increment, DX-style index (deviation = I·f_mod), through zero | likely |
| VCO wave | saw, pulse, saw2, mix, innr1–3, all via BLIT-SWS (see below) | **innr/saw2 approximations** |
| VCO pitch / fine | 1 semitone/step / ±50 cents | sure / estimated |
| VCO edge | one-pole LPF at f0·2^(1..9 oct): low = round | AN1x sound, curve estimated |
| VCO PW / PWM | 64 = 50%, PWM bipolar, same source list | likely |
| VCO pmod | LFO1 → pitch, quadratic up to 12 semitones | estimated |
| levels, ring, noise | squared curve | |
| VCA feedback | output → mixer, with saturation | sure (parameter), amount estimated |
| FEG / AEG | exp. ADSR, 0..127 → 1 ms to 10 s | curve estimated |
| HPF, VCF cutoff | 20 Hz to 20 kHz exp. | |
| resonance | 0 to self-oscillation (curve ^1.3), see VCF below | |
| FEG depth | unipolar, up to 7 octaves | **estimate** (backup values do not centre on 64) |
| FEG/AEG velocity, key track, VCF/VCA mod | 64 = 0 | from backup |

## Oscillators and FM: 1996/97 DSP style

- **BLIT-SWS** after Stilson & Smith, *Alias-Free Digital Synthesis of Classic Analog Waveforms* (CCRMA, ICMC 1996).
  Every waveform = a constant slope plus jumps. Each jump becomes a band-limited impulse
  from a Blackman-windowed sinc table: 16 taps × 32 phases (interpolated), cutoff 0.9 × Nyquist, short as DSPs could afford then.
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

- **LPF24 / LPF18:** a digital Moog ladder after Stilson & Smith (CCRMA, ICMC 1996). Four one-pole sections `y = g(x + 0.3·x[n-1]) + (1 − 1.3g)·y`, feedback from the previous output sample (no zero-delay solve, as filters were built then), the feedback hard-clipped like a saturating fixed-point DSP, and no bass compensation (more resonance = thinner low end). LPF18 = the 3rd tap.
- **LPF12 / BPF / HPF12 / BEF:** Chamberlin state-variable filter (1985), 2× oversampled, band state clipped. Top cutoff capped by the stability limit f < 2 − q, as on old digital filters.
- Resonance 0..127 → ladder feedback 0..4.1 (self-oscillation from about 120).

Listening test: `make build/reso_demo && ./build/reso_demo x reso.wav` (saw C2, cutoff sweep at resonance 0/40/80/110/127 LPF24, then LPF12 and BPF).
**Next step for authenticity:** a recording of the same sweep on an AN200 or RS7000, so the curve and drive can be matched to it.

## Layers, stereo, portamento
The engine renders in stereo (`fm1anx_render_stereo`). Every voice has a layer (follows the morph, or fixed to scene 1/2), detune and pan,
so unison, dual and split are handled in the voice allocation itself. Portamento runs in the log domain.
The matrix and Free EG come in as offsets per scene byte (`e->mod`) or per voice (`e->vmod`). See PERFORMANCE.md.

## Not yet built
- FM-1 platform layer: audio output, keys, knobs, display, BLE MIDI, written new

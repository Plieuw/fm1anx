# fm1anx: plan

The goal is an AN1x-style virtual analog synth for the M-VAVE FM-1. The engine is written new.
The AN1x v1.04 firmware serves only as a reference for structure and feel (see `AN1X_REFERENCE.md`).

## Phase 0: reference (done in first pass)
- [x] Un-swap the dump, identify the CPU and RTOS, find the voice tables and LCD strings
- [x] Parameter list, waveform/filter/LFO/effect/arp menus
- [x] Voice field layout from the 8 Init voices (`VOICE_FORMAT.md`), scene offsets still marked "?" to be checked in Ghidra
- [x] SysEx receiver for AN1x bulk dumps + parameter changes (`SYSEX.md`, `make test`)
- [x] User-voice order confirmed with a real AN1x backup (128 voices load)
- [ ] Scene morph: work out how the H8 interpolates between scene 1 and scene 2 (linear vs per-parameter curve)

## Phase 1: engine core (v0.1 on host: done, see ENGINE.md)
- Engine reads `an1x_voice_t` directly, so a loaded AN1x patch sounds as close to the original as possible
- 2 VCOs per voice: polyBLEP saw/pulse with PWM, saw2 (detuned pair), mix, hard sync, linear FM (VCO1→VCO2), ring mod, noise
- VCA feedback into the mixer, with saturation
- HPF (1-pole) → multimode ZDF/SVF VCF: LPF24/18/12, BPF, HPF12, BEF
- AEG/FEG ADSR, PEG, LFO1 (10 waves + delay), LFO2
- Voice modes poly/mono/legato, portamento

## Phase 2: what makes it an AN1x
- **Scene A/B morph**: every engine parameter lives twice and is blended per block by a morph value (mod wheel / knob / ribbon via MIDI)
- [x] Free EG playback (4 tracks, synced to tempo), arp (30 types), step SEQ with CC lane, matrix, unison/dual/split, portamento (PERFORMANCE.md)
- [ ] Free EG recording from the FM-1 knobs
- [x] Effects: 17 variation, 3-band EQ, 9 delay, 12 reverb types (FX.md)

## Phase 3: FM-1 integration
- Own platform layer, written new (no HAWK CHUA code): audio out, keys, knobs, display, BLE MIDI
- Map the FM-1 knobs to: cutoff, resonance, FEG depth, morph, …
- 8 Init-style starting patches (Normal, Bass, Brass, Strings, EP, Organ, Sync, PWM) with their own settings

Maker signature: `plieuwski`

# Calibration against AN1x recordings

Recordings made by the user on their own AN1x (Dec 2026, 44.1 kHz mono). Not committed; analysed locally.
Settings assumed where the recording name does not say them: Init Normal, saw, LPF24, note C4,
cutoff 0, FEG depth +127, FEG sustain 0 (the decay sweeps) and attack 127 (the attack sweep).
**To confirm:** the exact cutoff, FEG depth and sustain of the sweep recordings.

## What was measured

| Recording | Finding | Engine change |
|---|---|---|
| filter decay max, res +102 | Self-oscillation tracks the cutoff: log-frequency falls as `base + D·e^(−t/τ)` with τ = 10.6 s, D = 15.9 oct, start clipped at ~18 kHz | decay τ = 1.05·t(v); FEG depth +127 = 15.9 oct; top ~18 kHz; ladder tuned so it self-oscillates at the cutoff |
| Init EP (AEG decay 92, sustain 0) | amplitude falls ~11 dB/s → τ ≈ 0.8 s | same law: t(92) = 0.79 s |
| filter attack max | cutoff reaches the top ~3 s after the key | attack τ = 0.185·t(v) (with overshoot to 1.25) |
| decay sweeps res −12 / 0 / +50 / +90 / +102 | the fundamental stays at the same level at every resonance (no bass loss); peak +0.5 / +13 / ~+30 dB, self-oscillation only at +102; res −12 puts the −12 dB point ~0.65 oct lower than res 0 | passband compensation; feedback table per displayed resonance |
| same | at res 0 the −12 dB point sits ~0.8 oct above the res +102 oscillation pitch | resonance pulls the ladder frequency down by up to 0.28 oct |
| Init Bass (cutoff 62, res 0, C3) | −12 dB point ≈ 400 Hz, slope h2 −6, h3 −11, h4 −18, h6 −30 dB | cutoff map 7.6 Hz·2^(v·10.5/127); ours now 0 −6 −12 −19 −28 −33 dB |
| res +102, VCA feedback 105 | +22 dB louder, symmetric clipping (odd harmonics), level falls as the filter closes | positive feedback into a saturating mixer (4× VCO headroom, after the DC cut) |
| Init 1–8 | used as a check (envelopes, brightness) | |

## Still different / open

- Res +102 together with strong VCA feedback: ours keeps self-oscillating inside the feedback loop; on the AN1x the
  saturation suppresses the resonance. At res 0 the feedback behaviour matches.
- The cutoff of the sweep recordings is assumed (0). If it was higher, the base frequency shifts, not the curves.
- EG curve between the measured points (attack 127, decay 92 and 127) is the exponential law t(v); more points
  (e.g. decay 32 and 64) would confirm it.
- HPF uses the same cutoff map (not measured).

Tools used (local, not in the repo): spectral peak tracking per 0.5 s, harmonic-amplitude response with the
saw's 1/k removed, and renders of the same settings through the engine for side-by-side numbers.

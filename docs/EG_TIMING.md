# DSP 2.5.1 envelope timing experiment

Built separately from the public 2.5 firmware. Offsets refer to a pair-swapped AN1x v1.04 CPU dump. No firmware data is bundled.

## Evidence

* 0x5225E and 0xCF170 link the six AEG and FEG time parameters to rate words. All 128 entries at 0xCF03E match round(13 + 241 * (x / 127)^0.7). The pitch path around 0x5385A uses twice the absolute signed decay setting. The existing zero setting is instantaneous in this model.
* At 0x5139C and 0x51450 the attack writes 256 as target and 405 as aim. The per-sample and block paths now use that same ratio. Decay approaches sustain, release approaches zero. The FM1 still ends tails at -60 dB. The existing sustain level mapping is unchanged.
* The [VOP3 rate measurements](https://github.com/musicastudio/VOP3/blob/a3c8182811c398efd41daadf78d6fabcf50af56a/src/vop3.h) are from an FS1R. A two-thirds approach takes 133 microseconds times 2^(rate/15.5). Divide by ln(3) for the time constant. PEG uses this estimate directly. The FM1 approximates pitch movement at control rate.

## Calibration

The FS1R law alone produces 1.16 seconds at decay 92. [Prior AN1x observations](CALIBRATION.md) suggest about 0.8 seconds. Interpolate the residual in log time, using decay 92 and 127 (10.6 seconds) and retaining the base law at rate 13. Release uses that same fit pending independent recordings. Attack is calibrated to approximately 0.25 ms at 0 and 69% of peak after three seconds at 127. The latter is a filter sweep landmark, not full attack duration. Full attack from zero takes about 5.24 seconds at 127. The tests exercise 44.1 and 48 kHz. A coefficient series avoids subtractive cancellation at long times.

## Listening checks

All 128 factory presets produced finite signals in the host smoke test. Seven-band normalized spectral errors (dB) for 2.5 / unadjusted VOP3 / calibrated 2.5.1 were Slapper 3.73 / 4.84 / 4.62, Hardcore 2.30 / 2.47 / 2.48, Sprinkler 5.33 / 5.46 / 5.46 and Wonder 1.34 / 1.77 / 1.29. This is a timing experiment. Three demo spectra remain further from the reference than in 2.5. Compare isolated attack and release recordings before promotion.

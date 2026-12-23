# Dual MIDI and FX input in DSP 2.5.5

The Slapper event list writes CC74 on the second receive channel only. In 2.5.4 that offset also opened the first filter. Numeric matrix routes such as CC40 used the last value from either channel. Each part now stores its own numeric controller values. This covers CC2–95 in the scene matrix, CC71–74 offsets, volume and expression. CC1 still controls the shared morph. A common receive channel updates both parts.

Two recordings use separate receive channels in Dual. Both were roughly 6 dB high. Apply one bit of headroom to the dry stereo sum feeding the effects only for Dual or Dual Unison with two distinct configured MIDI receive channels. This is a fit to these recordings. The exact Yamaha transfer remains unknown. Feedback stays upstream. Ordinary local/omni operation, Split, MASTER and the final DAC are unchanged. Lowering the entire synth by 6 dB pushed Hardcore to -27.5 dBFS against -21.5 dBFS in the recording.

## Measurements

Standalone 44.1 kHz host render at unity master with the original demo events. Mono average of both channels. Align by first signal, exclude the last two seconds of the reference duration. Spectral error is the average absolute deviation in dB across seven normalized power bands beginning at 0, 150, 500, 2000, 6000, 12000 and 17000 Hz.

| Demo | Reference RMS dBFS | 2.5.4 | 2.5.5 | Spectral error 2.5.4 / 2.5.5 |
|---|---:|---:|---:|---:|
| Slapper | -18.4 | -11.6 | -17.5 | 5.54 / 3.07 |
| Hardcore | -21.5 | -23.2 | -23.2 | 1.74 / 1.74 |
| Splinklr | -28.9 | -22.4 | -28.4 | 5.35 / 5.35 |
| Wonder | -21.4 | -17.9 | -17.9 | 1.29 / 1.29 |

Isolating the control channels alone brought Slapper to -12.1 dBFS and 3.31 dB spectral error. Splinklr remains too bright. This calibration needs a dry hardware comparison with matching one-channel and two-channel MIDI settings. No reference recordings, ROM data or Yamaha voices are distributed here.

Run make test for the independent part routing, expression, reset and FX input checks. The demo renderer in tests/song.c now clears the incoming packet's layer selection before audio processing, as the device does.

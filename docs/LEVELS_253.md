# DSP 2.5.3 control levels and FX

See [Yamaha service manual](https://analogpolyphonic.com/public/files/yamaha-an1x-service-manual.pdf#page=5) pp. 5, 7, 11 and [AN1x Data List p.6](https://www.manualslib.com/manual/341018/Yamaha-An1x.html?page=6). The HD6413002 controls coefficients for two VOP3s. The separate DSP3 (IC11) has its own effect memory and feeds the DAC. The H8 gain word is a control value. Its width says nothing about audio serial word length.

## Voice control

AN1x v1.04 handler 4B69A, scene bytes 3F and 40. Volume zero mutes. The base attenuation is 64 times (127 minus volume). For positive sensitivity add sensitivity times (127 minus velocity). For negative sensitivity add its magnitude times velocity. Limit to 0..16384. Zero maps to 32767. For positive code c use index (c-1) mod 1024, then right-shift by floor((c-1)/1024). The 1024 words at CF1C0 equal floor(32768 * 2^(-(index+1)/1024)). Checked every generated entry against ROM. Internal velocity is assumed to equal incoming note velocity for this stage. The combined word follows the existing feedback tap. Tap placement remains a model choice.

## Variation

Distortion and Overdrive decode mid/high gain bytes 52..76 as -12..12 dB. P6 is output, including zero. Amp Sim uses P2 type, P3 LPF, P4 output. Drive effects switch dry/both/wet at 63/64/65. Equal shares at 64 are a model choice. Amp voicing, drive curve, delay RAM arithmetic, reverb, bus headroom and return gains remain approximations. No DSP3 microcode equivalence or measured device timing is claimed.

## Host regression

One second per factory program at note 60, velocity 100 and max MASTER. 128 audible, peak 0.9941. Absolute peaks across both channels before/after the whole FX unit (linear, before master) follow.

| Program | 2.5.2 in/out | 2.5.3 in/out |
|---|---|---|
| Hardcore | .587/.860 | .533/.836 |
| Uni-Bass | .860/.866 | .860/.866 |
| Chemical | .820/.395 | .779/.303 |
| Acid 3 | .636/.119 | .541/.102 |
| Ice Pad | .066/.041 | .066/.041 |
| Hi Q Reso | .049/.089 | .049/.089 |

Separate peak times include EQ, modulation and tails. A low wet peak alone does not establish a hardware gain error. Seven-band normalized spectral MAE (dB) for the four demo recordings went from 4.62 to 4.06 for Slapper, 2.48 to 1.89 for Hardcore, 5.47 to 5.45 for Splinklr, 1.29 to 1.29 for Wonder. Absolute demo RMS differences remain +6.7, -0.3, +7.1 and +3.5 dB respectively. Keep the output calibration for now. Compare hardware dry and wet with fixed velocity and unchanged gain before changing it.

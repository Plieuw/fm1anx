# FM1ANX DSP 2.0 experiment

Reference firmware is build 72 (236b17b). This branch produces an Actions artifact only. The normal Pages installer is unchanged.

## Signal path

* Each scene samples its LFO on a 32-frame grid. Phase advances through gate splits. LFO reset and Free EG restart take effect immediately. The sequencer and arpeggiator retain fractional event timing. Free EG playback uses the same frame grid, with refresh at loop turns.
* Model assumptions include a 1/4096 sample sync reset grid and 16384 intervals for the normalized FM tap. Master phase continues across resets. The original filter resonance curve is retained. A 257-point interpolated table replaces the ladder coefficient calculation.
* The VCA feeds back before output trim and pan. Mono Dual Unison uses a capped square-root power correction on new stack allocations under CPU pressure. The gain is shared equally by both scenes and limited to about +4 dB. A full allocation has unity trim.
* The two banks accumulate up to five voices each at full load. An unavailable worker uses the same reduction order on the main core. The post job runs once per slice. The bank transfers and the FX input use a signed 24-bit grid with three guard bits. Delay and reverb keep their existing storage gains. Master and DAC remain downstream of effects.
* The grids and gain laws are engineering estimates. No cycle-accurate reproduction of Yamaha silicon is claimed.

## Host checks

Run make test for the portable suites. The Actions build adds the FM-1 host simulator and device packaging. The worker tests cover accepted, refused and dropped jobs. Physical CPU load and analog output still need checking on an FM-1.

Using a private ROM bank at 44.1 kHz, MIDI 60, velocity 100 and twice nominal master, all 128 patches produced finite output and peaks above 0.001 over 1380 blocks. Highest peak was 0.993667. Hi Q Reso peaked at 0.033502.

For 007 Uni-Bass, an eight-second mono fold-down at nominal master measured RMS 0.4012 normally. With a voice budget reduction every four blocks down to five slots, RMS rose from 0.1994 to 0.3023 after compensation. Remaining loss is 2.46 dB. Check stereo and mono playback on device.

Mean absolute normalized band power error against four recordings was unchanged at two decimals versus build 72. Slapper 2.77 dB, Hardcore 3.08 dB, Splinklr 4.11 dB and Wonder 1.70 dB. Bands start at 0, 150, 500, 2000, 6000, 12000 and 17000 Hz. These values exclude overall loudness and cannot establish a perceptual match. No private voice or recording data is included.

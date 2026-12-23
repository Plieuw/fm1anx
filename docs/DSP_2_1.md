# DSP 2.1 diagnostic build

The experimental branch produces a firmware artifact only. The public installer keeps DSP 2.0.

Read the top row of the footer from left to right. Peak windows last about 100 ms. M is the mixer after high-pass filtering at the VCF input. F is the VCF output. A is the VCA signal fed back before volume trim and pan. Each is the largest absolute sample across voices. I and O are the FX processor input and output, measured on the louder channel before MASTER. The FX pipeline adds 32 frames. Compare sustained windows. The voice and stereo meters have different gain references.

One step represents about 6 dB. The first step appears at 1/8192, amber at unity. Internal levels above unity can be normal. The lower output meter follows MASTER and DAC processing. The numbers show sounding voices including tails at the end of the window and current voice budget. A short gate can finish before the count is sampled. An exclamation mark records a refused or dropped worker job in this window. CPU and cumulative xruns remain below.

For Uni-Bass hold MIDI 60 at velocity 100 for eight seconds. Watch for cap changes from 10 towards 5 and note whether M, F, A, I or O first disappears while the sequence runs. Compare with 095 Hi Q Reso, 071 Ice Pad and 119 We All Die. For these four patches and an extra Uni-Bass run with repeated overload requests every 128 frames, the host stereo float renders matched 2.0 byte for byte. The physical CPU cost of metering is unverified.

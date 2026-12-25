#!/usr/bin/env python3
"""fm1anx: a SysEx bank as a Standard MIDI File (format 0), the messages 120 ticks apart (~125 ms at 120 BPM, 480
ppq), as AN1x voice disks have them: plays into an AN1x or FM1ANX from any sequencer. plieuwski
  python3 tools/syx2mid.py BANK.syx OUT.mid"""
import sys
from pathlib import Path


def vlq(n):
    b = [n & 127]
    while n > 127:
        n >>= 7
        b.insert(0, (n & 127) | 128)
    return bytes(b)


msgs = [m + b"\xf7" for m in Path(sys.argv[1]).read_bytes().split(b"\xf7") if m.startswith(b"\xf0")]
trk = bytearray(b"\x00\xff\x03" + vlq(17) + b"FM1ANX voices A  ")
for k, m in enumerate(msgs):
    trk += vlq(120 if k else 0) + b"\xf0" + vlq(len(m) - 1) + m[1:]
trk += b"\x00\xff\x2f\x00"
hdr = b"MThd" + (6).to_bytes(4, "big") + (0).to_bytes(2, "big") + (1).to_bytes(2, "big") + (480).to_bytes(2, "big")
Path(sys.argv[2]).write_bytes(hdr + b"MTrk" + len(trk).to_bytes(4, "big") + bytes(trk))

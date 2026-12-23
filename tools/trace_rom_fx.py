"""Check 1.04 FX scale candidates and measure the private voice bank in memory."""
import argparse
import math
from pathlib import Path
import struct
import subprocess
import sys
from check_rom104 import read_rom, ROOT

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('dump',type=Path)
    parser.add_argument('--guard',action='store_true')
    args = parser.parse_args()
    data = read_rom(args.dump)
    # Verify a static control path. These byte stores carry control data,
    # and provide no direct evidence of audio sample format or gain.
    for offset, target in [(0x256ae,0x24e26), (0x24e76,0x24334)]:
        if data[offset] != 0x5e or int.from_bytes(data[offset+1:offset+4],'big') != target:
            sys.exit(f'Unexpected H8 call at {offset:#x}')
    for offset, target in [(0x2433e,0x400001), (0x2434a,0x400013)]:
        if data[offset] != 0x6a or data[offset+1] >> 4 != 10 or int.from_bytes(data[offset+2:offset+6],'big') != target:
            sys.exit(f'Unexpected H8 store at {offset:#x}')
    exe = ROOT/('build/trace_guard' if args.guard else 'build/trace_fx')
    actual = subprocess.check_output([exe, '--eq'], text=True).splitlines()
    for addr, size, fn, line in zip((0xbd24a, 0xbd34a, 0xbd3ae), (61,25,25),
            (lambda x: round(math.atan(x)*44100/math.pi),
             lambda x: round(20*math.log10(x)), lambda x: round(40*math.log10(x))), actual, strict=True):
        expected = [fn(x) for x in struct.unpack_from(f'>{size}f',data,addr)]
        observed = list(map(int,line.split()))
        if expected != observed:
            sys.exit(f'FX scale mismatch at {addr:#x}')
        print(f'{addr:#x} {size} selectors matched at panel resolution', file=sys.stderr)
    start = 0x6cda0
    subprocess.run([exe,'--stdin'],input=data[start:start+128*1174],check=True)

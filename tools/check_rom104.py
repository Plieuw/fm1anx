"""Compare a private AN1x 1.04 dump with a host build. No ROM payload is exported."""
import argparse
import csv
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
RAW = '4f72c8c595258ec9de83006287cc9b14f1450349a2253ebbf4d7437c22f95cbe'
NORMAL = 'ad10be6fac4fd1f2a15512cc87b16074dce69e2348eaf24ddb20ca256a6a873c'
# name, address, count, signed, first ROM index, stride, evidence
TESTS = [
    ('coarse', 0xCA366, 128, True, 0, 1, 'conversion'),
    ('fine', 0xCA46E, 101, True, 0, 1, 'conversion'),
    ('sync', 0xCA538, 128, True, 0, 1, 'conversion'),
    ('eg', 0xCF03E, 128, False, 0, 1, 'word'),
    ('cutoff', 0xCADB0, 128, True, 0, 1, 'word'),
    ('vca', 0xCF1C0, 1024, False, 0, 1, 'conversion'),
    ('hpf', 0xCAEB0, 127, False, 2, 2, 'model'),
    ('sine', 0xEA98C, 4096, True, 0, 1, 'candidate'),
    ('octave', 0xE496C, 4096, True, 0, 1, 'candidate'),
    ('lfo', 0xC8208, 256, False, 0, 4, 'model'),
]
GROUPS = [
    ('voice / bend / PEG / portamento', 'PolyMode PBUp PBDown PEGDecay PEGDepth PEGSwitch PortMode PortTime'),
    ('lfo_step / LFO', 'LFOReset LFO1Wave LFO1SpeedMSB LFO1SpeedLSB LFO1Delay LFO2SpeedMSB LFO2SpeedLSB'),
    ('osc_pair / sync_pitch', 'Algorithm SyncPitch SyncDepth SyncSource SyncPmodSwitch'),
    ('osc_pair / fm_index', 'FMDepth FMSrc1 FMSrc2'),
    ('wave_desc / osc_ratio / edge_init', 'VCO1Wave VCO1Pitch VCO1Fine VCO1Edge VCO1PW VCO1PWMDepth VCO1PWMSource VCO1PmodMSB VCO1PmodLSB'),
    ('wave_desc / osc_ratio / edge_init', 'VCO2Wave VCO2Pitch VCO2Fine VCO2Edge VCO2PW VCO2PWMDepth VCO2PWMSource VCO2PmodMSB VCO2PmodLSB'),
    ('mixer', 'VCO1Level VCO2Level Ring Noise'),
    ('FEG', 'FEGAttack FEGDecay FEGSustain FEGRelease'),
    ('hpf_hz', 'HPF'),
    ('VCF / ladder', 'VCFType Cutoff Resonance FEGDepthMSB FEGDepthLSB FEGVel VCFKeyTrack VCFModDepth'),
    ('AEG', 'AEGAttack AEGDecay AEGSustain AEGRelease'),
    ('feedback', 'Feedback'),
    ('VCA', 'Volume AEGVel VCAModDepth'),
    ('FX', 'VariDryWet'),
    ('-', 'Reserved'),
]
LINKS = {16:'sync', 24:'coarse', 25:'fine', 33:'coarse', 34:'fine',
         49:'hpf', 51:'cutoff', 63:'vca'}
LINKS.update(dict.fromkeys([45,46,48,58,59,61], 'eg'))
LINKS.update(dict.fromkeys([10,13], 'lfo'))


def read_rom(path):
    if path.stat().st_size != 1048576:
        sys.exit('Expected 1 MiB')
    data = bytearray(path.read_bytes())
    if hashlib.sha256(data).hexdigest() == RAW:
        data[::2], data[1::2] = data[1::2], data[::2]
    if hashlib.sha256(data).hexdigest() != NORMAL:
        sys.exit('Unknown dump, check revision and byte order')
    # H8 mov.l immediate and jsr absolute. Verify the structural anchors
    # separately so transcription errors in the map cannot silently pass.
    block = int.from_bytes(data[0x56BE0:0x56BE4], 'big')
    target = int.from_bytes(data[0x56BE7:0x56BEA], 'big')
    count = int.from_bytes(data[block:block+2], 'big')
    if (block, target, count) != (0xD0638, 0x56028, 512):
        sys.exit('Unexpected upload layout')
    if block + 2 + count*12 != 0xD1E3A or data.find(b'Test Mode V1.04') != 0xE2D0E:
        sys.exit('Unexpected image layout')
    return data


def scene_map(data, out):
    w = csv.writer(out, lineterminator='\n')
    w.writerow(['offset','field','record','ptr_00','ptr_0C','FM1_area','related_test'])
    fields = [(name, area) for area, names in GROUPS for name in names.split()]
    if len(fields) != 68:
        raise ValueError('scene layout')
    for i, (name, area) in enumerate(fields):
        a = 0xCFCEC + 34*i
        pointers = [int.from_bytes(data[p:p+4],'big') for p in (a,a+12)]
        w.writerow([f'0x{i:02X}', name, f'0x{a:06X}', *(f'0x{x:06X}' for x in pointers),
                    area, LINKS.get(i, '-') if not name.endswith('LSB') else 'continuation'])


def probe():
    values = {t[0]: [] for t in TESTS}
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp)/'rom104'
        subprocess.run(['cc','-std=c99','-O2','-ffp-contract=off','-Ibase/include',
                        '-Ifirmware/an1x','-Ifirmware/engine','tests/rom104_probe.c',
                        '-lm','-o',exe], cwd=ROOT, check=True)
        for line in subprocess.check_output([exe], text=True).splitlines():
            key, value = line.split()
            values[key].append(int(value))
    return values


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('dump', type=Path)
    parser.add_argument('--map', action='store_true', help='print scene map instead of comparisons')
    parser.add_argument('--strict', action='store_true', help='fail on any difference including models')
    args = parser.parse_args()
    data = read_rom(args.dump)
    if args.map:
        scene_map(data, sys.stdout)
        return 0
    values = probe()
    w = csv.writer(sys.stdout, lineterminator='\n')
    w.writerow(['test','address','scope','equal','total','max_abs','first_ROM_index'])
    failed = False
    for name, addr, n, signed, start, step, scope in TESTS:
        if len(values[name]) != n:
            sys.exit('Incomplete probe: '+name)
        errors = {}
        for j, actual in enumerate(values[name]):
            i = start + step*j
            pos = addr + 2*i
            expected = int.from_bytes(data[pos:pos+2], 'big', signed=signed)
            if name == 'lfo':
                expected = max(1, (expected+1)//3)
            if actual != expected:
                errors[i] = abs(actual-expected)
        w.writerow([name, f'0x{addr:06X}', scope, n-len(errors), n,
                    max(errors.values(),default=0), next(iter(errors),'-')])
        if errors and (args.strict or scope in ('word','conversion')):
            failed = True
    return int(failed)


if __name__ == '__main__':
    sys.exit(main())

#!/bin/bash
# Exercise system register inspection through the CLI without a loaded image.
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_dir=$(cd -- "$script_dir/../.." && pwd)
python3 -B - "$repo_dir" <<'PY'
from pathlib import Path
import subprocess
import sys

exe = Path(sys.argv[1]) / 'briareos'


def run(*commands):
    """Return stdout and diagnostics for a batch of independent commands."""
    return subprocess.run([exe, '--batch'], input='\n'.join(commands) + '\n',
                          text=True, capture_output=True, timeout=5)


identity = 'vbar_el3 (s3_6_c12_c0_0)\n'
for selector in ('VBAR_EL3', 'S3_6_C12_C0_0'):
    result = run('sysreg ' + selector)
    assert result.returncode == 0 and result.stdout == identity and not result.stderr, result

# SPSel names and generic selectors use the same single-bit field layout.
spsel_identity = 'spsel (s3_0_c4_c2_0)\n'
for selector in ('spsel', 'SPSel', 'S3_0_C4_C2_0'):
    result = run('sysreg ' + selector)
    assert result.returncode == 0 and result.stdout == spsel_identity and not result.stderr, result
    for value, selection, reserved in [
        (0, 'SP [0] = 0  SP_EL0', False),
        (1, "SP [0] = 1  SP_ELx (current exception level's stack pointer)", False),
        (2, 'SP [0] = 0  SP_EL0', True),
        (0xffffffffffffffff, "SP [0] = 1  SP_ELx (current exception level's stack pointer)", True),
    ]:
        result = run(f'sysreg {selector} {value:#x}')
        expected = spsel_identity + f'Value: {value:#018x}\n  {selection}\n'
        if reserved:
            expected += '  RES0 [63:1] has nonzero bits\n'
        assert result.returncode == 0 and result.stdout == expected and not result.stderr, result

vector_rows = [
    '  Origin        | Offset |      Sync |       IRQ |       FIQ |    SError',
    '                |        |    +0x000 |    +0x080 |    +0x100 |    +0x180',
    '  --------------+--------+-----------+-----------+-----------+----------',
    '  EL3 SP_EL0    | +0x000 | 0xe095800 | 0xe095880 | 0xe095900 | 0xe095980',
    '  EL3 SP_EL3    | +0x200 | 0xe095a00 | 0xe095a80 | 0xe095b00 | 0xe095b80',
    '  Lower AArch64 | +0x400 | 0xe095c00 | 0xe095c80 | 0xe095d00 | 0xe095d80',
    '  Lower AArch32 | +0x600 | 0xe095e00 | 0xe095e80 | 0xe095f00 | 0xe095f80',
]
for selector, value in [('VBAR_EL3', '0xe095800'), ('S3_6_C12_C0_0', '0xe095fff')]:
    result = run(f'sysreg {selector} {value}')
    assert result.returncode == 0 and not result.stderr, result
    assert 'EL3 exception vectors (base + row offset + column offset)' in result.stdout, result
    assert result.stdout.splitlines()[-len(vector_rows):] == vector_rows, result

result = run('sysreg VBAR_EL3 0xffffffffffffffff')
assert result.returncode == 0 and not result.stderr, result
assert 'RES0 [10:0] has nonzero bits' in result.stdout, result
table = result.stdout.splitlines()[-len(vector_rows):]
rule = table[2]
assert len({len(row) for row in table}) == 1, result
dividers = [i for i, char in enumerate(rule) if char == '+']
assert len(dividers) == 5, result
for row in table[:2] + table[3:]:
    assert [i for i, char in enumerate(row) if char == '|'] == dividers, result
assert [cell.strip() for cell in table[-1].split('|')[-4:]] == [
    '0xfffffffffffffe00', '0xfffffffffffffe80', '0xffffffffffffff00', '0xffffffffffffff80',
], result

for command, text in [
    ('VBAR_EL3 0x0e098000', ['Vector base [63:11] = 0x000000000e098000']),
    ('VBAR_EL3 0x0e0987ff', ['Value: 0x000000000e0987ff',
                             'Vector base [63:11] = 0x000000000e098000', 'RES0 [10:0]']),
    ('SCR_EL3 0x4000000000000405', ['NSE [62] = 1', 'RW [10] = 1',
                                    'FIQ [2] = 1', 'IRQ [1] = 0', 'NS [0] = 1']),
    ('SCTLR_EL3 0x100d', ['I [12] = 1', 'SA [3] = 1', 'C [2] = 1', 'M [0] = 1']),
    ('s3_6_c4_c0_0 0x400003c9', ['M [4:0] = 0x9  AArch64 EL2h (SP_EL2)',
                                 'Z [30] = 1', 'N [31] = 0', 'D [9] = 1', 'F [6] = 1']),
    ('SPSR_EL3 0x1', ['Reserved AArch64 mode']),
    ('SPSR_EL3 0x213', ['AArch32 state (field layout unavailable)']),
    ('ELR_EL3 18446744073709551615', ['Return address [63:0] = 0xffffffffffffffff']),
    ('MIDR_EL1 0', ['midr_el1 (s3_0_c0_c0_0)', 'Value: 0x0000000000000000',
                    'Field layout unavailable.']),
    ('s3_7_c15_c15_7 0', ['s3_7_c15_c15_7 (unnamed selector)', 'Field layout unavailable.']),
]:
    result = run('sysreg ' + command)
    assert result.returncode == 0 and not result.stderr, result
    assert all(fragment in result.stdout for fragment in text), result
    if command == 'SPSR_EL3 0x213':
        assert 'Saved debug exception mask' not in result.stdout, result

for command, diagnostic in [
    ('sysreg', 'usage: sysreg <name|selector> [value]'),
    ('sysreg VBAR_EL3 0 extra', 'usage: sysreg <name|selector> [value]'),
    ('sysreg unknown', 'unknown A64 system register or invalid selector (see help sysreg)'),
    ('sysreg s3_6_c16_c0_0', 'unknown A64 system register or invalid selector'),
    ('sysreg VBAR_EL3 18446744073709551616', 'invalid unsigned 64-bit system-register value'),
    ('sysreg VBAR_EL3 -1', 'invalid unsigned 64-bit system-register value'),
    ('sysreg VBAR_EL3 0x123junk', 'invalid unsigned 64-bit system-register value'),
]:
    result = run(command, 'sysreg VBAR_EL3')
    assert result.returncode == 1 and result.stdout == identity, result
    assert diagnostic in result.stderr and result.stderr.count('[ERROR]') == 1, result

print('CLI system register lookup and value inspection: PASSED')
PY

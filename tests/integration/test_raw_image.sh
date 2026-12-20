#!/bin/bash
# Verify flat-image inspection at an explicit mapped base through the CLI.
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_dir=$(cd -- "$script_dir/../.." && pwd)
python3 -B - "$repo_dir" <<'PY'
from pathlib import Path
import os
import re
import subprocess
import sys

repo = Path(sys.argv[1])
sys.path.insert(0, str(repo / 'tools/a64'))
from survey_instructions import normalize_assembly

base = 0x2345000
raw = repo / 'tests/data/valid/raw_sample.bin'


def run(*commands, load_base=base):
    """Open the flat fixture through the production CLI and capture its results."""
    return subprocess.run([repo / 'briareos', '--batch', '--log-level', 'error'],
                          input=f'load --raw "{raw}" {load_base:#x}\n' + '\n'.join(commands) + '\n',
                          encoding='utf-8', capture_output=True, timeout=10,
                          env=dict(os.environ, LC_ALL='C.UTF-8'))


def instruction_rows(listing):
    """Extract addresses, words, and normalized assembly from either listing."""
    return [(int(address, 16), int(word, 16), normalize_assembly(assembly))
            for address, word, assembly in
            re.findall(r'^\s*(?:0x)?([0-9a-f]+):\s+([0-9a-f]{8})\s+([^\n]+)$',
                       listing, re.M)]


# The final three bytes are mapped data, starting at an aligned address.
result = run('read 0x2345014 3', 'read 0x2345015 2')
assert result.returncode == 0 and not result.stderr, result
assert result.stdout.splitlines() == [
    'Read 3 bytes at 0x2345014:',
    '0x2345014: 12 34 56  |.4V|',
    'Read 2 bytes at 0x2345015:',
    '0x2345015: 34 56  |4V|',
], result.stdout

# Numeric reads combine the requested bytes in little-endian order, even when unaligned.
result = run('read 0x2345000 --u16', 'read 0x2345000 --u32', 'read 0x2345000 --u64',
             'read 0x2345003 --u16', 'read 0x2345001 --u32', 'read 0x2345001 --u64')
assert result.returncode == 0 and result.stderr == '', result
assert result.stdout.splitlines() == [
    '0x00a0', '0x100000a0', '0x90000001100000a0',
    '0x0110', '0x01100000', '0x4090000001100000',
], result

result = run('read 0x2345000 2 --u16', 'read 0x2345000 2 --u32',
             'read 0x2345000 2 --u64', 'read 0x2345001 2 --u32',
             'read 0x2345000 1 --u64')
assert result.returncode == 0 and result.stderr == '', result
assert result.stdout.splitlines() == [
    '0x2345000: 0x00a0', '0x2345002: 0x1000',
    '0x2345000: 0x100000a0', '0x2345004: 0x90000001',
    '0x2345000: 0x90000001100000a0', '0x2345008: 0x1400004054000040',
    '0x2345001: 0x01100000', '0x2345005: 0x40900000',
    '0x90000001100000a0',
], result
for width in (2, 4, 8):
    option = f'--u{width * 8}'
    for count in ('0', '-1', 'bad', str(256 // width + 1), '18446744073709551615'):
        result = run(f'read 0x2345000 {count} {option}')
        assert result.returncode == 1 and result.stdout == '', result
        assert 'invalid count' in result.stderr, result
    # The first value fits, but the following value would cross the end.
    result = run(f'read {base + 23 - width:#x} 2 {option}')
    assert result.returncode == 1 and result.stdout == '', result
    assert 'read exceeds segment bounds' in result.stderr, result

# Each range is one byte short at the end of the mapped image.
for address, option in ((0x2345016, '--u16'), (0x2345014, '--u32'), (0x2345010, '--u64')):
    result = run(f'read {address:#x} {option}')
    assert result.returncode == 1 and result.stdout == '', result
    assert 'read exceeds segment bounds' in result.stderr, result

expected = [
    (0x2345000, 0x100000a0, 'adr x0, 0x2345014'),
    (0x2345004, 0x90000001, 'adrp x1, 0x2345000'),
    (0x2345008, 0x54000040, 'b.eq 0x2345010'),
    (0x234500c, 0x14000040, 'b 0x234510c'),
    (0x2345010, 0xd65f03c0, 'ret'),
]
result = run('decode 0x2345000', 'decode 0x2345004')
assert result.returncode == 0 and not result.stderr, result
assert result.stdout.splitlines() == [expected[0][2], expected[1][2]], result.stdout
result = run('disassemble 0x2345000 5')
assert result.returncode == 0 and not result.stderr, result
assert instruction_rows(result.stdout) == expected, result.stdout
result = run('disassemble 0x2345004')
assert result.returncode == 0 and not result.stderr, result
assert instruction_rows(result.stdout) == expected[1:], result.stdout

# Interpret the same raw file at the CLI mapping base and end before the data.
reference = subprocess.run(
    ['aarch64-linux-gnu-objdump', '-D', '-b', 'binary', '-m', 'aarch64',
     '-M', 'no-aliases', f'--adjust-vma={base:#x}', f'--stop-address={base + 20:#x}', raw],
    check=True, encoding='utf-8', capture_output=True, timeout=10)
assert instruction_rows(reference.stdout) == expected, reference.stdout

for command, error in [
    ('read 0x2345016 2', 'read exceeds segment bounds'),
    ('read 0x2345017 0', 'not mapped'),
    ('decode 0x2345001', 'not four-byte aligned'),
    ('decode 0x2345014', 'read exceeds segment bounds'),
    ('decode 0x234510c', 'not mapped'),
    ('disassemble 0x2345014', 'read exceeds segment bounds'),
]:
    result = run(command)
    assert result.returncode == 1 and result.stdout == '', result
    assert error in result.stderr, (command, result.stderr)

result = run('disassemble 0x2345010 2')
assert result.returncode == 1 and 'read exceeds segment bounds' in result.stderr, result
assert instruction_rows(result.stdout) == expected[-1:], result.stdout

# B0 ends at the conditional branch. Its taken path returns through X30.
# The other block jumps to an unmapped address and remains a resolved block.
listing = """CFG at 0x2345000: 3 blocks, 5 words
B0 @ 0x2345000:
  0x2345000: 100000a0  adr x0, 0x2345014
  0x2345004: 90000001  adrp x1, 0x2345000
  0x2345008: 54000040  b.eq 0x2345010
    branch -> B1 (0x2345010)
    fallthrough -> B2 (0x234500c)
B1 @ 0x2345010:
  0x2345010: d65f03c0  ret
    return -> x30 (unresolved)
B2 @ 0x234500c:
  0x234500c: 14000040  b 0x234510c
    branch -> 0x234510c (unreadable)
"""
result = run('cfg 0x2345000')
assert result.returncode == 0 and not result.stderr, result
assert result.stdout == listing, result.stdout

# Remap the graph across a change in address width. The branch operand,
# block heading, resolved edge, and instruction row share the same spelling.
result = run('cfg 0xff0', load_base=0xff0)
assert result.returncode == 0 and not result.stderr, result
assert '  0xff8:  54000040  b.eq 0x1000\n' in result.stdout, result.stdout
assert '    branch -> B1 (0x1000)' in result.stdout, result.stdout
assert '    fallthrough -> B2 (0xffc)' in result.stdout, result.stdout
assert 'B1 @ 0x1000:\n  0x1000: d65f03c0  ret\n' in result.stdout, result.stdout
assert '  0xffc:  14000040  b 0x10fc\n' in result.stdout, result.stdout
assert '    branch -> 0x10fc (unreadable)' in result.stdout, result.stdout

for address in (0, 0xffffffff00000000):
    result = run(f'cfg {address:#x}', load_base=address)
    assert result.returncode == 0 and not result.stderr, result
    assert result.stdout.startswith(f'CFG at {address:#x}: 3 blocks, 5 words\n')
    assert f'B1 @ {address + 16:#x}:' in result.stdout, result.stdout

result = run('cfg 0x2345000 --graph')
assert result.returncode == 0 and not result.stderr, result
diagram = result.stdout
# Extract each box's contents by its column, allowing the shorter edge
# labels to place multiple blocks on the same row.
lines = diagram.splitlines()
blocks = {}
for index, line in enumerate(lines):
    for header in re.finditer(r'│ (B\d+ @ 0x[0-9a-f]+)', line):
        left = header.start()
        right = line.index('│', header.end())
        contents = []
        for row in lines[index:]:
            if len(row) <= right or row[left] != '│':
                break
            contents.append(row[left:right + 1])
        blocks[header[1]] = '\n'.join(contents)
assert list(blocks) == [
    'B0 @ 0x2345000', 'B1 @ 0x2345010', 'B2 @ 0x234500c'
], diagram
entry, return_block, outside = blocks.values()
assert 'T branch -> B1' in entry and 'F fallthrough -> B2' in entry, diagram
assert 'return -> x30 (unresolved)' in return_block, diagram
assert 'branch -> 0x234510c (unreadable)' in outside, diagram

print('CLI raw binary reads, objdump comparison, and CFG integration: PASSED')
PY

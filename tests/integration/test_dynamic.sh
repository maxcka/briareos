#!/bin/bash
# Verify symbol discovery through real linked PT_DYNAMIC tables.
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
fixtures = repo / 'tests/data'


def run(image, *commands):
    """Load the first image, issue the requested inspections, and capture diagnostics."""
    return subprocess.run(
        [repo / 'briareos', '--batch', '--log-level', 'error'],
        input='\n'.join([f'load "{image}"', *commands]) + '\n',
        encoding='utf-8', capture_output=True, timeout=10,
        env=dict(os.environ, LC_ALL='C.UTF-8'))


for name in ('pie', 'shared'):
    original = fixtures / f'valid/dynamic_{name}.elf'
    stripped = fixtures / f'valid/dynamic_{name}_sectionless.elf'
    reference = subprocess.run(['aarch64-linux-gnu-readelf', '--dyn-syms', '--wide', original],
                               check=True, text=True, capture_output=True, timeout=10).stdout
    match = re.search(r'^\s*\d+:\s+([0-9a-f]+)\s+(\d+)\s+FUNC.*\bclient_entry$', reference, re.M)
    assert match and int(match[2]) == 24, reference
    address = int(match[1], 16)
    result = run(stripped, 'print sections', 'symbols --prefix client_', 'decode client_entry',
                 'read client_entry+4 4', 'disassemble client_entry', 'cfg client_entry')
    assert result.returncode == 0 and not result.stderr, result
    assert result.stdout.startswith('No section headers.\n')
    assert re.search(rf'^{address:#018x} function\s+24  client_entry$', result.stdout, re.M)
    assert 'stp x29, x30, [sp, #-0x10]!' in result.stdout
    assert f'Read 4 bytes at {address + 4:#x}:' in result.stdout
    assert len(re.findall(r'^0x[0-9a-f]+ <client_entry(?:\+[^>]+)?>:', result.stdout, re.M)) == 6
    assert f'CFG at {address:#x}: 2 blocks, 6 words' in result.stdout
    assert 'return -> x30 (unresolved)' in result.stdout

    # The section-based view gives the same inspection addresses and labels.
    baseline = run(original, 'decode client_entry', 'disassemble client_entry', 'cfg client_entry')
    recovered = run(stripped, 'decode client_entry', 'disassemble client_entry', 'cfg client_entry')
    assert baseline.returncode == recovered.returncode == 0 and baseline.stdout == recovered.stdout

    result = run(stripped, 'decode imported_function', 'symbols --prefix imported_')
    assert result.returncode == 1 and 'undefined in this image' in result.stderr
    assert result.stdout == 'No matching symbol names.\n'

# GNU ld can emit an empty GNU hash for a PIE with only undefined dynamic
# references. The relocations still identify the symbol indices that matter.
imports = fixtures / 'valid/dynamic_gnu_imports_sectionless.elf'
result = run(imports, 'decode imported_function', 'read imported_data')
assert result.returncode == 1 and result.stderr.count('undefined in this image') == 2, result

valid = fixtures / 'valid/dynamic_pie_sectionless.elf'
for variant, diagnostic in [
    ('truncated', 'missing DT_NULL'),
    ('strtab', 'invalid PT_DYNAMIC symbol or string table'),
    ('strsz', 'invalid PT_DYNAMIC symbol or string table'),
    ('syment', 'invalid PT_DYNAMIC symbol or string table'),
    ('sysv_count', 'invalid or truncated DT_HASH'),
    ('gnu_bloom', 'invalid or truncated DT_GNU_HASH'),
    ('name', 'invalid name or section index'),
    ('relocation_symbol', 'invalid dynamic relocation symbol index'),
    ('relocation_slot', 'exceeds mapped bounds'),
    ('relocation_size', 'invalid or truncated dynamic relocation array'),
    ('plt_format', 'invalid DT_PLTREL'),
]:
    bad = fixtures / f'invalid/dynamic_{variant}.elf'
    result = run(valid, f'load "{bad}"', 'decode client_entry')
    assert result.returncode == 1 and diagnostic in result.stderr, result
    assert result.stdout == 'stp x29, x30, [sp, #-0x10]!\n', result.stdout


def relocation_rows(output):
    """Parse the CLI relocation slots, types, symbol indices, and addends."""
    return [(int(address, 16), kind, int(ident), int(symbol), addend, name)
            for address, kind, ident, symbol, addend, name in re.findall(
                r'^(0x[0-9a-f]+)\s+(R_AARCH64_\w+)\s+(\d+)\s+(\d+)\s+(\S+) +(.+)$',
                output, re.M)]


for source in ('pie', 'shared', 'gnu_imports'):
    original = fixtures / f'valid/dynamic_{source}.elf'
    reference = subprocess.run(['aarch64-linux-gnu-readelf', '-Wr', original],
                               check=True, text=True, capture_output=True, timeout=10).stdout
    expected = []
    for address, info, kind, name, addend in re.findall(
            r'^([0-9a-f]+)\s+([0-9a-f]+)\s+(R_AARCH64_\w+)\s+[0-9a-f]+ (\w+) \+ (\d+)$',
            reference, re.M):
        fields = int(info, 16)
        expected.append((int(address, 16), kind, fields & 0xffffffff, fields >> 32, addend, name))
    assert len(expected) == 2, reference
    assert {row[1] for row in expected} == {'R_AARCH64_JUMP_SLOT', 'R_AARCH64_GLOB_DAT'}
    for image in (original, fixtures / f'valid/dynamic_{source}_sectionless.elf'):
        result = run(image, 'print relocs')
        assert result.returncode == 0 and not result.stderr, result
        assert relocation_rows(result.stdout) == sorted(expected), result.stdout

original = fixtures / 'valid/dynamic_pie.elf'
reference = subprocess.run(['aarch64-linux-gnu-objdump', '-d', '-j', '.plt', original],
                           check=True, text=True, capture_output=True, timeout=10).stdout
stub = re.search(r'^([0-9a-f]+) <imported_function@plt>:', reference, re.M)
assert stub, reference
target = int(stub[1], 16)
for image in (original, valid):
    result = run(image, 'disassemble client_entry', 'cfg client_entry', 'cfg client_entry --graph')
    assert result.returncode == 0 and not result.stderr, result
    assert f'bl {target:#x} // import: imported_function' in result.stdout
    assert f'call -> {target:#x} (callee not followed) [import imported_function]' in result.stdout
    assert '[import' in result.stdout.split('┌', 1)[1]
    assert 'imported_function]' in result.stdout.split('┌', 1)[1]

for variant in ('ambiguous', 'altered_stub'):
    result = run(fixtures / f'valid/dynamic_{variant}.elf', 'disassemble client_entry',
                 'cfg client_entry', 'cfg client_entry --graph')
    assert result.returncode == 0 and not result.stderr, result
    assert f'bl {target:#x}' in result.stdout and '[import' not in result.stdout
    assert '// import:' not in result.stdout

result = run(fixtures / 'valid/dynamic_implicit_addend.elf', 'print relocs')
assert result.returncode == 0 and not result.stderr, result
assert [row[4] for row in relocation_rows(result.stdout)] == ['implicit', '0'], result.stdout
result = run(fixtures / 'valid/dynamic_plt_subrange.elf', 'print relocs', 'disassemble client_entry')
assert result.returncode == 0 and not result.stderr, result
assert len(relocation_rows(result.stdout)) == 2, result.stdout
assert '// import: imported_function' in result.stdout

result = run(fixtures / 'valid/decode_sample.elf', 'print relocs')
assert result.returncode == 0 and not result.stderr, result
assert result.stdout == 'No supported dynamic relocations.\n'

print('CLI dynamic symbols, relocations, PLT annotations and transactional rejection: PASSED')
PY

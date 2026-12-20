#!/bin/bash
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_dir=$(cd -- "$script_dir/../.." && pwd)
python3 -B - "$repo_dir" <<'PY'
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
repo = Path(sys.argv[1])
def run(lines):
    """Run inspection commands without mixing loader logging into metadata."""
    return subprocess.run([str(repo / 'briareos'), '--log-level', 'error'],
                          input='\n'.join(lines), text=True, capture_output=True, timeout=5)
for name in ['symbols_named_sections', 'disassemble_stripped', 'symbols_no_sections',
             'disassemble_bss', 'symbols_nobits']:
    path = repo / f'tests/data/valid/{name}.elf'
    data = path.read_bytes()
    result = run([f'load {path}', 'print image', 'print maps', 'print sections'])
    assert result.returncode == 0 and result.stderr == '', result.stderr
    assert f'File: {path}\n' in result.stdout
    assert 'Format: ELF\n' in result.stdout
    entry, = struct.unpack_from('<Q', data, 24)
    assert f'ELF entry: {entry:#018x}' in result.stdout
    phoff, = struct.unpack_from('<Q', data, 32)
    phnum, = struct.unpack_from('<H', data, 56)
    maps = re.findall(r'^(0x\w+) (0x\w+) ([RWX-]{3}) +(?:0x)(\w+) (0x\w+) (0x\w+)$',
                      result.stdout, re.M)
    expected = []
    for i in range(phnum):
        kind, flags, offset, addr, _, filesz, memsz, _ = struct.unpack_from('<IIQQQQQQ', data, phoff + 56*i)
        if kind == 1 and memsz:
            expected.append((addr, addr+memsz, ''.join(c if flags & f else '-' for c,f in [('R',4),('W',2),('X',1)]), offset, filesz, memsz-filesz))
    actual = [(int(a,16), int(b,16), f, int(o,16), int(s,16), int(z,16)) for a,b,f,o,s,z in maps]
    assert actual == expected, (actual, expected, result.stdout)
    if name == 'symbols_no_sections':
        assert 'No section headers.' in result.stdout
    if name == 'symbols_nobits':
        assert '(NOBITS: no file payload)' in result.stdout
    if name == 'symbols_named_sections':
        reference = subprocess.run(['aarch64-linux-gnu-readelf', '-SW', str(path)],
                                   text=True, capture_output=True, check=True).stdout
        for section in ['.text', '.symtab', '.strtab', '.dynsym', '.dynstr', '.shstrtab']:
            assert section in result.stdout and section in reference
path = repo / 'tests/data/valid/symbols_named_sections.elf'
result = run([f'load {path}', 'print image', 'load missing', 'print image', 'print sections'])
assert result.returncode == 1 and result.stdout.count(f'File: {path}\n') == 2
assert '.shstrtab' in result.stdout and '[ERROR]' in result.stderr
for selector in ['image', 'maps', 'sections']:
    result = run(['print ' + selector])
    assert result.returncode == 1 and 'no image is loaded' in result.stderr

with tempfile.TemporaryDirectory() as directory:
    raw = Path(directory, 'raw image.bin')
    subprocess.run(['aarch64-linux-gnu-objcopy', '-O', 'binary', '-j', '.text',
                    str(path), str(raw)], check=True, timeout=5)
    load_raw = f'load --raw "{raw}" 0x4000'
    result = run([load_raw, 'print image', 'print maps', 'symbols', 'decode 0x4000'])
    assert result.returncode == 0 and result.stderr == '', result
    assert result.stdout.startswith(f'File: {raw}\nFormat: raw AArch64\n'
                                    'Base: 0x0000000000004000\n'
                                    'End (exclusive): 0x0000000000004004\n'
                                    'Size (bytes): 4\n'), result.stdout
    assert ('0x0000000000004000 0x0000000000004004 ???   0x0000000000000000 '
            '0x0000000000000004 0x0000000000000000\n') in result.stdout
    assert 'Raw image has no symbol table. Use numeric addresses.\n' in result.stdout
    assert result.stdout.endswith('\nret\n'), result.stdout

    result = run([f'load "{path}"', load_raw, 'print ehdr', 'print phdrs',
                  'print sections', 'print relocs', 'decode main', 'load missing', 'decode 0x4000',
                  f'load "{path}"', 'decode main'])
    assert result.returncode == 1 and result.stdout == 'ret\nret\n', result
    assert result.stderr.count('[ERROR]') == 6, result.stderr
    for selector in ['ehdr', 'phdrs', 'sections', 'relocs']:
        assert f"raw images have no ELF metadata for 'print {selector}'" in result.stderr
    assert 'raw images require a numeric address' in result.stderr

    for command, diagnostic in [
        ('load --raw', 'usage: load'),
        (f'load --raw "{raw}"', 'usage: load'),
        (f'load --raw "{raw}" -1', 'invalid raw load base'),
        (f'load --raw "{raw}" 0xg', 'invalid raw load base'),
        (f'load --raw "{raw}" 0xffffffffffffffff', 'raw image address range overflows'),
    ]:
        result = run([f'load "{path}"', command, 'decode main'])
        assert result.returncode == 1 and result.stdout == 'ret\n', result
        assert diagnostic in result.stderr, result.stderr

print('CLI ELF and raw image inspection and replacement: PASSED')
PY

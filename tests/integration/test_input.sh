#!/bin/bash
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_dir=$(cd -- "$script_dir/../.." && pwd)
python3 -B - "$repo_dir" <<'PY'
from pathlib import Path
import subprocess
import sys
import tempfile

repo = Path(sys.argv[1])
fixture = repo / 'tests/data/valid/disassemble_sample.elf'
replacement = repo / 'tests/data/valid/symbols_both.elf'


def run(commands, directory):
    """Run literal batch input with separated results and diagnostics."""
    return subprocess.run([str(repo / 'briareos')], input='\n'.join(commands + ['exit', '']),
                          text=True, capture_output=True, cwd=directory, check=False)


with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    names = ['space file.elf', "single'file.elf", 'double"file.elf', 'back\\file.elf',
             '$HOME*;`id`$(id)#.elf']
    for name in names:
        (root / name).symlink_to(fixture)
    def escaped(text):
        """Backslash-escape syntax characters; no shell is involved."""
        return ''.join('\\' + c if c.isspace() or c in '\\"\'' else c for c in text)
    spellings = ["'space file.elf'", '"space file.elf"', 'space\\ file.elf',
                 "'space 'file.elf", *[escaped(name) for name in names]]
    for spelling in spellings:
        result = run(['load ' + spelling, 'decode "main"'], directory)
        assert result.returncode == 0, result.stderr
        assert '[ERROR]' not in result.stderr, result.stderr
        assert 'stp x29, x30' in result.stdout, result.stdout
    bad = ['load', f'load {replacement} extra', 'print', 'print ehdr extra',
           'symbols extra', 'read', 'read main 1 extra', 'decode', 'decode main extra',
           'disassemble', 'disassemble main 1 extra', 'loglevel info extra',
           'next 1 extra', 'function', 'function main 1 extra', 'help extra', 'help usage extra', 'exit extra', "load 'missing", 'load "missing',
           'load trailing\\', 'load a b c d e f g h', 'load ""']
    for command in bad:
        result = run([f'load {fixture}', command, 'decode main'], directory)
        assert result.returncode == 1, (command, result.stderr)
        assert '[ERROR]' in result.stderr, (command, result.stderr)
        assert result.stdout.count('stp x29, x30') == 1, (command, result.stdout)
        assert 'ELF Header:' not in result.stdout and 'Read ' not in result.stdout
        assert result.stderr.count('file loaded:') == 1, (command, result.stderr)
    result = run(['read', 'print', 'symbols extra', 'loglevel'], directory)
    assert result.returncode == 1, result.stderr
    assert result.stderr.count('usage:') == 3, result.stderr
    assert 'log level: info' in result.stdout
# Byte limits apply to complete lines; suffixes and embedded NUL never dispatch.
for length in (4095, 4096, 4097, 20000):
    data = b'loglevel' + b' ' * (length - len(b'loglevel')) + b'\nloglevel\nexit\n'
    result = subprocess.run([str(repo / 'briareos')], input=data, capture_output=True, check=False)
    assert result.returncode == (0 if length <= 4096 else 1), result.stderr
    expected = 2 if length <= 4096 else 1
    assert result.stdout.count(b'log level: info') == expected, (length, result.stdout[-200:])
    assert (b'exceeds 4096 bytes' in result.stderr) == (length > 4096)
for bad in (b'exit' + b' ' * 4093 + b'help', b'help\0exit'):
    result = subprocess.run([str(repo / 'briareos')], input=bad + b'\nloglevel\nexit', capture_output=True, check=False)
    assert result.returncode == 1, result.stderr
    assert b'log level: info' in result.stdout and b'[ERROR]' in result.stderr
    assert b'load <filename> - load ELF' not in result.stdout
result = subprocess.run([str(repo / 'briareos')], input=b'loglevel', capture_output=True, check=False)
assert result.returncode == 0, result.stderr
assert b'log level: info' in result.stdout
print('CLI quoted/bounded input integration: PASSED')
PY

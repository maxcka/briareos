#!/bin/bash
# Keep the command reference compact while exercising complete detailed pages.
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_dir=$(cd -- "$script_dir/../.." && pwd)
python3 -B - "$repo_dir" <<'PY'
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

repo = Path(sys.argv[1])
exe = str(repo / 'briareos')
commands = ['load', 'print', 'symbols', 'read', 'decode', 'disassemble',
            'loglevel', 'exit', 'help']


def run(text, *options, environment=None):
    """Capture results separately from diagnostics, without loading an image."""
    return subprocess.run([exe, *options], input=text, text=True,
                          capture_output=True, env=environment, timeout=5)


result = run('help\n')
assert result.returncode == 0 and result.stderr == '', result
compact = result.stdout
assert compact.startswith('Commands:\n')
rows = [line for line in compact.splitlines() if line.startswith('  ')]
assert len(rows) == len(commands), rows
assert [line.split()[0] for line in rows] == commands
# Descriptions share a column, and each command occupies exactly one short row.
for line in rows:
    assert re.fullmatch(r'  [a-z]+ +[A-Z].+', line), line
    assert line[15].isupper() and len(line) <= 80, line
assert 'Use help <command> for details, or help usage for general guidance.' in compact
for guidance in ['Ctrl-C', '4096', 'Tab completes', 'quoting', 'less', '.inst']:
    assert guidance not in compact, compact

# Every public command has its own independently addressable page before load.
for command in commands:
    result = run(f'help {command}\n')
    assert result.returncode == 0 and result.stderr == '', result
    assert result.stdout.startswith(command + ' - '), result.stdout
    assert f'Usage: {command}' in result.stdout and 'Example' in result.stdout
    assert result.stdout.endswith('\n')
result = run('help load\n')
assert 'regular ET_EXEC/ET_DYN file' in result.stdout
assert '512 MiB' in result.stdout and '128 MiB' in result.stdout
assert 'no runtime load bias or relocations' in result.stdout
result = run('help disassemble\n')
assert 'whole recorded extent' in result.stdout and 'larger than 256' in result.stdout
assert 'default to 16 instructions' in result.stdout
assert 'Scan 1..256 instructions linearly' in result.stdout
assert 'Count measures instructions; symbol offsets measure bytes.' in result.stdout
assert 'disassemble main+0x10 4' in result.stdout
result = run('help print\n')
assert 'Mappings include code and data.' in result.stdout and 'R/W/X' in result.stdout
assert 'range ends are exclusive' in result.stdout
result = run('help read\n')
assert '0..256, default 4' in result.stdout and 'one mapped segment' in result.stdout

# Global guidance is a separate complete page, with no interactive decorations.
usage = run('help usage\n')
assert usage.returncode == 0 and usage.stderr == ''
for section in ['Input and quoting', 'Addresses and counts', 'Terminal controls',
                'Paging', 'Batch mode and diagnostics']:
    assert section in usage.stdout, (section, usage.stdout)
assert '4096' in usage.stdout and 'Ctrl-C' in usage.stdout and 'Ctrl-D' in usage.stdout
assert 'symbol+offset' in usage.stdout and '--script FILE' in usage.stdout
assert 'Help -' not in usage.stdout and 'q quit' not in usage.stdout

# Rejected topics/arity write no page, and subsequent commands remain usable.
for command in ['help missing', 'help usage extra', 'help ""', 'help Decode',
                'help next', 'help function']:
    result = run(command + '\nloglevel\n')
    assert result.returncode == 1 and result.stdout == 'log level: info\n', result
    assert result.stderr.count('[ERROR]') == 1, result.stderr
    assert ('usage: help [command|usage]' if command.endswith(' extra')
            else 'unknown help topic') in result.stderr
fixture = repo / 'tests/data/valid/disassemble_sample.elf'
result = run(f'load {fixture}\nhelp missing\nhelp decode\ndecode main\n')
assert result.returncode == 1 and result.stdout.endswith('stp x29, x30, [sp, #-0x10]!\n')

# Startup help retains its options and uses the same compact command reference.
result = run('', '--help')
assert result.returncode == 0 and result.stderr == ''
assert 'Usage: briareos' in result.stdout and result.stdout.endswith(compact)

# A failing viewer on PATH must never affect batch or script help output.
with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    fake = root / 'less'
    fake.write_text('#!/bin/sh\nexit 3\n')
    fake.chmod(0o755)
    environment = dict(os.environ, PATH=directory)
    for options in [(), ('--batch',), ('--script', '-')]:
        result = run('help usage\n', *options, environment=environment)
        assert result.returncode == 0 and result.stdout == usage.stdout and result.stderr == ''
    script = root / 'commands.txt'
    script.write_text('help usage\n')
    result = run('', '--script', str(script), environment=environment)
    assert result.returncode == 0 and result.stdout == usage.stdout and result.stderr == ''

print('CLI compact and detailed help integration: PASSED')
PY

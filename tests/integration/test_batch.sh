#!/bin/bash
# Exercise startup, script policy, exit status, and real failing I/O streams.
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_dir=$(cd -- "$script_dir/../.." && pwd)
python3 -B - "$repo_dir" <<'PY'
from pathlib import Path
import os
import subprocess
import sys
import tempfile

repo = Path(sys.argv[1])
exe = str(repo / 'briareos')
fixture = repo / 'tests/data/valid/disassemble_sample.elf'


def run(*options, data=''):
    """Capture a bounded batch invocation; never merge diagnostics into results."""
    return subprocess.run([exe, *options], input=data, text=True,
                          capture_output=True, timeout=10)


def status(result, expected):
    """Require an exact exit status and no interactive decorations."""
    assert result.returncode == expected, (result.returncode, result.stdout, result.stderr)
    assert '██' not in result.stdout, result.stdout
    assert not any(line.startswith('> ') for line in result.stdout.splitlines()), result.stdout


for options, expected in [(('--help',), 'Usage: briareos'),
                          (('--version',), 'briareos 0.2.0')]:
    result = run(*options, data='unknown\n')
    status(result, 0)
    assert expected in result.stdout and result.stderr == ''
    if options == ('--version',):
        assert result.stdout == 'briareos 0.2.0\n'
    else:
        assert '-d, --disassemble FILE' in result.stdout
for options in [('--unknown',), ('program.elf',), ('--log-level',),
                ('--log-level', 'DEBUG'), ('--log-level', 'trace'),
                ('--script',), ('--script', 'one', '--script', 'two'),
                ('-d',), ('--disassemble',), ('-d', str(fixture), '--script', '-'),
                ('--script', '-', '-d', str(fixture)),
                ('-d', str(fixture), '--disassemble', str(fixture)),
                ('--help', '--unknown')]:
    result = run(*options)
    status(result, 2)
    assert result.stdout == '' and 'Usage:' in result.stderr and '[ERROR]' in result.stderr
for options in [(), ('--batch',), ('--script', '-')]:
    result = run(*options, data='loglevel\n')
    status(result, 0)
    assert result.stdout == 'log level: info\n' and result.stderr == ''
for level in ('debug', 'info', 'error'):
    result = run('--log-level', level, data=f'load {fixture}\ndisassemble main 1\n')
    status(result, 0)
    assert result.stdout.startswith('0x10000 <main>:')
    assert '[ERROR]' not in result.stderr and '[INFO' not in result.stdout
    assert ('[DEBUG]' in result.stderr) == (level == 'debug')
    assert ('file loaded:' in result.stderr) == (level != 'error')
# Each handler reports failure, regardless of log verbosity or later successes.
for command in ['unknown', "load 'unterminated", 'load missing-file.elf',
                'print ehdr', 'symbols', 'read main', 'decode main',
                'disassemble main', 'loglevel trace', 'help extra', 'help usage extra', 'exit extra']:
    result = run('--log-level', 'error', data=command + '\nloglevel\nexit\n')
    status(result, 1)
    assert result.stdout == 'log level: error\n' and '[ERROR]' in result.stderr
result = run(data=f'load {fixture}\nprint invalid\ndecode missing\ndecode main\nexit\nloglevel\n')
status(result, 1)
assert result.stderr.count('[ERROR]') == 2
assert result.stdout.startswith('stp x29, x30') and 'log level:' not in result.stdout
# Annotations are successful disassembly results, distinct from a failed decode.
result = run('--batch', data=f'load {fixture}\ndisassemble main\nexit\n')
status(result, 0)
assert '// unsupported' in result.stdout and '// unallocated' in result.stdout

result = run('--log-level', 'error', data=f'load {fixture}\ndisassemble --all\n')
status(result, 0)
whole_elf = result.stdout
assert '// unsupported' in whole_elf and len(whole_elf.splitlines()) > 256
for option in ('-d', '--disassemble'):
    result = run(option, str(fixture), data='unknown\n')
    status(result, 0)
    assert result.stdout == whole_elf and result.stderr == ''

with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    spaced = root / "binary's name.elf"
    spaced.symlink_to(fixture)
    result = run('-d', str(spaced))
    status(result, 0)
    assert result.stdout == whole_elf and result.stderr == ''
    for path in (root / 'missing.elf', repo / 'tests/data/valid/raw_sample.bin'):
        result = run('-d', str(path))
        status(result, 1)
        assert result.stdout == '' and '[ERROR]' in result.stderr

    script = root / 'commands with spaces.txt'
    script.write_text(f'load {fixture}\nunknown\ndecode main')
    result = run('--script', str(script), data='loglevel\n')
    status(result, 1)
    assert 'stp x29, x30' in result.stdout and 'log level:' not in result.stdout
    script.write_text('loglevel\nexit\nunknown\n')
    result = run('--script', str(script))
    status(result, 0)
    assert result.stdout == 'log level: info\n' and result.stderr == ''
    result = run('--script', str(root / 'missing'))
    status(result, 1)
    assert 'failed to open script' in result.stderr
    result = run('--script', directory)
    status(result, 1)
    assert 'failed to read command input' in result.stderr
    # An unreadable stdin descriptor exercises the automatic batch path too.
    fd = os.open(directory, os.O_RDONLY)
    try:
        result = subprocess.run([exe], stdin=fd, capture_output=True, text=True, timeout=10)
    finally:
        os.close(fd)
    status(result, 1)
    assert 'failed to read command input' in result.stderr
# Buffered flush errors must fail even when formatting calls initially succeeded.
with open('/dev/full', 'w') as full:
    for options, data in [(('--help',), ''), ((), 'help usage\n'), ((), 'loglevel\n'),
                          (('-d', str(fixture)), ''),
                          ((), f'load {fixture}\ndecode main\n')]:
        result = subprocess.run([exe, *options], input=data, text=True,
                                stdout=full, stderr=subprocess.PIPE, timeout=10)
        assert result.returncode == 1 and 'failed to write command output' in result.stderr
# Closed output readers return a checked error rather than dying from SIGPIPE.
read_fd, write_fd = os.pipe()
os.close(read_fd)
try:
    result = subprocess.run([exe, '--help'], stdout=write_fd,
                            stderr=subprocess.PIPE, text=True, timeout=10)
finally:
    os.close(write_fd)
assert result.returncode == 1 and 'failed to write command output' in result.stderr
with open('/dev/full', 'w') as full:
    result = subprocess.run([exe], input='unknown\n', text=True,
                            stdout=subprocess.PIPE, stderr=full, timeout=10)
assert result.returncode == 1
# Direct disassembly and explicit batch can run with a terminal as stdin.
master, slave = os.openpty()
try:
    result = subprocess.run([exe, '-d', str(fixture)], stdin=slave, capture_output=True,
                            text=True, timeout=10)
    status(result, 0)
    assert result.stdout == whole_elf and result.stderr == ''

    child = subprocess.Popen([exe, '--batch'], stdin=slave,
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    os.write(master, b'loglevel\nexit\n')
    stdout, stderr = child.communicate(timeout=10)
    assert child.returncode == 0 and stdout == 'log level: info\n' and stderr == ''
finally:
    os.close(master)
    os.close(slave)
print('CLI batch/startup integration: PASSED')
PY

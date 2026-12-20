#!/bin/bash
# ELF names are untrusted display data, including in diagnostics and completion.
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

with tempfile.TemporaryDirectory(prefix='briareos-terminal-text-') as directory:
    path = Path(directory) / 'image\x1b[32m.elf'
    cases = [('escape', b'm\x1b[0', b'm\\x1b[0'),
             ('c1', b'm\x9b[0', b'm\\x9b[0'),
             ('utf8_c1', b'm\xc2\x9b0', b'm\\xc2\\x9b0'),
             ('utf8', 'mé0'.encode(), 'mé0'.encode())]
    for label, raw_name, display_name in cases:
        fixture = repo / 'tests/data/valid' / f'symbols_terminal_{label}.elf'
        path.write_bytes(fixture.read_bytes())
        commands = (b'load "' + os.fsencode(path) + b'"\n'
                    b'symbols\nsymbols --prefix "' + raw_name + b'" --limit 1\n'
                    b'print image\nprint sections\n'
                    b'decode "' + raw_name + b'"\n'
                    b'read "' + raw_name + b'" 4\n'
                    b'disassemble "' + raw_name + b'"\n'
                    b'disassemble 0x10000 1\nexit\n')
        result = subprocess.run([str(repo / 'briareos')], input=commands,
                                capture_output=True, timeout=10)
        assert result.returncode == 0, result.stderr
        for output in (result.stdout, result.stderr):
            assert all(byte >= 32 or byte == 10 for byte in output), repr(output)
            assert b'\x9b' not in output, repr(output)
        assert result.stdout.splitlines().count(
            b'0x0000000000010000 function          4  ' + display_name) == 2, result.stdout
        assert b'<' + display_name + b'>:' in result.stdout, result.stdout
        assert b'\\x1b[31m' in result.stdout, result.stdout
        assert b'image\\x1b[32m.elf' in result.stdout, result.stdout
        assert b'image\\x1b[32m.elf' in result.stderr, result.stderr
        assert result.stdout.count(b'd65f03c0  ret') == 2, result.stdout

        # Error messages must use the same display rule without rewriting the
        # retained symbol. The undefined name is resolved before being rejected.
        result = subprocess.run([str(repo / 'briareos'), '--log-level', 'error'],
                                input=b'load "' + os.fsencode(path) + b'"\ndecode "bad\x1b"\n',
                                capture_output=True, timeout=10)
        assert result.returncode == 1, result.stderr
        assert b"symbol 'bad\\x1b' is undefined" in result.stderr, result.stderr
        assert b'\x1b' not in result.stderr, result.stderr

    result = subprocess.run([str(repo / 'briareos'), '--bad\x1b[2J'],
                            capture_output=True, timeout=10)
    assert result.returncode == 2 and b'--bad\\x1b[2J' in result.stderr
    assert b'\x1b' not in result.stderr

print('CLI escaped ELF names, filenames, lookup, and diagnostics: PASSED')
PY

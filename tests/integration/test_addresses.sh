#!/bin/bash
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_dir=$(cd -- "$script_dir/../.." && pwd)
python3 -B - "$repo_dir" <<'PY'
from pathlib import Path
import subprocess
import sys
repo = Path(sys.argv[1])
fixture = repo / 'tests/data/valid/disassemble_sample.elf'
def run(command):
    """Resolve through the production CLI and capture results independently of logs."""
    return subprocess.run([str(repo / 'briareos'), '--log-level', 'error'],
                          input=f'load {fixture}\n{command}\n', text=True,
                          capture_output=True, timeout=5)
for command, suffix in [('read', ' 4'), ('decode', ''), ('disassemble', ' 2')]:
    for symbolic, numeric in [('main+4', '0x10004'), ('done-0x4', '0x10034'),
                              ('main+010', '0x10008'), ('main+0', '0x10000')]:
        actual, expected = run(command + ' ' + symbolic + suffix), run(command + ' ' + numeric + suffix)
        assert actual.returncode == expected.returncode == 0, (actual.stderr, expected.stderr)
        assert actual.stdout == expected.stdout and actual.stdout
for command in ['decode main+1', 'disassemble main+1 1', 'read main+0x100000 4',
                'read main-0x10001', 'decode main+0xffffffffffffffff',
                'read main+', 'read main+4+4', 'read missing+4']:
    result = run(command)
    assert result.returncode == 1 and result.stdout == '' and '[ERROR]' in result.stderr, result
print('CLI symbol-relative addresses integration: PASSED')
PY

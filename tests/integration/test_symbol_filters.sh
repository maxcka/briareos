#!/bin/bash
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_dir=$(cd -- "$script_dir/../.." && pwd)
python3 -B - "$repo_dir" <<'PY'
from pathlib import Path
import subprocess
import sys
repo = Path(sys.argv[1])
def run(command, fixture='decode_sample'):
    """Capture a filtered listing from a generated, real loader-owned image."""
    return subprocess.run([str(repo / 'briareos'), '--log-level', 'error'],
        input=f'load {repo}/tests/data/valid/{fixture}.elf\n{command}\n',
        text=True, capture_output=True, timeout=5)
def rows(result):
    """Read only symbol data rows, preserving their displayed order."""
    assert result.returncode == 0 and result.stderr == '', result.stderr
    return [line.split() for line in result.stdout.splitlines() if line.startswith('0x')]
original = rows(run('symbols'))
assert len(original) > 4
for filters, expected in [('--prefix sample_', [r for r in original if r[3].startswith('sample_')]),
                          ('--type object', [r for r in original if r[1] == 'object']),
                          ('--type label', [r for r in original if r[1] == 'label']),
                          ('--type function', [r for r in original if r[1] == 'function']),
                          ('--limit 1', original[:1]), ('--limit 0x2', original[:2]),
                          ('--prefix ""', original),
                          ('--prefix sample_ --type object --limit 1',
                           [r for r in original if r[3].startswith('sample_') and r[1]=='object'][:1])]:
    assert rows(run('symbols ' + filters)) == expected, filters
assert len(rows(run('symbols --prefix main --limit 1', 'symbols_both'))) == 1
assert rows(run('symbols --prefix puts', 'symbols_both')) == []
for fixture in ['disassemble_stripped', 'symbols_no_sections', 'symbols_special', 'symbols_tls']:
    result = run('symbols --type function', fixture)
    assert rows(result) == [] and 'No matching symbol names.' in result.stdout
for bad in ['--prefix', '--type code', '--limit 0', '--limit -1', '--limit 18446744073709551616',
            '--limit x', '--prefix a --prefix b', '--type label --type object',
            '--limit 1 --limit 2', '--all', '--unknown value']:
    result = run('symbols ' + bad)
    assert result.returncode == 1 and 'usage: symbols' in result.stderr and result.stdout == '', bad
print('CLI symbol filters integration: PASSED')
PY

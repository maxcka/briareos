#!/bin/bash
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_dir=$(cd -- "$script_dir/../.." && pwd)
python3 -B - "$repo_dir" <<'PY'
from pathlib import Path
import re
import subprocess
import sys
repo = Path(sys.argv[1])
fixture = repo / 'tests/data/valid/disassemble_sample.elf'
def run(commands, image=fixture):
    """Capture complete scans, including rows preceding a later command failure."""
    prefix = [f'load {image}'] if image else []
    return subprocess.run([str(repo / 'briareos'), '--log-level', 'error'],
        input='\n'.join(prefix + commands), text=True, capture_output=True, timeout=5)
def addresses(result):
    """Extract only disassembly row PCs, retaining duplicates from retried scans."""
    pcs = re.findall(r'^0x(0|[1-9a-f][0-9a-f]{0,15})(?: <[^>]+>)?:', result.stdout, re.M)
    return [int(address, 16) for address in pcs]
result = run(['disassemble main'])
assert result.returncode == 0 and addresses(result) == list(range(0x10000,0x10040,4))
# A short function must not include its neighboring data, while explicit counts
# remain linear. Independent objdump output supplies the complete expected PCs.
for name, count in [('short_main', 8), ('long_run', 257)]:
    reference = subprocess.run(['aarch64-linux-gnu-objdump', '-d', '--disassemble=' + name,
                                str(fixture)], text=True, capture_output=True, check=True).stdout
    expected = [int(pc,16) for pc in re.findall(r'^\s*([0-9a-f]+):\s+[0-9a-f]{8}\s', reference, re.M)]
    assert len(expected) == count
    result = run(['disassemble ' + name])
    assert result.returncode == 0 and addresses(result) == expected, result
result = run(['disassemble short_main 10'])
assert result.returncode == 0 and len(addresses(result)) == 10
assert '.inst 0x6c6c6548' in result.stdout
result = run(['disassemble main 1', 'disassemble main+4 256'])
assert result.returncode == 0 and len(addresses(result)) == 257
result = run(['disassemble main'], repo / 'tests/data/valid/symbols_both.elf')
assert result.returncode == 0 and len(addresses(result)) == 1
# Numeric address tokens retain their meaning even if a function has that name.
result = run(['disassemble 1234'], repo / 'tests/data/valid/symbols_numeric_name.elf')
assert result.returncode == 1 and result.stdout == '' and 'not four-byte aligned' in result.stderr
# Ordinary scans remain linear across RET/function boundaries.
result = run(['disassemble done 3'])
assert result.returncode == 0 and addresses(result) == [0x10038,0x1003c,0x10040]
result = run(['disassemble max_run'])
assert result.returncode == 0 and len(addresses(result)) == 256
for commands, message in [(['next'], 'unknown command'),
                           (['next 1'], 'unknown command'),
                           (['disassemble missing'], 'not found'),
                           (['function main'], 'unknown command'),
                           (['function'], 'unknown command'),
                           (['disassemble main 257'], 'invalid count'),
                           (['disassemble main 0'], 'invalid count'),
                           (['disassemble'], 'usage:'), (['next 1 extra'], 'unknown command')]:
    result = run(commands)
    assert result.returncode == 1 and result.stdout == '' and message in result.stderr, result
result = run(['disassemble main 1', 'disassemble main+1 1', 'function main', 'disassemble main+4 1'])
assert result.returncode == 1 and addresses(result) == [0x10000,0x10004]
result = run(['disassemble main 1', 'load missing-file', 'disassemble main+4 1'])
assert result.returncode == 1 and addresses(result) == [0x10000,0x10004]
result = run(['disassemble main 1', f'load {fixture}', 'disassemble main+4 1'])
assert result.returncode == 0 and addresses(result) == [0x10000,0x10004]
for name, message in [('zero_extent', 'no recorded extent'), ('partial_extent', 'partial-word'),
                      ('overflow_extent', 'overflowing'), ('unaligned', 'unaligned')]:
    result = run(['disassemble main'], repo / f'tests/data/valid/symbols_{name}.elf')
    assert result.returncode == 1 and result.stdout == '' and message in result.stderr, result
result = run(['disassemble 0x2000 2'], repo / 'tests/data/valid/disassemble_partial.elf')
assert result.returncode == 1 and addresses(result) == [0x2000]
assert result.stderr.count('fetching instruction at 0x0000000000002004') == 1
result = run(['disassemble main', 'disassemble 0x10000 2'], repo / 'tests/data/valid/disassemble_stripped.elf')
assert result.returncode == 1 and addresses(result) == [0x10000,0x10004]
for command in ['disassemble main']:
    result = run([command], None)
    assert result.returncode == 1 and 'no image is loaded' in result.stderr
result = run(['help', 'next', 'next 4', 'function main', 'disassemble main'])
assert result.returncode == 1 and result.stderr.count('unknown command') == 3
assert not re.search(r'^(?:function|next)(?: |$)', result.stdout, re.M)
assert addresses(result) == list(range(0x10000,0x10040,4))
print('CLI whole-function disassembly integration: PASSED')
PY

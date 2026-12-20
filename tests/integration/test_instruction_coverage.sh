#!/bin/bash

# Inspect every strict-survey application word through the real loader and
# bounded disassemble command. The inventory and its ELFs share a directory;
# tests use a temporary directory, and make uses the ignored survey build tree.
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_dir=$(cd -- "$script_dir/../.." && pwd)
if [[ $# -ne 1 ]]; then
    printf 'usage: %s <survey-inventory.json>\n' "$0" >&2
    exit 1
fi

python3 -B - "$repo_dir" "$1" <<'PY'
from collections import Counter
import json
from pathlib import Path
import re
import subprocess
import sys

repo, inventory_path = map(Path, sys.argv[1:])
sys.path.insert(0, str(repo / 'tools/a64'))
from survey_instructions import normalize_assembly

inventory = json.loads(inventory_path.read_text())
acceptance = inventory['acceptance']
assert acceptance['required'] and acceptance['status'] == 'passed'
assert acceptance['profiles'] == ['default', 'integer'], 'both profiles must have strict acceptance'
runs = inventory['runs']
assert Counter((run['profile'], run['optimization']) for run in runs) == Counter(
    (profile, level) for profile in ('default', 'integer') for level in range(4)), 'missing/duplicate build'
controls = inventory['controls']
cases = [(controls['elf'], controls['functions'], controls['instructions'])]
for run in runs:
    cases.append((f"{run['profile']}-O{run['optimization']}.elf", run['functions'], run['instructions']))

checked = 0
for filename, functions, expected in cases:
    assert expected and all(row['supported'] and row['decoded'] and
        normalize_assembly(row['decoded']) == normalize_assembly(row['assembly']) for row in expected), 'invalid checked text'
    # Validate serialized extents as well as comparing text: missing/duplicate
    # records must not reduce the CLI check to a passing subset of a function.
    by_address = {row['address']: row for row in expected}
    assert len(by_address) == len(expected), 'duplicate inventory address'
    addresses = []
    commands = [f'load {inventory_path.parent / filename}']
    for function in functions:
        start, size = function['address'], function['size']
        assert start % 4 == 0 and size > 0 and size % 4 == 0
        rows = []
        for address in range(start, start + size, 4):
            assert address in by_address, 'missing inventory address'
            row = by_address[address]
            assert row['function'] == function['name']
            rows.append(row)
            addresses.append(address)
        # Each call respects the public 256-word bound. First use exact symbol
        # resolution, then numeric linked addresses for later chunks.
        for offset in range(0, len(rows), 256):
            target = function['name'] if offset == 0 else hex(rows[offset]['address'])
            commands.append(f'disassemble {target} {min(256, len(rows) - offset)}')
    assert len(addresses) == len(set(addresses)) == len(expected), 'overlapping/incomplete extents'
    result = subprocess.run([str(repo / 'briareos')], input='\n'.join(commands + ['exit', '']),
                            text=True, capture_output=True, check=True)
    assert '[ERROR]' not in result.stderr + result.stdout, result.stderr + result.stdout
    actual = re.findall(r'^0x(0|[1-9a-f][0-9a-f]{0,15})(?: <[^>]*>)?: +([0-9a-f]{8})  (.*)$',
                        result.stdout, re.MULTILINE)
    assert len(actual) == len(expected), f'CLI row count mismatch in {filename}: {result.stdout}'
    for (address, word, assembly), expected_address in zip(actual, addresses):
        row = by_address[expected_address]
        assert (int(address, 16), int(word, 16), normalize_assembly(assembly)) == (
            row['address'], row['word'], normalize_assembly(row['assembly'])), (
                f'CLI mismatch in {filename} at {address}: {assembly}; expected {row}')
    checked += len(actual)
print(f'CLI full coverage integration: PASSED ({checked} control/application words; both profiles O0–O3)')
PY

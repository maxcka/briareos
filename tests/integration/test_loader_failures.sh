#!/bin/bash
# Exercise failed replacements through the actual piped CLI, including a FIFO.
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_dir=$(cd -- "$script_dir/../.." && pwd)
python3 -B - "$repo_dir" <<'PY'
import os
from pathlib import Path
import subprocess
import sys
import tempfile

repo = Path(sys.argv[1])
valid = repo / 'tests/data/valid/symbols_named_sections.elf'


def check_replacement(path):
    """Require one failed load, the old symbol/bytes, and an error exit status."""
    commands = f'load "{valid}"\nload "{path}"\nread main 4\ndecode main\nprint image\n'
    result = subprocess.run([str(repo / 'briareos'), '--log-level', 'error'],
                            input=commands, text=True, capture_output=True, timeout=5)
    assert result.returncode == 1, (path, result)
    assert '[ERROR]' in result.stderr and 'File: ' + str(valid) in result.stdout
    assert 'c0 03 5f d6' in result.stdout and '\nret\n' in result.stdout, result.stdout


for path in sorted((repo / 'tests/data/invalid').glob('loader_*.elf')):
    check_replacement(path)
with tempfile.TemporaryDirectory() as directory:
    fifo = Path(directory) / 'source fifo'
    os.mkfifo(fifo)
    # No writer opens the FIFO: a blocking open would fail the timeout above.
    for path in [fifo, Path(directory), Path('/dev/null'), Path(directory) / 'missing']:
        check_replacement(path)
print('CLI malformed ELF/replacement/nonregular input: PASSED')
PY

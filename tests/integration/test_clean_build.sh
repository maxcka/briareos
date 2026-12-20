#!/bin/bash
# Build shipped production and fixture sources without preexisting outputs.
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_dir=$(cd -- "$script_dir/../.." && pwd)
python3 -B - "$repo_dir" <<'PY'
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

repo = Path(sys.argv[1])
with tempfile.TemporaryDirectory(prefix='briareos-clean-build-') as directory:
    destination = Path(directory)
    # Exclude all libraries, objects, executables, ISA inputs, generator tooling,
    # and local fixtures. This catches reliance on ignored build directories or
    # generated artifacts that were never shipped as C/header source.
    for folder in ['src', 'include']:
        for source in (repo / folder).rglob('*'):
            if source.is_file() and (source.suffix in {'.c', '.h'} or source.name == 'Makefile'):
                target = destination / source.relative_to(repo)
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(source, target)
    assert not (destination / 'lib').exists()
    build = subprocess.run(['make', '-C', str(destination / 'src')], text=True,
                           capture_output=True, timeout=120)
    assert build.returncode == 0, build.stdout + build.stderr
    for name in ['libbase.a', 'libloader.a', 'liba64.a', 'libanalysis.a']:
        assert (destination / 'lib' / name).stat().st_size > 0
    exe = str(destination / 'briareos')
    # Check the actual dependency closure, including indirect shared libraries.
    linked = subprocess.run(['ldd', exe], text=True, capture_output=True, timeout=5)
    assert linked.returncode == 0, linked.stderr
    assert 'libedit.so' in linked.stdout, linked.stdout
    version = subprocess.run([exe, '--version'], text=True, capture_output=True, timeout=5)
    assert version.returncode == 0 and version.stdout == 'briareos 0.2.0\n'
    assert version.stderr == ''
    batch = subprocess.run([exe], input='help\nloglevel\n', text=True,
                           capture_output=True, timeout=5)
    assert batch.returncode == 0 and batch.stderr == '', batch
    assert batch.stdout.startswith('Commands:\n') and 'log level: info\n' in batch.stdout
    assert '\x1b' not in batch.stdout and '██' not in batch.stdout
print('CLI clean production-source build without generator inputs: PASSED')

# Request the compiler/shell fixtures directly: the Python generators must not
# create missing directories first and accidentally hide a Makefile dependency.
fixtures = [
    '../data/valid/sample1.elf',
    '../data/valid/decode_sample.elf',
    '../data/valid/disassemble_sample.elf',
    '../data/valid/disassemble_stripped.elf',
    '../data/valid/cfg_sample.elf',
    '../data/valid/cfg_stripped.elf',
    '../data/valid/raw_sample.bin',
    '../data/invalid/bad_magic.elf',
]
for jobs in (1, 4):
    with tempfile.TemporaryDirectory(prefix='briareos-clean-fixtures-') as directory:
        destination = Path(directory)
        for source in (repo / 'tests/gen').rglob('*'):
            if source.is_file() and (source.suffix in {'.c', '.S', '.py', '.sh'} or
                                     source.name == 'Makefile'):
                target = destination / source.relative_to(repo)
                target.parent.mkdir(parents=True, exist_ok=True)
                # Preserve executable shell-generator permissions in this copy.
                shutil.copy2(source, target)
        generated = destination / 'tests/gen'
        assert not (destination / 'tests/data').exists()
        command = ['make', f'-j{jobs}', '-C', str(generated), *fixtures]
        build = subprocess.run(command, text=True, capture_output=True, timeout=60)
        assert build.returncode == 0, build.stdout + build.stderr
        outputs = [generated / name for name in fixtures]
        for output in outputs[:-1]:
            data = output.read_bytes()
            if output.suffix == '.bin':
                assert len(data) == 23 and data[-3:] == b'\x12\x34\x56', output
            else:
                assert data[:4] == b'\x7fELF', output
        valid = outputs[0].read_bytes()
        invalid = outputs[-1].read_bytes()
        assert invalid == valid[:1] + b'D' + valid[2:]

        # New neighbors change directory timestamps, but must not rebuild
        # outputs whose actual source prerequisites remain unchanged.
        timestamps = [output.stat().st_mtime_ns for output in outputs]
        for kind in ('valid', 'invalid'):
            (destination / 'tests/data' / kind / 'unrelated').write_text('')
        repeated = subprocess.run(command, text=True, capture_output=True, timeout=60)
        assert repeated.returncode == 0, repeated.stdout + repeated.stderr
        assert [output.stat().st_mtime_ns for output in outputs] == timestamps
print('Fixture builds from absent directories, serial and parallel: PASSED')
PY

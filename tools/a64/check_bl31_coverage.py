# Copyright 2026 Maximilian Kallas (maxcka)
# SPDX-License-Identifier: Apache-2.0

"""Require full loader/CLI disassembly coverage of the reference QEMU BL31 ELF."""

import argparse
import hashlib
from pathlib import Path
import re
import subprocess
import tempfile

from survey_instructions import REPO, normalize_assembly, run


ORIGINAL_SHA256 = '9775cd6c3641d932d30819a7f428e8f1ddec34b5452a50b2cf9145deae375484'
STRIPPED_SHA256 = 'bdeb564ea5fa21b1099f1cd4284ec18539d5c686ed05c9a986edba84bb466410'
OBJDUMP_VERSION = '2.44.0.20250616'
TEXT_START = 0x0e090000
TEXT_END = 0x0e09c000
PAD_START = 0x0e097b74
PAD_END = 0x0e098000
WORD_BYTES = 4
CLI_CHUNK_WORDS = 256
EXPECTED_COUNTS = (8583, 3414, 291)  # Instructions, embedded data, linker fill.
REFERENCE_ROW = re.compile(r'^\s*([0-9a-f]+):\s+([0-9a-f]{8})\s+(\S.*)$', re.M)
CLI_ROW = re.compile(r'^0x([0-9a-f]+):\s+([0-9a-f]{8})\s+(\S.*)$', re.M)
LINKER_FILL = re.compile(r'^\s*\*fill\*\s+(0x[0-9a-f]+)\s+(0x[0-9a-f]+)', re.M)


def checked_digest(path, expected):
    """Require the reviewed ELF before treating its layout as the control."""
    observed = hashlib.sha256(path.read_bytes()).hexdigest()
    if observed != expected:
        raise ValueError(f'{path} changed (SHA-256 {observed}, expected {expected})')


def padding_words(linker_map):
    """Require the map's sole .text fill range and return its word addresses."""
    regions = []
    for match in LINKER_FILL.finditer(linker_map):
        start, size = (int(value, 16) for value in match.groups())
        if start < TEXT_END and start + size > TEXT_START:
            regions.append((start, start + size))
    if regions != [(PAD_START, PAD_END)]:
        raise ValueError(f'unexpected .text fill ranges in linker map: {regions}')
    return range(PAD_START, PAD_END, WORD_BYTES)


def read_rows(listing, pattern):
    """Parse ordered address, raw-word, and instruction text tuples."""
    return [(int(address, 16), int(word, 16), assembly)
            for address, word, assembly in pattern.findall(listing)]


def check_words(reference, actual, padding):
    """Compare complete ordered rows, including bytes of skipped data and fill.

    Only objdump's .word rows and independently mapped zero fill are skipped.
    Other directives cannot certify a decoded instruction. Return the three
    occurrence counts after all addresses, raw words, and code operands match.
    """
    if len(actual) != len(reference):
        raise ValueError(f'expected {len(reference)} CLI words, got {len(actual)}')

    instructions = data = fill = 0
    for (address, word, expected), (cli_address, cli_word, assembly) in zip(reference, actual):
        if (address, word) != (cli_address, cli_word):
            raise ValueError(f'expected {address:#x}: {word:08x}, got {cli_address:#x}: {cli_word:08x}')
        if address in padding:
            if word != 0:
                raise ValueError(f'nonzero word in linker fill at {address:#x}')
            fill += 1
            continue
        if expected.split()[0] == '.word':
            data += 1
            continue
        if expected.startswith('.') or normalize_assembly(assembly) != normalize_assembly(expected):
            raise ValueError(f'{address:#x}: {word:08x}\nobjdump: {expected}\nBriareos: {assembly}')
        instructions += 1
    return instructions, data, fill


def scan_cli(image):
    """Use the production CLI at numeric VAs and also check CFG entry discovery."""
    escaped_path = str(image).replace('\\', '\\\\').replace('"', '\\"')
    commands = [f'load "{escaped_path}"']
    bytes_per_chunk = CLI_CHUNK_WORDS * WORD_BYTES
    for address in range(TEXT_START, TEXT_END, bytes_per_chunk):
        count = min(CLI_CHUNK_WORDS, (TEXT_END - address) // WORD_BYTES)
        commands.append(f'disassemble {address:#x} {count}')
    commands.append(f'cfg {TEXT_START:#x}')
    result = subprocess.run([REPO / 'briareos', '--log-level', 'error'],
                            input='\n'.join(commands) + '\n', text=True,
                            capture_output=True, timeout=30)
    if result.returncode or result.stderr:
        raise ValueError(f'Briareos failed (status {result.returncode}): {result.stderr.strip()}')
    code, marker, cfg = result.stdout.partition('CFG at ')
    if not marker or not cfg.startswith(f'{TEXT_START:#x}:'):
        raise ValueError('missing BL31 entry CFG')
    return read_rows(code, CLI_ROW), marker + cfg


def check_cfg(cfg):
    """Check the old entry barrier, the exception return, and CFG decode status."""
    if (not re.search(r'^  0xe090014: +d51ec000  msr vbar_el3, x0$', cfg, re.M) or
            'exception return -> ELR_ELx (unresolved)' not in cfg or 'stops path:' in cfg):
        raise ValueError(f'unexpected BL31 entry CFG:\n{cfg}')


def main():
    """Run acceptance on the pinned original ELF and a fresh stripped copy."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('original', type=Path, help='original build/qemu/debug/bl31/bl31.elf')
    parser.add_argument('--objdump', required=True, help='Arm GNU 14.3.Rel1 aarch64-none-elf-objdump')
    parser.add_argument('--objcopy', default='aarch64-linux-gnu-objcopy', help='GNU objcopy (reviewed with 2.40)')
    args = parser.parse_args()

    try:
        checked_digest(args.original, ORIGINAL_SHA256)
        padding = padding_words(args.original.with_suffix('.map').read_text())
        version = run([args.objdump, '--version']).splitlines()[0]
        if not version.endswith(f' {OBJDUMP_VERSION}'):
            raise ValueError(f'expected Arm GNU objdump {OBJDUMP_VERSION}, got {version}')
        reference = read_rows(run([args.objdump, '-d', '-z', '-M', 'no-aliases', '-j', '.text',
                                   args.original]), REFERENCE_ROW)
        if [address for address, _, _ in reference] != list(range(TEXT_START, TEXT_END, WORD_BYTES)):
            raise ValueError('objdump did not report the complete ordered .text range')

        with tempfile.TemporaryDirectory(prefix='briareos-bl31-coverage-') as directory:
            stripped = Path(directory) / 'bl31.stripped.elf'
            run([args.objcopy, '--strip-all', args.original, stripped])
            checked_digest(stripped, STRIPPED_SHA256)
            actual, cfg = scan_cli(stripped)
        counts = check_words(reference, actual, padding)
        if counts != EXPECTED_COUNTS:
            raise ValueError(f'expected code/data/fill counts {EXPECTED_COUNTS}, got {counts}')
        check_cfg(cfg)
    except (OSError, ValueError, RuntimeError, subprocess.TimeoutExpired) as error:
        parser.exit(1, f'BL31 coverage: {error}\n')

    print(f'BL31 coverage: {counts[0]:,}/{EXPECTED_COUNTS[0]:,} instructions match objdump')
    print(f'{len(reference):,} raw words match, including {counts[1]:,} data and {counts[2]:,} fill words')
    print(cfg.splitlines()[0])
    return 0


if __name__ == '__main__':
    raise SystemExit(main())

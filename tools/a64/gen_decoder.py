#!/usr/bin/env python3
# Copyright 2026 Maximilian Kallas (maxcka)
# SPDX-License-Identifier: Apache-2.0

"""Command-line entry point for the A64 decoder-table generator.

Generate C from validated input, check that committed output is current, or
validate the input alone. schema.py owns validation; emitter.py renders all
files in memory before this command checks or writes the output tree.
"""

import argparse
from pathlib import Path
import sys

from schema import load_database
from emitter import BANNER, render


def update_outputs(outputs, directory, check):
    """Check or write only the generator's named outputs under directory.

    Check mode never creates directories or modifies files. Before generation,
    refuse to overwrite unmarked files or leave obsolete family tables behind.
    Obsolete tables require explicit removal, so a rename cannot silently leave
    duplicate definitions in a build that discovers generated source files.
    """
    expected = {directory / name: text.encode('utf-8') for name, text in outputs.items()}
    family_dir = directory / 'src/a64/generated'
    obsolete = sorted(path for path in family_dir.glob('a64_tables*.c')
                      if path not in expected)
    if obsolete:
        raise ValueError('obsolete output files; remove explicitly before regenerating: ' +
                         ', '.join(str(path) for path in obsolete))

    changed = []
    for path, content in expected.items():
        previous = path.read_bytes() if path.exists() else None
        if previous != content:
            changed.append(path)
        if not check and previous is not None and not previous.startswith(BANNER.encode()):
            raise ValueError(f'refusing to overwrite unmarked file: {path}')
    if check:
        if changed:
            raise ValueError('generated output missing or out of date: ' +
                             ', '.join(str(path) for path in changed))
        return

    # Avoid touching unchanged files, so repeated generation does not force a
    # C rebuild. Validation and rendering have already succeeded for all files.
    for path in changed:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(expected[path])


def main():
    """Provide a working-directory-independent validation command."""
    parser = argparse.ArgumentParser(description=__doc__)
    repository = Path(__file__).resolve().parents[2]
    # __file__ names this script, regardless of the shell's current directory.
    # parents[2] walks from tools/a64/gen_decoder.py to the repository root.
    parser.add_argument('--input', type=Path,
                        default=repository / 'isa/a64/encodings.json',
                        help='JSON input (default: repository isa/a64/encodings.json)')
    parser.add_argument('--output-dir', type=Path, default=repository,
                        help='output tree root (default: repository root)')
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument('--validate-only', action='store_true',
                       help='validate input without generating files')
    modes.add_argument('--check', action='store_true',
                       help='fail if generated files are missing or differ; write nothing')
    args = parser.parse_args()
    try:
        # Validate and render everything before updating any output file.
        document = load_database(args.input)
        if not args.validate_only:
            outputs = render(document)
            update_outputs(outputs, args.output_dir, args.check)
    except (OSError, ValueError, RecursionError) as error:
        # JSON syntax, schema, Unicode, and filesystem errors are user-facing
        # diagnostics. Do not hide unrelated programming errors here.
        print(f'{args.input}: {error}', file=sys.stderr)
        return 1
    # Status 0 means metadata validation succeeded, not that the architecture
    # or example assembly has been independently verified against Arm/objdump.
    if args.validate_only:
        print(f"A64 schema v{document['schema_version']}: validated "
              f"{len(document['encodings'])} encodings, {len(document['roots'])} roots")
    else:
        action = 'checked' if args.check else 'generated'
        print(f'A64: {action} {len(outputs)} files in {args.output_dir}')
    return 0


if __name__ == '__main__':
    sys.exit(main())

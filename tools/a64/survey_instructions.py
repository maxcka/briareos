# Copyright 2026 Maximilian Kallas (maxcka)
# SPDX-License-Identifier: Apache-2.0

"""Build and inventory a compiled AArch64 workload at -O0 through -O3.

The default profile allows baseline Armv8-A floating-point and Advanced SIMD.
The integer profile omits the explicit FP kernel and uses -mgeneral-regs-only.
Analyze linked application function extents from nm, excluding runtime/library
functions and alignment padding. Objdump is the independent assembly control;
the host adapter calls the actual production decoder and formatter for every
instruction. Exploratory mode reports missing support. Strict acceptance requires
complete default and integer coverage with the reviewed toolchain; incorrect
decoding always fails. Stable assembled controls supplement compiler selection.
"""

import argparse
from collections import Counter, defaultdict
from dataclasses import asdict, dataclass
import json
from pathlib import Path
import re
import shlex
import subprocess


REPO = Path(__file__).resolve().parents[2]
WORKLOAD = REPO / 'examples/instruction_survey/workload.c'
CONTROLS = REPO / 'examples/instruction_survey/controls.S'
# Adopting another toolchain requires reviewing its instruction selection and
# updating this baseline, its tests, and the recorded acceptance results.
REVIEWED_TOOLS = {'aarch64-linux-gnu-gcc': '12.2.0',
                  'aarch64-linux-gnu-objdump': '2.40',
                  'aarch64-linux-gnu-nm': '2.40'}
COMMON_FLAGS = ['-std=c11', '-Wall', '-Wextra', '-Werror', '-g3',
                '-march=armv8-a', '-fno-pie', '-no-pie']
PROFILES = {'default': [], 'integer': ['-DSURVEY_INTEGER_ONLY', '-mgeneral-regs-only']}
REQUIRED_PROFILES = ('default', 'integer')
NUMBER = r'-?(?:0x[0-9a-f]+|[0-9]+)'


@dataclass
class Instruction:
    """One objdump word inside a sized application function, at a byte address."""

    function: str
    address: int
    word: int
    assembly: str
    supported: bool = False
    decoded: str = ''


def run(command, **kwargs):
    """Run an argument vector; propagate failures with captured tool diagnostics."""
    result = subprocess.run(command, text=True, capture_output=True, **kwargs)
    if result.returncode:
        raise RuntimeError(f'{shlex.join(map(str, command))}\n{result.stdout}{result.stderr}')
    return result.stdout


def normalize_assembly(assembly):
    """Normalize spelling, preserving operand values, modifiers, and order.

    Remove GNU symbol annotations/comments, canonicalize numeric bases, and fold
    only ADD/SUB's immediate LSL #12 into its byte-independent numeric immediate.
    Never fold register shifts. Canonicalize only the exact HINT #0/NOP spelling;
    objdump's no-aliases mode spells this architectural NOP as hint #0x0.
    """
    text = re.sub(r'\s*<[^>]*>', '', assembly.split('//', 1)[0]).lower()
    text = re.sub(r'\s*,\s*', ', ', ' '.join(text.split()))
    shifted = re.fullmatch(
        rf'((?:add|adds|sub|subs) [^,]+, [^,]+, )#({NUMBER}), lsl #({NUMBER})', text)
    if shifted and int(shifted[3], 0) == 12:
        text = shifted[1] + '#' + hex(int(shifted[2], 0) << 12)
    text = re.sub(rf'#({NUMBER})', lambda match: '#' + hex(int(match[1], 0)), text)
    # Byte S records optional #0 spelling, not a different effective shift.
    # Keep extensions and all nonzero shifts significant for the oracle.
    if re.match(r'^(?:ldrb|strb) ', text):
        text = re.sub(r', lsl #0x0\]$', ']', text)
        text = re.sub(r'(, (?:uxtw|sxtw|sxtx)) #0x0\]$', r'\1]', text)
    if text == 'hint #0x0':
        return 'nop'
    target = re.fullmatch(
        r'(b(?:\.[a-z]+)?|bl|cbz [^,]+,|cbnz [^,]+,|tb[n]?z [^,]+, #[^,]+,|adrp? [^,]+,) (?:0x)?([0-9a-f]+)', text)
    if target:
        text = target[1] + ' ' + hex(int(target[2], 16))
    return text


def instruction_form(assembly):
    """Group observed operand shapes for reporting, never for correctness checks.

    Keep register width/vector arrangement, extension/shift names, and memory
    punctuation. Replace register numbers and literals. These are descriptive
    shapes, not architectural encoding IDs: consult the retained word/assembly
    samples before deciding which descriptor or validation rules to implement.
    """
    text = normalize_assembly(assembly)
    text = re.sub(r'\b([wx])(?:[0-9]+|zr)\b', r'\1N', text)
    text = re.sub(r'\b([vqdshb])[0-9]+\b', r'\1N', text)
    text = re.sub(r'#-?0x[0-9a-f]+', '#imm', text)
    text = re.sub(r'(?<![\w#])0x[0-9a-f]+\b', '<target>', text)
    return text


def application_functions(nm_output):
    """Read sized .text application symbols, including optimizer-created clones.

    GNU nm -S gives virtual address and size in hexadecimal bytes. Reject absent
    or misaligned sizes; they would make instruction coverage silently partial.
    main and survey_* are the explicit boundary excluding CRT/PLT/libc functions.
    """
    functions = []
    for line in nm_output.splitlines():
        fields = line.split()
        if len(fields) == 3:
            # nm omits the size column for a zero/absent st_size. A selected
            # text symbol must not silently disappear from the inventory.
            _, kind, name = fields
            if kind in ('t', 'T') and (name == 'main' or name.startswith('survey_')):
                raise ValueError(f'invalid A64 function extent (missing size): {line}')
        if len(fields) != 4:
            continue
        address, size, kind, name = fields
        if kind not in ('t', 'T') or not (name == 'main' or name.startswith('survey_')):
            continue
        start, length = int(address, 16), int(size, 16)
        if start % 4 or length == 0 or length % 4:
            raise ValueError(f'invalid A64 function extent: {line}')
        functions.append((start, start + length, name))
    if not functions:
        raise ValueError('no sized application functions found')
    return sorted(functions)


def read_instructions(disassembly, functions):
    """Require one objdump instruction per four bytes of each function extent.

    Padding outside st_size is excluded. Data directives, missing/duplicate
    records, or overlapping application extents fail instead of lowering counts.
    """
    records = {}
    for line in disassembly.splitlines():
        match = re.match(r'^\s*([0-9a-f]+):\s+([0-9a-f]{8})\s+(\S.*)$', line)
        if match:
            address = int(match[1], 16)
            if address in records:
                raise ValueError(f'duplicate objdump address {address:#x}')
            records[address] = (int(match[2], 16), match[3].strip())
    instructions = []
    previous_end = 0
    for start, end, name in functions:
        if start < previous_end:
            raise ValueError(f'overlapping application function: {name}')
        previous_end = end
        for address in range(start, end, 4):
            if address not in records:
                raise ValueError(f'missing objdump word in {name} at {address:#x}')
            word, assembly = records[address]
            if assembly.startswith('.'):
                raise ValueError(f'data/unknown directive in {name}: {assembly}')
            instructions.append(Instruction(name, address, word, assembly))
    return instructions


def check_decoding(instructions, output, require_supported=False):
    """Attach production results and fail any successful assembly disagreement.

    require_supported rejects ERR_UNSUPP as well as wrong text, invalid status,
    and missing/extra results. Exploratory mode alone permits coverage gaps.
    The C adapter rejects recognized-invalid/internal/format errors. Results
    modify caller-owned instruction records; a failed check can leave partial
    results, so they must not be published as acceptance. Rechecking clears old
    support/text values before interpreting each result.
    """
    if not instructions:
        raise ValueError('empty instruction inventory')
    lines = output.splitlines()
    if len(lines) != len(instructions):
        raise ValueError('decoder result count differs from instruction count')
    for instruction, line in zip(instructions, lines):
        instruction.supported = False
        instruction.decoded = ''
        if line == 'unsupported':
            if require_supported:
                raise ValueError(f'unsupported instruction in {instruction.function} '
                                 f'at {instruction.address:#x}: {instruction.word:08x} '
                                 f'{instruction.assembly}')
            continue
        if not line.startswith('ok\t'):
            raise ValueError(f'invalid decoder result: {line}')
        instruction.decoded = line.split('\t', 1)[1]
        if normalize_assembly(instruction.decoded) != normalize_assembly(instruction.assembly):
            raise ValueError(
                f'{instruction.function} at {instruction.address:#x}, {instruction.word:08x}:\n'
                f'objdump: {instruction.assembly}\ndecoder: {instruction.decoded}')
        instruction.supported = True


def check_reviewed_toolchain(versions):
    """Require reviewed cross-tool versions for strict initial acceptance.

    versions contains first --version lines, including distribution details.
    Compare the upstream trailing version; retain the complete lines in output.
    Exploratory surveys remain usable with unreviewed toolchains. Raise instead
    of certifying a different compiler's instruction selection automatically.
    """
    for tool, expected in REVIEWED_TOOLS.items():
        version = re.search(r'(\d+\.\d+(?:\.\d+)?)$', versions.get(tool, ''))
        if version is None or version[1] != expected:
            raise ValueError(f'unreviewed toolchain: {tool} requires {expected}; '
                             f'got {versions.get(tool, "missing")!r}; '
                             'review instruction selection before updating the acceptance baseline')


def check_profile_coverage(runs, profile):
    """Require one nonempty, independently checked run at each -O level.

    Runs come from read_instructions/check_decoding, which enforce function
    extents and text agreement. Check text again so stale supported flags or
    mutated records cannot certify wrong precision, arrangement, or operands.
    The profile is an explicit boundary; another profile cannot substitute.
    """
    selected = [result for result in runs if result['profile'] == profile]
    levels = Counter(result['optimization'] for result in selected)
    if levels != Counter({level: 1 for level in range(4)}):
        raise ValueError(f'{profile} acceptance requires exactly one build at each of O0, O1, O2, O3')
    for result in selected:
        if not result['instructions']:
            raise ValueError(f'empty {profile}-O{result["optimization"]} inventory')
        for row in result['instructions']:
            if not row.supported or not row.decoded or (
                    normalize_assembly(row.decoded) != normalize_assembly(row.assembly)):
                raise ValueError(f'incomplete {profile}-O{result["optimization"]} coverage: '
                                 f'{row.function} at {row.address:#x}')


def check_integer_coverage(runs):
    """Retain the integer O0–O3 milestone as a separate regression control."""
    check_profile_coverage(runs, 'integer')


def check_full_coverage(runs):
    """Require exactly eight complete default/integer builds before acceptance.

    Missing/duplicate optimizations, an omitted or unknown profile, empty runs,
    unsupported words, and text mismatches all fail. Compiler-selected totals
    are deliberately not pinned: read_instructions checks whole symbol extents.
    """
    if {result['profile'] for result in runs} != set(REQUIRED_PROFILES):
        raise ValueError('full acceptance requires exactly the default and integer profiles')
    for profile in REQUIRED_PROFILES:
        check_profile_coverage(runs, profile)


def inspect_elf(elf, objdump, nm, adapter, listing, require_supported=False):
    """Check every sized application word of a linked ELF with independent tools.

    Write objdump's original listing to the caller's path. Feed linked virtual
    addresses/raw words to the native production adapter, preserving per-word
    diagnostics. Return function extents and checked instruction records; raise
    on missing records, tool/adapter errors, or strict-mode gaps. No A64 code
    is executed and no JSON encoding metadata determines expected assembly.
    """
    functions = application_functions(run([nm, '-S', '--defined-only', str(elf)]))
    disassembly = run([objdump, '-d', '-j', '.text', '-M', 'no-aliases', str(elf)])
    listing.write_text(disassembly)
    instructions = read_instructions(disassembly, functions)
    pairs = ''.join(f'{row.address:x} {row.word:08x}\n' for row in instructions)
    check_decoding(instructions, run([str(adapter)], input=pairs), require_supported)
    return functions, instructions


def render_report(runs, versions, controls, strict_profiles=()):
    """Summarize static instruction occurrences and missing mnemonic examples."""
    lines = ['# Compiled Instruction Survey', '',
             'Generated by `make survey-instructions`. This is a compiler-specific',
             'snapshot of application functions, not a claim of whole-program coverage.',
             'Counts are static instruction occurrences, not execution frequencies.', '',
             '## Tools and Profiles', '']
    lines.extend(f'- {name}: `{version}`' for name, version in versions.items())
    lines += ['', 'Common flags: `' + shlex.join(COMMON_FLAGS) + '`.',
              '`default`: ordinary baseline Armv8-A code including an explicit FP kernel.',
              '`integer`: omits that kernel and adds `' + shlex.join(PROFILES['integer']) + '`.',
              'The default profile permits auto-vectorization. Neither profile uses LTO,',
              'architecture extensions beyond Armv8-A, or fast-math.', '',
              '## Acceptance and Stable Controls', '',
              ('Strict ' + ' and '.join(strict_profiles) +
               ' acceptance: **PASSED** with reviewed GCC 12.2.0/binutils 2.40.'
               if strict_profiles else 'Exploratory mode: strict acceptance was not requested.'),
              f'Stable assembled controls: {len(controls)} words, all decoded and matched to objdump.',
              'Control words supplement the workload and are excluded from its counts below.', '',
              '## Current Decoder Coverage', '',
              '| Profile | Optimization | Functions | Words | Decoded | Missing | Coverage |',
              '| --- | --- | ---: | ---: | ---: | ---: | ---: |']
    by_mnemonic = defaultdict(Counter)
    samples = {}
    forms = defaultdict(set)
    for result in runs:
        instructions = result['instructions']
        total = len(instructions)
        supported = sum(row.supported for row in instructions)
        lines.append(f"| {result['profile']} | -O{result['optimization']} | "
                     f"{len({row.function for row in instructions})} | {total} | {supported} | "
                     f'{total - supported} | {supported / total:.1%} |')
        for row in instructions:
            mnemonic = row.assembly.split()[0]
            by_mnemonic[mnemonic]['decoded' if row.supported else 'missing'] += 1
            if not row.supported:
                by_mnemonic[mnemonic][result['profile']] += 1
                forms[mnemonic].add(instruction_form(row.assembly))
                samples.setdefault(mnemonic, (result, row))
    lines += ['', '## Missing Instructions Across Both Profiles', '',
              'A mnemonic can have both supported and unsupported forms. Counts include',
              'all four optimization levels per profile; they do not rank runtime cost.',
              'Every occurrence and observed operand shape is retained in `inventory.json`.', '',
              '| Mnemonic | Integer missing | Default missing | Missing shapes | Example | Location |',
              '| --- | ---: | ---: | ---: | --- | --- |']
    for mnemonic in sorted(samples, key=lambda key: (-by_mnemonic[key]['missing'], key)):
        result, row = samples[mnemonic]
        count = by_mnemonic[mnemonic]
        assembly = row.assembly.split('//', 1)[0].strip()
        lines.append(f"| {mnemonic} | {count['integer']} | {count['default']} | {len(forms[mnemonic])} | "
                     f"`{assembly}` | {result['profile']} -O{result['optimization']} "
                     f'`{row.function}` + `0x{row.address - result["starts"][row.function]:x}` |')
    lines += ['', '`hint #0x0` is the NOP encoding under objdump\'s no-aliases policy.',
              'A mnemonic may have both integer and FP/SIMD forms. Its name alone',
              'does not identify a supported encoding or operand shape.',
              'Per-word shapes, assembly, and raw words distinguish these cases.', '',
              '## Full Mnemonic Inventory', '',
              '| Base mnemonic | Decoded occurrences | Missing occurrences |',
              '| --- | ---: | ---: |']
    for mnemonic, count in sorted(by_mnemonic.items()):
        lines.append(f"| {mnemonic} | {count['decoded']} | {count['missing']} |")
    lines += ['', '## Boundaries', '',
              '- Includes only `main` and `survey_*` text symbols, inside each symbol size.',
              '- Excludes CRT, PLT, libc, external call bodies, and inter-function padding.',
              '- Includes compiler clones, calls to external functions, and in-function NOPs.',
              '- Successful decoding is compared to objdump after narrow spelling normalization.',
              '- Missing support is measured through the production decoder, not JSON masks.',
              '- Output varies by compiler/binutils version. Rebuild before release decisions.',
              '- No AArch64 execution, dynamic frequencies, or runtime semantics are established.',
              '- Atomics, TLS, syscalls, C++, crypto, and other workloads need separate surveys.', '']
    return '\n'.join(lines)


def main(argv=None):
    """Build/report eight profile/optimization pairs and strict stable controls.

    Full acceptance requires the reviewed tools and every default/integer word
    at all four optimizations. The legacy integer-only switch retains its
    narrower milestone. Controls always require full support. Remove summaries
    before building so a failed invocation cannot leave an earlier pass report.
    Native host tools and all exact build commands are recorded for review.
    """
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, default=REPO / 'examples/instruction_survey/build')
    strict = parser.add_mutually_exclusive_group()
    strict.add_argument('--require-coverage', action='store_true',
                        help='require reviewed tools and zero gaps at default and integer O0–O3')
    strict.add_argument('--require-integer-coverage', action='store_true',
                        help='require reviewed GCC 12.2.0/binutils 2.40 and zero gaps at integer O0–O3')
    args = parser.parse_args(argv)
    required_profiles = list(REQUIRED_PROFILES) if args.require_coverage else (
        ['integer'] if args.require_integer_coverage else [])
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    for name in ('inventory.json', 'report.md'):
        (output / name).unlink(missing_ok=True)
    cc = 'aarch64-linux-gnu-gcc'
    objdump = 'aarch64-linux-gnu-objdump'
    nm = 'aarch64-linux-gnu-nm'
    versions = {tool: run([tool, '--version']).splitlines()[0]
                for tool in (cc, objdump, nm, 'gcc')}
    if required_profiles:
        check_reviewed_toolchain(versions)
    adapter = output / 'survey_decode'
    adapter_command = ['gcc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-g3',
                       '-I', str(REPO / 'include'), str(REPO / 'tools/a64/survey_decode.c'),
                       '-L', str(REPO / 'lib'), '-la64', '-lbase', '-o', str(adapter)]
    run(adapter_command)
    controls_elf = output / 'controls.elf'
    controls_command = [cc, '-g3', '-march=armv8-a', '-nostdlib', '-static', '-no-pie',
                        '-Wl,-Ttext=0x10000', '-Wl,-e,survey_controls',
                        str(CONTROLS), '-o', str(controls_elf)]
    run(controls_command)
    control_functions, controls = inspect_elf(
        controls_elf, objdump, nm, adapter, output / 'controls.objdump', require_supported=True)
    results = []
    inventory = {
        'tools': versions, 'adapter_command': adapter_command,
        'acceptance': {'required': bool(required_profiles), 'profiles': required_profiles,
                       'status': 'passed' if required_profiles else 'not_requested',
                       'reviewed_tools': REVIEWED_TOOLS},
        'controls': {'elf': controls_elf.name, 'command': controls_command,
                     'functions': [{'name': name, 'address': start, 'size': end - start}
                                   for start, end, name in control_functions],
                     'instructions': [dict(asdict(row), form=instruction_form(row.assembly))
                                      for row in controls]},
        'runs': []}
    for profile, extra in PROFILES.items():
        for optimization in range(4):
            stem = f'{profile}-O{optimization}'
            elf = output / f'{stem}.elf'
            command = [cc, *COMMON_FLAGS, *extra, f'-O{optimization}', str(WORKLOAD), '-o', str(elf)]
            run(command)
            functions, instructions = inspect_elf(
                elf, objdump, nm, adapter, output / f'{stem}.objdump',
                require_supported=profile in required_profiles)
            starts = {name: start for start, _, name in functions}
            results.append({'profile': profile, 'optimization': optimization,
                            'instructions': instructions, 'starts': starts})
            inventory['runs'].append({
                'profile': profile, 'optimization': optimization, 'command': command,
                'functions': [{'name': name, 'address': start, 'size': end - start}
                              for start, end, name in functions],
                'instructions': [dict(asdict(row), form=instruction_form(row.assembly))
                                 for row in instructions]})
            supported = sum(row.supported for row in instructions)
            print(f'{stem}: {supported}/{len(instructions)} decoded ({supported / len(instructions):.1%})')
    if args.require_coverage:
        check_full_coverage(results)
    elif args.require_integer_coverage:
        check_integer_coverage(results)
    (output / 'inventory.json').write_text(json.dumps(inventory, indent=2) + '\n')
    (output / 'report.md').write_text(render_report(results, versions, controls,
                                                   strict_profiles=required_profiles))
    if args.require_coverage:
        print('Default and integer coverage gate: PASSED (both profiles, O0–O3; reviewed toolchain)')
    elif args.require_integer_coverage:
        print('Integer coverage gate: PASSED (O0, O1, O2, O3; reviewed toolchain)')
    print(f'Stable controls: {len(controls)}/{len(controls)} decoded and matched')
    print(f'Report: {output / "report.md"}')
    print(f'All words, forms, locations, and build commands: {output / "inventory.json"}')


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError, RuntimeError) as error:
        raise SystemExit(f'A64 instruction survey failed: {error}')

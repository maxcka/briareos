#!/bin/bash
# Check CLI listings and diagrams for an assembled fixture with a shared tail.
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_dir=$(cd -- "$script_dir/../.." && pwd)
python3 -B - "$repo_dir" <<'PY'
from pathlib import Path
import os
import re
import subprocess
import sys

repo = Path(sys.argv[1])
fixtures = repo / 'tests/data/valid'
sample = fixtures / 'cfg_sample.elf'
stripped = fixtures / 'cfg_stripped.elf'
sectionless = fixtures / 'symbols_no_sections.elf'


def run(*commands, locale='C', columns='80'):
    """Run CLI commands without terminal decorations or diagnostic noise."""
    return subprocess.run([repo / 'briareos', '--log-level', 'error'],
                          input='\n'.join(commands) + '\n', encoding='utf-8',
                          env=dict(os.environ, LC_ALL=locale, COLUMNS=columns),
                          capture_output=True, timeout=10)


expected = """CFG at 0x1000: 6 blocks, 9 words
B0 @ 0x1000:
  0x1000: 54000080  b.eq 0x1010
    branch -> B1 (0x1010)
    fallthrough -> B2 (0x1004)
B1 @ 0x1010:
  0x1010: d503201f  nop
  0x1014: d503201f  nop
  0x1018: 17fffffc  b 0x1008
    branch -> B3 (0x1008)
B2 @ 0x1004:
  0x1004: d503201f  nop
    fallthrough -> B3 (0x1008)
B3 @ 0x1008:
  0x1008: d503201f  nop
  0x100c: 14000004  b 0x101c
    branch -> B4 (0x101c)
B4 @ 0x101c:
  0x101c: b5ffff20  cbnz x0, 0x1000
    branch -> B0 (0x1000)
    fallthrough -> B5 (0x1020)
B5 @ 0x1020:
  0x1020: d65f03c0  ret
    return -> x30 (unresolved)
"""
load_sample = f'load "{sample}"'
for command in ['cfg main', 'cfg 0x1000', 'cfg main 9', 'cfg main 0x1000']:
    for locale in ['C', 'C.UTF-8']:
        result = run(load_sample, command, locale=locale)
        assert result.returncode == 0 and result.stderr == '', result
        assert result.stdout == expected, result.stdout

# The fixed-width diagram shows the same entry split, shared tail, loop, and
# unresolved return as the listing. Both incoming arrows land on B3's box.
result = run(load_sample, 'cfg main --graph', locale='C.UTF-8')
assert result.returncode == 0 and result.stderr == '', result
diagram = result.stdout
assert max(map(len, diagram.splitlines())) <= 80, diagram
assert re.findall(r'│ (B\d+ @ 0x[0-9a-f]+)', diagram) == [
    'B0 @ 0x1000', 'B1 @ 0x1010', 'B2 @ 0x1004',
    'B3 @ 0x1008', 'B4 @ 0x101c', 'B5 @ 0x1020'
], diagram
assert re.search(r'B0 @ 0x1000[^\n]*\n[^\n]*b\.eq 0x1010[^\n]*\n'
                 r'[^\n]*T branch -> B1[^\n]*\n[^\n]*F fallthrough -> B2', diagram), diagram
assert re.search(r'B1 @ 0x1010[^\n]*B2 @ 0x1004', diagram), diagram
assert 'branch -> B3' in diagram and 'fallthrough -> B3' in diagram, diagram
assert re.search(r'▼[^\n]*▼\n[^\n]*┌┴[^\n]*┴┐\n[^\n]*B3 @ 0x1008', diagram), diagram
assert diagram.startswith('┌──┐\n│  ▼\n│ ┌┴'), diagram
assert 'T branch -> B0' in diagram and 'F fallthrough -> B5' in diagram, diagram
assert diagram.count('▼') == 7, diagram
assert re.search(r'B5 @ 0x1020[^\n]*\n[^\n]*│ ret +│\n'
                 r'[^\n]*│ return -> x30 \(unresolved\) │\n[^\n]*└─+┘\n\Z', diagram), diagram

for load, command, columns in [
    (load_sample, 'cfg 0x1000 --graph', '19'),
    (load_sample, 'cfg main 9 --graph', '200'),
    (f'load "{stripped}"', 'cfg 0x1000 --graph', '80')
]:
    result = run(load, command, locale='C.UTF-8', columns=columns)
    assert result.returncode == 0 and result.stderr == '', result
    assert result.stdout == diagram, result.stdout

result = run(load_sample, 'cfg main 2 --graph', locale='C.UTF-8')
assert result.returncode == 0 and result.stderr == '', result
assert 'T branch -> B1' in result.stdout
assert 'F fallthrough -> 0x1004 (instruction limit)' in result.stdout
assert 'B2 @' not in result.stdout

result = run(load_sample, 'cfg main --graph', 'cfg main', locale='C')
assert result.returncode == 1 and result.stdout == expected, result
assert 'CFG diagrams require a UTF-8 locale' in result.stderr, result

# The fixture's instructions and address are independently visible in objdump.
reference = subprocess.run(['aarch64-linux-gnu-objdump', '-d', '--disassemble=main', sample],
                           capture_output=True, text=True, check=True, timeout=10).stdout
source_words = re.findall(r'^\s*([0-9a-f]+):\s+([0-9a-f]{8})\s', reference, re.M)
graph_words = re.findall(r'^  0x([0-9a-f]+): ([0-9a-f]{8})  ', expected, re.M)
assert len(source_words) == len(graph_words) == 9
assert {int(a, 16): w for a, w in source_words} == {int(a, 16): w for a, w in graph_words}

result = run(load_sample, 'cfg main+4 2', 'cfg 0x1004 2')
assert result.returncode == 0 and result.stderr == '', result
first, second = result.stdout.split('CFG at ')[1:]
assert first == second and first.startswith('0x1004: 1 block, 2 words\n')
result = run(load_sample, 'cfg main 2')
assert result.returncode == 0 and result.stderr == '', result
assert result.stdout.startswith('CFG at 0x1000: 2 blocks, 2 words\n')
assert 'Discovery stopped at the instruction limit.' in result.stdout
assert 'branch -> B1 (0x1010)' in result.stdout
assert 'fallthrough -> 0x1004 (instruction limit)' in result.stdout
assert 'fallthrough -> 0x1014 (instruction limit)' in result.stdout

result = run(load_sample, 'cfg cfg_calls', 'cfg cfg_barrier')
assert result.returncode == 0 and result.stderr == '', result
calls, barrier = result.stdout.split('CFG at ')[1:]
assert 'call -> 0x1030 (callee not followed)' in calls
assert '@ 0x1030:' not in calls
assert 'call -> x8 (unresolved)' in calls and 'branch -> xzr (unresolved)' in calls
assert 'possible return -> B1 (0x1028)' in calls
assert 'possible return -> B2 (0x102c)' in calls
assert '.inst 0xd4000001 // stops path: unsupported\nB2 @' in barrier
assert 'branch -> 0x101038 (unreadable)' in barrier

# The decoder describes these accesses without executing them. The CFG should
# reach the following instruction after each transfer, then end at RET.
result = run(load_sample, 'cfg cfg_system_access')
assert result.returncode == 0 and result.stderr == '', result
assert result.stdout == """CFG at 0x1040: 1 block, 5 words
B0 @ 0x1040:
  0x1040: d51ec000  msr vbar_el3, x0
  0x1044: d53e1001  mrs x1, sctlr_el3
  0x1048: d50344ff  msr daifclr, #0x4
  0x104c: d50041bf  msr spsel, #0x1
  0x1050: d65f03c0  ret
    return -> x30 (unresolved)
""", result.stdout

# Unaliased SYS output retains the register when supplied by the word.
result = run(load_sample, 'cfg cfg_system_operations')
assert result.returncode == 0 and result.stderr == '', result
assert result.stdout == """CFG at 0x1054: 1 block, 6 words
B0 @ 0x1054:
  0x1054: d5033fdf  isb
  0x1058: d5033b9f  dsb ish
  0x105c: d503205f  hint #0x2
  0x1060: d50e871f  sys #0x6, C8, C7, #0x0
  0x1064: d50b7a20  sys #0x3, C7, C10, #0x1, x0
  0x1068: d65f03c0  ret
    return -> x30 (unresolved)
""", result.stdout

# Linear disassembly sees the following word while CFG discovery ends at ERET.
result = run(load_sample, 'cfg cfg_exception_return')
assert result.returncode == 0 and result.stderr == '', result
assert result.stdout == """CFG at 0x106c: 1 block, 2 words
B0 @ 0x106c:
  0x106c: d503201f  nop
  0x1070: d69f03e0  eret
    exception return -> ELR_ELx (unresolved)
""", result.stdout
result = run(load_sample, 'disassemble cfg_exception_return')
assert result.returncode == 0 and result.stderr == '', result
assert re.findall(r' ([0-9a-f]{8})  (.*)$', result.stdout, re.M) == [
    ('d503201f', 'nop'), ('d69f03e0', 'eret'), ('d65f03c0', 'ret')
], result.stdout

# UDF is decoded and terminates the block with an unresolved exception edge.
result = run(load_sample, 'cfg cfg_undefined')
assert result.returncode == 0 and result.stderr == '', result
assert result.stdout == """CFG at 0x1078: 1 block, 2 words
B0 @ 0x1078:
  0x1078: d503201f  nop
  0x107c: 0000ffff  udf #0xffff
    exception -> vector (unresolved)
""", result.stdout
result = run(load_sample, 'cfg cfg_undefined --graph', locale='C.UTF-8')
assert result.returncode == 0 and result.stderr == '', result
assert 'udf #0xffff' in result.stdout and 'exception -> vector (unresolved)' in result.stdout
assert 'ret' not in result.stdout, result.stdout

# A monitor call decodes through the CLI and transfers to an exception vector.
result = run(load_sample, 'decode cfg_smc', 'cfg cfg_smc')
assert result.returncode == 0 and result.stderr == '', result
assert result.stdout == """smc #0x0
CFG at 0x1084: 1 block, 1 word
B0 @ 0x1084:
  0x1084: d4000003  smc #0x0
    exception -> vector (unresolved)
""", result.stdout

# The compact README example has two distinct return paths.
result = run(load_sample, 'cfg cfg_is_nonzero --graph', locale='C.UTF-8')
assert result.returncode == 0 and result.stderr == '', result
diagram = result.stdout
assert re.findall(r'│ (B\d+ @ 0x[0-9a-f]+)', diagram) == [
    'B0 @ 0x108c', 'B1 @ 0x1098', 'B2 @ 0x1090'
], diagram
assert 'cbz w0, 0x1098' in diagram and 'T branch -> B1' in diagram
assert 'F fallthrough -> B2' in diagram
assert 'movz w0, #0x0' in diagram and 'movz w0, #0x1' in diagram
assert diagram.count('return -> x30 (unresolved)') == 2 and diagram.count('▼') == 2

# A failed replacement preserves the graph's source. Successful replacements
# discard old symbols and may lead to different blocks.
result = run(load_sample, 'cfg main', 'load /does/not/exist/cfg.elf', 'cfg main',
             f'load "{stripped}"', 'cfg main', 'cfg 0x1000')
assert result.returncode == 1 and result.stdout == expected * 3, result
assert result.stderr.count('[ERROR]') == 2 and "symbol 'main' not found" in result.stderr

result = run(load_sample, 'cfg main', f'load "{sectionless}"',
             'cfg 0x10000', 'cfg 0x1000')
assert result.returncode == 1 and 'not mapped' in result.stderr, result
assert result.stdout == expected + """CFG at 0x10000: 1 block, 1 word
B0 @ 0x10000:
  0x10000: d65f03c0  ret
    return -> x30 (unresolved)
"""

assert 'no image is loaded' in run('cfg main').stderr
for command, diagnostic in [('cfg', 'usage:'), ('cfg main 1 extra', 'usage:'),
                            ('cfg --graph', 'usage:'),
                            ('cfg main --graph 1', 'usage:'),
                            ('cfg main 0', 'invalid instruction limit'),
                            ('cfg main -1', 'invalid instruction limit'),
                            ('cfg main 4097', 'invalid instruction limit'),
                            ('cfg main 1word', 'invalid instruction limit'),
                            ('cfg 0x1001', 'aligned entry'),
                            ('cfg 0x40000', 'not mapped')]:
    result = run(load_sample, command, 'loglevel')
    assert result.returncode == 1 and result.stdout == 'log level: error\n', result
    assert diagnostic in result.stderr, result

print('CLI control-flow graph listings, diagrams, bounds, and reload behavior: PASSED')
PY

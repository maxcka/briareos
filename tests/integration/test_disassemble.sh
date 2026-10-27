#!/bin/bash

# Exercise the production command, including exact row content and fetch bounds.
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_dir=$(cd -- "$script_dir/../.." && pwd)
test_dir=$(mktemp -d)
trap 'rm -rf -- "$test_dir"' EXIT
fixture="$repo_dir/tests/data/valid/disassemble_sample.elf"
stripped="$repo_dir/tests/data/valid/disassemble_stripped.elf"

run_cli() {
    cli_status=0
    printf '%s\n' "$@" exit | "$repo_dir/briareos" \
        > "$test_dir/stdout" 2> "$test_dir/stderr" || cli_status=$?
    sed -nE '/^0x[0-9a-f]{16}( <[^>]*>)?: +[0-9a-f]{8}  /p' \
        "$test_dir/stdout" > "$test_dir/rows"
}

assert_rows() {
    if [[ $(wc -l < "$test_dir/rows") -ne $1 ]]; then
        printf 'expected %s disassembly rows\n' "$1" >&2
        cat "$test_dir/stdout" "$test_dir/stderr" >&2
        exit 1
    fi
}

assert_success() {
    test "$cli_status" -eq 0
    if grep -Fq '[ERROR]' "$test_dir/stderr"; then
        cat "$test_dir/stderr" >&2
        exit 1
    fi
}

assert_error() {
    test "$cli_status" -eq 1
    if ! grep -Fq '[ERROR]' "$test_dir/stderr" ||
       ! grep -Fq -- "$1" "$test_dir/stderr"; then
        printf 'expected CLI error containing: %s\n' "$1" >&2
        cat "$test_dir/stderr" >&2
        exit 1
    fi
    assert_rows "${2:-0}"
}

run_cli 'help disassemble'
assert_success
grep -Fxq 'Usage: disassemble <vaddr|symbol> [count]' "$test_dir/stdout"
grep -Fq 'default to 16 instructions' "$test_dir/stdout"
grep -Fq 'Scan 1..256 instructions linearly' "$test_dir/stdout"
run_cli 'disassemble main'
assert_error 'no ELF is loaded'
run_cli "load $fixture" 'disassemble main'
assert_success
assert_rows 16
cp "$test_dir/rows" "$test_dir/default"
grep -Fxq '0x0000000000010000 <main>:      a9bf7bfd  stp x29, x30, [sp, #-0x10]!' "$test_dir/rows"
grep -Fxq '0x000000000001003c <main+0x3c>: d65f03c0  ret' "$test_dir/rows"

# Check every address, word, and supported assembly string against independent
# disassembly of the assembled/linked function. The three .inst annotations
# express this project's coverage/validity policy, not objdump's coverage.
python3 -B - "$repo_dir" "$fixture" "$test_dir/default" <<'PY'
from pathlib import Path
import re
import subprocess
import sys

repo, fixture, rows = map(Path, sys.argv[1:])
sys.path.insert(0, str(repo / 'tests/unit/a64'))
from test_objdump_examples import normalize_assembly

result = subprocess.run(['aarch64-linux-gnu-objdump', '-d', '-M', 'no-aliases',
                         '--disassemble=main', str(fixture)],
                        text=True, capture_output=True, check=True)
expected = re.findall(r'^\s*([0-9a-f]+):\s+([0-9a-f]{8})\s+(.*)$',
                      result.stdout, re.MULTILINE)
actual = re.findall(r'^0x([0-9a-f]{16}) <([^>]*)>: +([0-9a-f]{8})  (.*)$',
                    rows.read_text(), re.MULTILINE)
assert len(expected) == len(actual) == 16
lines = rows.read_text().splitlines()
assert len({re.search(r'[0-9a-f]{8}  ', line).start() for line in lines}) == 1
assert len({re.search(r'[0-9a-f]{8}  ', line).end() for line in lines}) == 1
annotations = {0xd4000001: 'unsupported', 0x52c00000: 'unallocated',
               0xa9400000: 'unpredictable'}
for (address, word, assembly), (pc, label, raw, text) in zip(expected, actual):
    assert int(pc, 16) == int(address, 16)
    assert raw == word
    offset = int(pc, 16) - 0x10000
    assert label == ('main' if offset == 0 else f'main+{offset:#x}')
    if int(word, 16) in annotations:
        assert text == f'.inst 0x{word} // {annotations[int(word, 16)]}'
    else:
        assembly = re.sub(r'<[^>]*>', '', assembly)
        assert normalize_assembly(text) == normalize_assembly(assembly), (text, assembly)
PY

for count in 16 0x10 020; do
    run_cli "load $fixture" "disassemble 0x10000 $count"
    assert_success
    cmp "$test_dir/default" "$test_dir/rows"
done
run_cli "load $fixture" 'disassemble 0x10004 1'
assert_success
assert_rows 1
grep -Fq '<main+0x4>:' "$test_dir/rows"
run_cli "load $fixture" 'disassemble done 1'
assert_success
assert_rows 1
grep -Fq '<main+0x38>:' "$test_dir/rows"
# A return and a symbol boundary do not stop a linear count-based scan.
run_cli "load $fixture" 'disassemble main 17'
assert_success
assert_rows 17
grep -Fxq '0x0000000000010040 <max_run>:   91000400  add x0, x0, #0x1' "$test_dir/rows"
run_cli "load $fixture" 'disassemble max_run 256'
assert_success
assert_rows 256
grep -Fxq '0x000000000001043c <max_run+0x3fc>: 91000400  add x0, x0, #0x1' "$test_dir/rows"

# Real stripped ELF input retains numeric disassembly and loses symbol lookup.
run_cli "load $fixture" "load $stripped" 'disassemble 0x10000'
assert_success
assert_rows 16
sed -E 's/ <[^>]*>//; s/: +/: /' "$test_dir/default" > "$test_dir/unlabelled"
cmp "$test_dir/unlabelled" "$test_dir/rows"
run_cli "load $stripped" 'disassemble main 1'
assert_error "symbol 'main' not found"
run_cli "load $repo_dir/tests/data/valid/symbols_dynamic.elf" 'disassemble main 1'
assert_success
assert_rows 1
grep -Fq '<main>: d65f03c0  ret' "$test_dir/rows"
run_cli "load $repo_dir/tests/data/valid/decode_sample.elf" 'disassemble sample_data 1'
assert_success
assert_rows 1
grep -Fq '<sample_data>:' "$test_dir/rows"

for command in 'disassemble' 'disassemble main 1 extra'; do
    run_cli "load $fixture" "$command"
    assert_error 'usage: disassemble <vaddr|symbol> [count]'
done
for count in 0 -1 257 0x101 08 two 1junk 18446744073709551616; do
    run_cli "load $fixture" "disassemble main $count"
    assert_error 'invalid count'
done
for address in -1 0xno 12junk 18446744073709551616; do
    run_cli "load $fixture" "disassemble $address 1"
    assert_error 'invalid address'
done
for address in missing_symbol Main; do
    run_cli "load $fixture" "disassemble $address 1"
    assert_error "symbol '$address' not found"
done
run_cli "load $fixture" 'disassemble 0x10001 1'
assert_error 'not four-byte aligned'
run_cli "load $fixture" 'disassemble 0xfffffffffffffffc 2'
assert_error 'disassembly virtual-address range overflows'
run_cli "load $fixture" 'disassemble 0xdeadbeec 1'
assert_error 'is not mapped'
run_cli "load $repo_dir/tests/data/valid/symbols_both.elf" 'disassemble puts 1'
assert_error "symbol 'puts' is undefined"
run_cli "load $repo_dir/tests/data/valid/symbols_unaligned.elf" 'disassemble main 1'
assert_error 'not four-byte aligned'
run_cli "load $repo_dir/tests/data/valid/symbols_tls.elf" 'disassemble main 1'
assert_error 'has no ordinary image address'

boundary_dir="$repo_dir/tests/data/valid"
run_cli "load $boundary_dir/disassemble_adjacent.elf" 'disassemble 0x2000 2'
assert_success
assert_rows 2
grep -Fxq '0x0000000000002000: 91000400  add x0, x0, #0x1' "$test_dir/rows"
grep -Fxq '0x0000000000002004: d65f03c0  ret' "$test_dir/rows"
run_cli "load $boundary_dir/disassemble_split.elf" 'disassemble 0x2000 1'
assert_error 'read exceeds segment bounds'
run_cli "load $boundary_dir/disassemble_gap.elf" 'disassemble 0x2000 2'
assert_error 'address 0x2004 is not mapped' 1
run_cli "load $boundary_dir/disassemble_partial.elf" 'disassemble 0x2000 2'
assert_error 'read exceeds segment bounds' 1
run_cli "load $boundary_dir/disassemble_bss.elf" 'disassemble 0x2000 2'
assert_success
assert_rows 2
grep -Fxq '0x0000000000002004: 00000000  .inst 0x00000000 // unsupported' "$test_dir/rows"
run_cli "load $boundary_dir/disassemble_high.elf" 'disassemble 0xfffffffffffffff8 2'
assert_error 'read exceeds segment bounds' 1
grep -Fxq '0xfffffffffffffff8: d65f03c0  ret' "$test_dir/rows"
run_cli "load $boundary_dir/disassemble_high.elf" 'disassemble 0xfffffffffffffff8 3'
assert_error 'disassembly virtual-address range overflows'
# decode now shares precisely the same aligned, single-segment fetch policy.
run_cli "load $boundary_dir/disassemble_split.elf" 'decode 0x2000'
assert_error 'read exceeds segment bounds'
run_cli "load $fixture" 'disassemble main 0' 'disassemble main 1'
assert_error 'invalid count' 1

printf '%s\n' 'CLI disassembly integration test: PASSED'

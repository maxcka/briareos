#!/bin/bash

# Exercise the production CLI's symbol -> address -> read/decode path. readelf
# provides independent symbol values; objdump provides the first instruction's
# bytes. The existing test_briareos.sh checks every fixture instruction's text
# against objdump, while this script compares numeric and symbolic commands.
set -euo pipefail

script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_dir=$(cd -- "$script_dir/../.." && pwd)
test_dir=$(mktemp -d)
trap 'rm -rf -- "$test_dir"' EXIT
fixture="$repo_dir/tests/data/valid/decode_sample.elf"
symbol_listing=$(aarch64-linux-gnu-readelf --wide --symbols "$fixture")

# Separate diagnostics from command output so the banner/debug logging cannot
# make two failed commands look like equal successful reads or decodes.
run_cli() {
    cli_status=0
    printf '%s\n' "$@" exit | "$repo_dir/briareos" \
        > "$test_dir/stdout" 2> "$test_dir/stderr" || cli_status=$?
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
    local message=$1
    if ! grep -Fq '[ERROR]' "$test_dir/stderr" ||
       ! grep -Fq -- "$message" "$test_dir/stderr"; then
        printf 'expected CLI error: %s\n' "$message" >&2
        cat "$test_dir/stderr" >&2
        exit 1
    fi
    # Rejected inputs must not produce bytes or assembly as a side effect.
    if grep -Eq '^(Read |add |ldr |str |b |bl |b\.)' "$test_dir/stdout"; then
        cat "$test_dir/stdout" >&2
        exit 1
    fi
}

address_of() {
    local address
    address=$(awk -v name="$1" '$8 == name && $7 != "UND" {print "0x" $2; exit}' \
        <<< "$symbol_listing")
    test -n "$address"
    printf '%s\n' "$address"
}

read_bytes() {
    # Extract only hexadecimal byte columns, excluding addresses and ASCII.
    awk '/^0x[[:xdigit:]]+: / {for (i=2; i<=17; i++)
        if ($i ~ /^[[:xdigit:]][[:xdigit:]]$/) printf "%s ", $i}' "$test_dir/stdout"
}

assembly() {
    sed -nE '/^(add|adds|sub|subs|b|bl|ldr|str)(\.| )/p' "$test_dir/stdout"
}

# Listing provides names that can be used directly, including functions,
# assembly labels, data, and BSS. Check addresses independently with readelf.
run_cli 'help symbols'
assert_success
grep -q '^symbols - ' "$test_dir/stdout"
run_cli 'symbols'
assert_error 'no image is loaded'
run_cli "load $fixture" 'symbols extra'
assert_error 'usage: symbols'
run_cli "load $fixture" 'symbols'
assert_success
awk '/^0x[[:xdigit:]]+ /' "$test_dir/stdout" > "$test_dir/symbols"
for symbol in main _start branch_target call_target conditional_target sample_data sample_bss; do
    printf -v expected_address '0x%016x' "$(address_of "$symbol")"
    test "$(awk -v name="$symbol" '$4 == name {print $1}' "$test_dir/symbols")" = "$expected_address"
done
awk '$2 == "function" && $4 == "main" {found=1} END {exit !found}' "$test_dir/symbols"
awk '$2 == "label" && $4 == "branch_target" {found=1} END {exit !found}' "$test_dir/symbols"
awk '$2 == "object" && $3 == 4 && $4 == "sample_data" {found=1} END {exit !found}' "$test_dir/symbols"
awk '$2 == "object" && $3 == 256 && $4 == "sample_bss" {found=1} END {exit !found}' "$test_dir/symbols"
while read -r address type size name; do
    run_cli "load $fixture" "read $name 1"
    assert_success
    test -n "$(read_bytes)"
done < "$test_dir/symbols"

# The same name in SYMTAB/DYNSYM appears once, and unresolved puts is omitted.
for variant in both dynamic; do
    run_cli "load $repo_dir/tests/data/valid/symbols_$variant.elf" 'symbols'
    assert_success
    test "$(grep -c '^0x' "$test_dir/stdout")" -eq 1
    grep -Eq '^0x0000000000010000 +function +4 +main$' "$test_dir/stdout"
done
for variant in none no_sections special tls ifunc nonalloc tls_section unmapped numeric_name signed_name spaced_name; do
    run_cli "load $repo_dir/tests/data/valid/symbols_$variant.elf" 'symbols'
    assert_success
    grep -qx 'No symbol names are available for read/decode.' "$test_dir/stdout"
    if grep -q '^0x' "$test_dir/stdout"; then
        cat "$test_dir/stdout" >&2
        exit 1
    fi
done

# ET_REL metadata has section-relative addresses and is no longer an accepted
# image format. Reject the load itself, preserving an already inspected image.
run_cli "load $repo_dir/tests/data/valid/symbols_both.elf" \
        "load $repo_dir/tests/data/valid/symbols_relocatable.elf" 'symbols'
assert_error 'only ET_EXEC and ET_DYN'
grep -Eq '^0x0000000000010000 +function +4 +main$' "$test_dir/stdout"

# Listing eligibility does not imply instruction alignment or four readable
# bytes. This label is still usable for a one-byte read.
run_cli "load $repo_dir/tests/data/valid/symbols_unaligned.elf" 'symbols' 'read main 1'
assert_success
grep -Eq '^0x0000000000010001 +function +4 +main$' "$test_dir/stdout"
test -n "$(read_bytes)"

# Includes function aliases and NOTYPE local assembly labels. Every comparison
# requires nonempty output, preventing a pair of silent failures from passing.
for symbol in main _start branch_target call_target conditional_target; do
    address=$(address_of "$symbol")
    run_cli "load $fixture" "read $symbol"
    assert_success
    symbolic_bytes=$(read_bytes)
    test -n "$symbolic_bytes"
    run_cli "load $fixture" "read $address"
    assert_success
    test "$symbolic_bytes" = "$(read_bytes)"

    run_cli "load $fixture" "decode $symbol"
    assert_success
    symbolic_assembly=$(assembly)
    test -n "$symbolic_assembly"
    run_cli "load $fixture" "decode $address"
    assert_success
    test "$symbolic_assembly" = "$(assembly)"
done

# Compare main's four bytes with objdump's A64 instruction word, reversing the
# printed word into little-endian byte order. No loader-derived address is used.
main_address=$(address_of main)
main_word=$(aarch64-linux-gnu-objdump -d --start-address="$main_address" \
    --stop-address="$((main_address + 4))" "$fixture" |
    awk '/^[[:space:]]*[[:xdigit:]]+:/ {print $2; exit}')
[[ $main_word =~ ^[[:xdigit:]]{8}$ ]]
expected_bytes="${main_word:6:2} ${main_word:4:2} ${main_word:2:2} ${main_word:0:2} "
run_cli "load $fixture" 'read main'
assert_success
test "$(read_bytes)" = "$expected_bytes"
run_cli "load $fixture" 'read sample_data --u16' 'read main --u32' \
    'read main --u64' 'read sample_bss --u64'
assert_success
test "$(cat "$test_dir/stdout")" = $'0x5678\n0x9100a820\n0x140000039100a820\n0x0000000000000000'
run_cli "load $fixture" 'decode main'
assert_success
test "$(assembly)" = 'add x0, x1, #0x2a'

# Preserve decimal/octal/hexadecimal addresses (including a leading plus).
printf -v octal_address '0%o' "$main_address"
for address in "$((main_address))" "$octal_address" "+$main_address"; do
    run_cli "load $fixture" "read $address"
    assert_success
    test "$(read_bytes)" = "$expected_bytes"
    run_cli "load $fixture" "decode $address"
    assert_success
    test "$(assembly)" = 'add x0, x1, #0x2a'
done

# Real compiler output and dynamic-only metadata exercise names outside the
# static assembly fixture. RET is not in the decoder's current supported slice,
# so the dynamic fixture checks byte reads rather than instruction formatting.
sample_fixture="$repo_dir/tests/data/valid/sample1.elf"
sample_listing=$(aarch64-linux-gnu-readelf --wide --symbols "$sample_fixture")
sample_address=$(awk '$8 == "main" && $7 != "UND" {print "0x" $2; exit}' \
    <<< "$sample_listing")
test -n "$sample_address"
run_cli "load $sample_fixture" 'read main'
assert_success
sample_bytes=$(read_bytes)
test -n "$sample_bytes"
run_cli "load $sample_fixture" "read $sample_address"
assert_success
test "$(read_bytes)" = "$sample_bytes"
run_cli "load $repo_dir/tests/data/valid/symbols_dynamic.elf" 'read main'
assert_success
test "$(read_bytes)" = 'c0 03 5f d6 '

data_address=$(address_of sample_data)
run_cli "load $fixture" 'read sample_data'
assert_success
test "$(read_bytes)" = '78 56 34 12 '
run_cli "load $fixture" "read $data_address"
assert_success
test "$(read_bytes)" = '78 56 34 12 '
run_cli "load $fixture" 'read sample_bss 256'
assert_success
test "$(read_bytes | wc -w)" -eq 256
test -z "$(read_bytes | tr -d '0[:space:]')"
run_cli "load $fixture" 'read main 0'
assert_success
grep -qx 'Read 0 bytes at 0x10000:' "$test_dir/stdout"
test -z "$(read_bytes)"

# Command failures report diagnostics but keep the interactive session alive.
for command in read decode; do
    run_cli "$command main"
    assert_error 'no image is loaded'
    run_cli "load $fixture" "$command missing_symbol"
    assert_error "symbol 'missing_symbol' not found"
    run_cli "load $fixture" "$command Main"
    assert_error "symbol 'Main' not found"
    run_cli "load $fixture" "$command missing_symbol+4"
    assert_error "symbol 'missing_symbol' not found"
    for token in -1 0x10000000000000000 18446744073709551616 0xnope 09; do
        run_cli "load $fixture" "$command $token"
        assert_error "invalid address '$token'"
    done
    run_cli "load $repo_dir/tests/data/valid/symbols_both.elf" "$command puts"
    assert_error "symbol 'puts' is undefined in this image"
    for variant in special tls ifunc nonalloc tls_section; do
        run_cli "load $repo_dir/tests/data/valid/symbols_$variant.elf" "$command main"
        assert_error "symbol 'main' has no ordinary image address"
    done
    run_cli "load $repo_dir/tests/data/valid/symbols_special.elf" "$command puts"
    assert_error "symbol 'puts' has no ordinary image address"
    run_cli "load $repo_dir/tests/data/valid/symbols_unmapped.elf" "$command main"
    assert_error 'is not mapped'
done
run_cli "load $repo_dir/tests/data/valid/symbols_unaligned.elf" 'decode main'
assert_error 'is not four-byte aligned'
for size in -1 257 18446744073709551616 0xnope; do
    run_cli "load $fixture" "read sample_bss $size"
    assert_error "invalid size '$size'"
done
run_cli "load $fixture" 'read main 8 --u64'
assert_success
test "$(wc -l < "$test_dir/stdout")" -eq 8
for width in 2 4 8; do
    count=$((256 / width))
    run_cli "load $fixture" "read sample_bss $count --u$((width * 8))"
    assert_success
    test "$(wc -l < "$test_dir/stdout")" -eq "$count"
    test "$(grep -Ec "^0x[0-9a-f]+: +0x0{$((width * 2))}$" "$test_dir/stdout")" -eq "$count"
done
run_cli "load $fixture" 'read main 2 extra'
assert_error 'usage: read <vaddr|symbol> [num] [--u16|--u32|--u64]'

# A failed replacement preserves symbols; a successful sectionless replacement
# removes them but keeps numeric reads working. No CLI state may cache old names.
run_cli "load $fixture" "load $repo_dir/tests/data/invalid/symbols_second_table.elf" \
    'decode main'
grep -Fq '[ERROR]' "$test_dir/stderr"
grep -Fq 'reading symbol table section 4' "$test_dir/stderr"
test "$(assembly)" = 'add x0, x1, #0x2a'
run_cli "load $fixture" "load $repo_dir/tests/data/valid/symbols_no_sections.elf" \
    'decode main'
assert_error "symbol 'main' not found"
run_cli "load $fixture" "load $repo_dir/tests/data/valid/symbols_no_sections.elf" \
    'symbols'
assert_success
grep -qx 'No symbol names are available for read/decode.' "$test_dir/stdout"
run_cli "load $repo_dir/tests/data/valid/symbols_no_sections.elf" 'read 0x10000'
assert_success
test "$(read_bytes)" = 'c0 03 5f d6 '
run_cli "load $fixture" 'decode missing_symbol' 'decode main'
grep -Fq "symbol 'missing_symbol' not found" "$test_dir/stderr"
test "$(assembly)" = 'add x0, x1, #0x2a'

printf '%s\n' 'CLI symbol integration test: PASSED'

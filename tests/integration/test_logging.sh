#!/bin/bash

# Logging thresholds affect diagnostics, while disassembly stays identical.
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_dir=$(cd -- "$script_dir/../.." && pwd)
test_dir=$(mktemp -d)
trap 'rm -rf -- "$test_dir"' EXIT
fixture="$repo_dir/tests/data/valid/disassemble_sample.elf"

run_cli() {
    cli_status=0
    printf '%s\n' "$@" exit | "$repo_dir/briareos" \
        > "$test_dir/stdout" 2> "$test_dir/stderr" || cli_status=$?
    sed -nE '/^0x(0|[1-9a-f][0-9a-f]{0,15})( <[^>]*>)?: +[0-9a-f]{8}  /p' \
        "$test_dir/stdout" > "$test_dir/rows"
}

run_cli 'help loglevel' loglevel "load $fixture" 'disassemble main'
test "$cli_status" -eq 0
grep -Fxq 'Usage: loglevel [debug|info|error]' "$test_dir/stdout"
grep -Fxq 'log level: info' "$test_dir/stdout"
grep -Fq '[INFO ]' "$test_dir/stderr"
! grep -Fq '[DEBUG]' "$test_dir/stderr"
! grep -Fq '[ERROR]' "$test_dir/stderr"
test "$(wc -l < "$test_dir/rows")" -eq 16
cp "$test_dir/rows" "$test_dir/reference"

run_cli 'loglevel debug' "load $fixture" 'disassemble main'
test "$cli_status" -eq 0
grep -Fxq 'log level: debug' "$test_dir/stdout"
grep -Fq '[DEBUG] Loader:' "$test_dir/stderr"
grep -Fq '[INFO ]' "$test_dir/stderr"
! grep -Fq '[ERROR]' "$test_dir/stderr"
! grep -Fq '[DEBUG]' "$test_dir/stdout"
cmp "$test_dir/reference" "$test_dir/rows"

run_cli 'loglevel error' "load $fixture" 'disassemble main' 'decode 0xdeadbeec'
test "$cli_status" -eq 1
grep -Fxq 'log level: error' "$test_dir/stdout"
grep -Fq '[ERROR]' "$test_dir/stderr"
grep -Fq 'is not mapped' "$test_dir/stderr"
! grep -Fq '[DEBUG]' "$test_dir/stderr"
! grep -Fq '[INFO ]' "$test_dir/stderr"
cmp "$test_dir/reference" "$test_dir/rows"

# Invalid names/arity preserve the threshold; queries work before loading.
for command in 'loglevel DEBUG' 'loglevel trace' 'loglevel 0' 'loglevel info extra'; do
    run_cli 'loglevel error' "$command" loglevel "load $fixture" 'disassemble main'
    test "$cli_status" -eq 1
    test "$(grep -Fxc 'log level: error' "$test_dir/stdout")" -eq 2
    grep -Fq '[ERROR]' "$test_dir/stderr"
    grep -Fq 'usage: loglevel [debug|info|error]' "$test_dir/stderr"
    ! grep -Fq '[INFO ]' "$test_dir/stderr"
    ! grep -Fq '[DEBUG]' "$test_dir/stderr"
    cmp "$test_dir/reference" "$test_dir/rows"
done

# Switching back to info hides debug again, and each process starts at info.
run_cli 'loglevel debug' 'loglevel info' "load $fixture" 'disassemble main'
test "$cli_status" -eq 0
! grep -Fq '[DEBUG]' "$test_dir/stderr"
grep -Fq '[INFO ]' "$test_dir/stderr"
cmp "$test_dir/reference" "$test_dir/rows"
run_cli loglevel
test "$cli_status" -eq 0
grep -Fxq 'log level: info' "$test_dir/stdout"
test ! -s "$test_dir/stderr"

printf '%s\n' 'CLI logging levels integration test: PASSED'

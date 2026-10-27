#!/bin/bash

# Production must bind canonical roots to the committed generated objects.
# Check archive contents too: ar can retain retired members unless recreated.
set -euo pipefail

script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_dir=$(cd -- "$script_dir/../../.." && pwd)
object_dir="$repo_dir/src/a64/generated"
library="$repo_dir/lib/liba64.a"

# Check one decoder object's references to the canonical production root pair.
check_decoder() {
    local symbols
    symbols=$(nm --undefined-only --format=posix "$repo_dir/src/a64/decoder.o")
    for expected in a64_decode_root_nodes a64_decode_root_node_count; do
        if ! awk -v expected="$expected" \
            '$1 == expected && $2 == "U" {found=1} END {exit !found}' <<< "$symbols"; then
            printf 'production decoder must reference %s\n' "$expected" >&2
            exit 1
        fi
    done
    if awk '$1 ~ /^a64_generated_decode_root_/ {found=1} END {exit !found}' <<< "$symbols"; then
        printf '%s\n' 'production decoder still uses retired test root names' >&2
        exit 1
    fi
}

# Require each archived table member to equal its compiled generated object,
# with one definition of each root symbol and no retired table/decoder symbols.
check_archive() {
    local archive=$1
    local members
    local symbols
    members=$(ar t "$archive")
    for member in a64_tables.o a64_tables_data_processing_immediate.o \
        a64_tables_branch_system.o a64_tables_load_store.o a64_tables_data_processing_register.o; do
        if ! awk -v expected="$member" '$0 == expected {count++} END {exit count != 1}' <<< "$members"; then
            printf '%s must contain exactly one %s\n' "$archive" "$member" >&2
            exit 1
        fi
        if ! ar p "$archive" "$member" | cmp - "$object_dir/$member"; then
            printf '%s does not contain the compiled generated %s\n' "$archive" "$member" >&2
            exit 1
        fi
    done
    symbols=$(nm --extern-only --defined-only --format=posix "$archive")
    for expected in a64_decode_root_nodes a64_decode_root_node_count; do
        if ! awk -v expected="$expected" '$1 == expected {count++} END {exit count != 1}' <<< "$symbols"; then
            printf '%s must define %s exactly once\n' "$archive" "$expected" >&2
            exit 1
        fi
    done
    if awk '$1 ~ /^a64_(data_processing_immediate|branch_system|load_store|data_processing_register)_nodes$/ ||
            $1 ~ /^a64_generated_decode_root_/ || $1 == "a64_decode_generated" {found=1}
            END {exit !found}' <<< "$symbols"; then
        printf '%s retains retired handwritten/test decoder symbols\n' "$archive" >&2
        exit 1
    fi
}

check_decoder
check_archive "$library"

# A temporary stale archive must fail. Its extra object exports a retired
# handwritten family symbol; it is never linked or written over the real library.
control_dir=$(mktemp -d)
trap 'rm -rf -- "$control_dir"' EXIT
cp "$library" "$control_dir/liba64.a"
printf 'int a64_load_store_nodes;\n' | gcc -x c -c -o "$control_dir/stale_tables.o" -
ar rcs "$control_dir/liba64.a" "$control_dir/stale_tables.o"
if (check_archive "$control_dir/liba64.a") > /dev/null 2>&1; then
    printf '%s\n' 'archive ownership check accepted a retired table symbol' >&2
    exit 1
fi

printf '%s\n' 'A64 generated production table ownership: PASSED'

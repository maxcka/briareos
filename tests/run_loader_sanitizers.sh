#!/bin/bash
# Instrument production loader/base sources, independently of normal artifacts.
set -euo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_dir=$(cd -- "$script_dir/.." && pwd)
build_dir=$(mktemp -d "${TMPDIR:-/tmp}/briareos-loader-sanitizers.XXXXXX")
trap 'rm -rf -- "$build_dir"' EXIT

compiler=${CC:-gcc}
leaks=${BRIAREOS_TEST_LEAKS:-0}
case "$leaks" in
    0|1) ;;
    *) echo 'BRIAREOS_TEST_LEAKS must be 0 or 1' >&2; exit 2 ;;
esac
flags=(-Wall -Wextra -g3 -O1 -fsanitize=address,undefined -fno-omit-frame-pointer
       -fno-pie -no-pie -D_FILE_OFFSET_BITS=64 "-I$repo_dir/include")
sources=("$repo_dir/src/loader/loader.c" "$repo_dir/src/loader/symbols.c"
         "$repo_dir/src/loader/dynamic.c"
         "$repo_dir/src/loader/inspect.c" "$repo_dir/src/base/error.c"
         "$repo_dir/src/base/log.c" "$repo_dir/src/base/text.c")
for source in "$repo_dir"/tests/unit/loader/test_*.c; do
    name=$(basename -- "${source%.c}")
    wraps=()
    if [ "$name" = test_loader_faults ]; then
        wraps=(-Wl,--wrap=malloc,--wrap=calloc,--wrap=strdup,--wrap=free
               -Wl,--wrap=open64,--wrap=close,--wrap=fstat64,--wrap=pread64)
    fi
    "$compiler" "${flags[@]}" "$source" "${sources[@]}" "${wraps[@]}" -o "$build_dir/$name"
    (
        cd "$repo_dir/tests/unit/loader"
        ASAN_OPTIONS="detect_leaks=$leaks:halt_on_error=1" UBSAN_OPTIONS=halt_on_error=1 \
            "$build_dir/$name"
    )
done
echo "Loader ASan/UBSan suite: PASSED (detect_leaks=$leaks)"

#!/bin/bash

# Propagate a failing C test to run_all_tests.sh instead of continuing silently.
set -euo pipefail

for test in base/test_*; do
    [ -x "$test" ] || continue
    (
        cd "$(dirname "$test")"
        "./$(basename "$test")"
    )
done

for test in loader/test_*; do
    [ -x "$test" ] || continue
    (
        cd "$(dirname "$test")"
        "./$(basename "$test")"
    )
done

for test in cli/test_*; do
    [ -x "$test" ] || continue
    (
        cd "$(dirname "$test")"
        "./$(basename "$test")"
    )
done

for test in a64/test_*; do
    [ -x "$test" ] || continue
    (
        cd "$(dirname "$test")"
        "./$(basename "$test")"
    )
done

for test in analysis/test_*; do
    [ -x "$test" ] || continue
    (
        cd "$(dirname "$test")"
        "./$(basename "$test")"
    )
done

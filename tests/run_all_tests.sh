#!/bin/bash

set -euo pipefail

script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
cd "$script_dir"

# End-to-end production CLI/loader/decoder/formatter comparison with objdump.
(
    cd integration
    ./test_clean_build.sh
    ./test_briareos.sh
    ./test_inspect.sh
    ./test_loader_failures.sh
    ./test_addresses.sh
    ./test_symbol_filters.sh
    ./test_symbols.sh
    ./test_disassemble.sh
    ./test_function_disassembly.sh
    ./test_cfg.sh
    ./test_raw_image.sh
    ./test_dynamic.sh
    ./test_help.sh
    ./test_sysreg.sh
    ./test_logging.sh
    ./test_terminal_text.sh
    ./test_completion.sh
    ./test_input.sh
    ./test_batch.sh
    ./test_splash.sh
    ./test_interrupt.sh
    ./test_history.sh
    ./test_pager.sh
)

# Compiled C/shell unit tests, including production tables and archive ownership.
(
    cd unit
    ./run_unit_tests.sh
)

# Python generator tests use temporary output trees. The last command instead
# checks the repository's generated files for freshness without modifying them.
python3 -B unit/a64/test_generator.py
# Independent disassembly of every authored JSON word at its exact address.
python3 -B unit/a64/test_objdump_examples.py
# Mandatory default and integer O0–O3 acceptance, stable FP/SIMD/integer controls,
# failure controls, and loader/CLI scans of every sized application word.
python3 -B unit/a64/test_instruction_survey.py
# Check the fixed BL31 audit's acceptance rules with synthetic controls.
python3 -B unit/a64/test_bl31_coverage.py
python3 -B ../tools/a64/gen_decoder.py --check

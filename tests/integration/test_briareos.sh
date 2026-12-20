#!/bin/bash

# Compare production CLI output with an external disassembler for a small ELF
# fixture. This exercises loading, virtual-address reads, decoding, and formatting.
# Production uses committed generated tables; explicit boundary/string tests
# are in tests/unit/a64/test_decoder_tables.c. Instructions are decoded, not run.
# Run via ./tests/run_all_tests.sh from the root, or run this script with cwd
# tests/integration because its executable and fixture paths are relative.
set -euo pipefail

# Normalize presentation differences that do not change the decoded operand:
# objdump appends symbols/comments and prints some immediates in decimal, while
# the prototype formatter consistently uses hexadecimal immediates/addresses.
normalize_instruction() {
    local instruction=$1
    local magnitude
    local sign
    local remainder
    local normalized

    instruction=${instruction%%//*}
    instruction=$(sed -E \
        -e 's/<[^>]+>//g' \
        -e 's/[[:space:]]+/ /g' \
        -e 's/^ //' \
        -e 's/ $//' <<< "$instruction")

    if [[ $instruction =~ ^(b|bl|b\.[a-z]+)\ ([0-9a-f]+)$ ]]; then
        instruction="${BASH_REMATCH[1]} 0x${BASH_REMATCH[2]}"
    fi
    if [[ $instruction =~ ^(cbz|cbnz)\ ([wx][0-9]+|[wx]zr),\ ([0-9a-f]+)$ ]]; then
        instruction="${BASH_REMATCH[1]} ${BASH_REMATCH[2]}, 0x${BASH_REMATCH[3]}"
    fi
    if [[ $instruction =~ ^(tbz|tbnz)\ ([wx][0-9]+|[wx]zr),\ (#[^,]+),\ ([0-9a-f]+)$ ]]; then
        instruction="${BASH_REMATCH[1]} ${BASH_REMATCH[2]}, ${BASH_REMATCH[3]}, 0x${BASH_REMATCH[4]}"
    fi
    if [[ $instruction =~ ^(adr|adrp)\ (x[0-9]+|xzr),\ ([0-9a-f]+)$ ]]; then
        instruction="${BASH_REMATCH[1]} ${BASH_REMATCH[2]}, 0x${BASH_REMATCH[3]}"
    fi

    # Consume each immediate from left to right, preserving both bitfield
    # limits and every modifier. A greedy match would normalize only the last.
    remainder=$instruction
    normalized=
    while [[ $remainder =~ ^([^#]*)#(-?)(0[xX][0-9a-fA-F]+|[0-9]+)(.*)$ ]]; do
        local prefix=${BASH_REMATCH[1]}
        sign=${BASH_REMATCH[2]}
        local literal=${BASH_REMATCH[3]}
        remainder=${BASH_REMATCH[4]}
        printf -v magnitude '0x%x' "$literal"
        normalized+="${prefix}#${sign}${magnitude}"
    done
    instruction="${normalized}${remainder}"

    # For byte register offsets S only records whether #0 was written.
    # Canonicalize that exact spelling; extensions/nonzero scales still differ.
    if [[ $instruction =~ ^(ldrb|strb)\  ]]; then
        instruction=$(sed -E \
            -e 's/, lsl #0x0\]$/]/' \
            -e 's/(, (uxtw|sxtw|sxtx)) #0x0\]$/\1]/' <<< "$instruction")
    fi

    if [[ $instruction == 'hint #0x0' ]]; then
        instruction=nop
    fi

    printf '%s\n' "$instruction"
}

output=$(
    printf 'load ../data/valid/sample1.elf\nprint ehdr\nprint phdrs\nexit\n' |
        ../../briareos 2>&1
)

grep -q "file loaded: ../data/valid/sample1.elf" <<< "$output"
grep -q "ELF Header:" <<< "$output"
grep -q "Program Header 0" <<< "$output"

decode_header_output=$(
    printf 'load ../data/valid/decode_sample.elf\nprint ehdr\nexit\n' |
        ../../briareos 2>&1
)

# The fixture puts _start directly on the ADD instruction. The ELF entry point
# therefore gives a CLI user the instruction address without external tools.
entry_point=$(
    sed -n 's/.*Entry point address:[[:space:]]*//p' <<< "$decode_header_output"
)
test -n "$entry_point"

# objdump supplies each instruction's virtual address and expected assembly.
# Ask the CLI to decode that same address, then compare presentation-normalized
# text. Symbols/comments and number bases may differ; operand structure may not.
# no-aliases keeps CMP/NEG/CMN spellings in the base SUBS/SUB/ADDS form emitted
# by the prototype formatter, including cases with a zero-register operand.
instruction_count=0
while IFS='|' read -r address objdump_instruction; do
    briareos_instruction=$(
        printf 'load ../data/valid/decode_sample.elf\ndecode 0x%s\nexit\n' \
            "$address" | ../../briareos 2>&1 |
            sed -nE '/^(add|adds|sub|subs|b|bl|br|blr|ret|eret|cbz|cbnz|ldr|str|ldaxr|stxr|stlr|ldur|stur|adr|adrp|movz|movn|movk|ldp|stp|nop|mrs|msr|isb|dsb|hint|sys|ldrb|strb|ldrh|strh|and|orr|eor|ands|bic|orn|eon|sbfm|bfm|ubfm|tbz|tbnz|add|csel|csinc|csinv|ccmp|ccmn|madd|msub|umaddl|umulh|sdiv|udiv|lslv|lsrv|clz|rbit|smaddl|ldrsw|fmov|fadd|fmul|scvtf|ucvtf|fcvtzs|movi|mvni|addv|addp|sshll|sshll2|ushll|ushll2|uaddw|uaddw2|bics)(\.| |$)/p'
    )

    normalized_objdump=$(normalize_instruction "$objdump_instruction")
    normalized_briareos=$(normalize_instruction "$briareos_instruction")

    if [[ $normalized_briareos != "$normalized_objdump" ]]; then
        printf 'decode mismatch at 0x%s\n' "$address" >&2
        printf '  objdump:  %s\n' "$normalized_objdump" >&2
        printf '  briareos: %s\n' "$normalized_briareos" >&2
        exit 1
    fi

    instruction_count=$((instruction_count + 1))
# Process substitution feeds the loop without running the loop in a pipeline
# subshell, so instruction_count retains its value for the assertion below.
done < <(
    aarch64-linux-gnu-objdump -d -M no-aliases --no-show-raw-insn \
        ../data/valid/decode_sample.elf |
        sed -nE \
            's/^[[:space:]]*([0-9a-f]+):[[:space:]]+(.*)$/\1|\2/p'
)

# A count assertion prevents an accidentally truncated fixture from passing.
test "$instruction_count" -eq 2074

printf '%s\n' "CLI integration test: PASSED"

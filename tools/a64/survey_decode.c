/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

/* Host-side stream adapter for measuring the production decoder, without ELF. */
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>

#include "a64/a64.h"
#include "base/error.h"

/**
 * Decode address/word pairs from standard input and format successful results.
 *
 * Each input pair contains a hexadecimal virtual byte address and 32-bit word.
 * Emit one tab-separated result per pair: "ok" and assembly, or "unsupported".
 * Recognized-invalid words and internal/format/I/O failures abort the survey;
 * they must not be counted as ordinary missing instruction support.
 *
 * @return Zero on a complete stream, otherwise one with diagnostics on stderr.
 */
int main(void) {
    uint64_t address;
    uint32_t word;
    int fields;

    while ((fields = scanf("%" SCNx64 " %" SCNx32, &address, &word)) == 2) {
        a64_insn_t instruction;
        err_t error = {0};
        if (a64_decode(word, address, &instruction, &error) != SUCCESS) {
            if (error.code == ERR_UNSUPP) {
                if (puts("unsupported") < 0)
                    return 1;
                continue;
            }
            fprintf(stderr, "decode failed at 0x%" PRIx64 ": %s\n", address, error.msg);
            return 1;
        }
        if (fputs("ok\t", stdout) == EOF ||
            a64_fprint_insn(stdout, &instruction, &error) != SUCCESS) {
            fprintf(stderr, "format failed at 0x%" PRIx64 ": %s\n", address, error.msg);
            return 1;
        }
    }
    if (fields != EOF || ferror(stdin) || fflush(stdout) == EOF) {
        fprintf(stderr, "invalid survey input or stream I/O failure\n");
        return 1;
    }
    return 0;
}

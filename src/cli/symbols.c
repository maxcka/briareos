/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <inttypes.h>
#include <stdint.h>
#include <string.h>

#include "base/internal/text.h"
#include "cli/internal/address.h"
#include "cli/internal/interrupt.h"
#include "cli/internal/symbols.h"

/**
 * Parse filters while retaining the existing no-argument symbol listing.
 *
 * @param argc Token count, including symbols.
 * @param argv Borrowed tokens, whose prefix storage must survive formatting.
 * @param options Output published only after complete validation.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE with an unchanged output on bad input.
 */
int cli_parse_symbol_options(int argc, char **argv, cli_symbol_options_t *options,
                               err_t *err) {
    cli_symbol_options_t parsed = {.type = -1, .limit = SIZE_MAX};
    bool seen_type = false;
    bool seen_limit = false;
    for (int i = 1; i < argc; i += 2) {
        if (i + 1 >= argc)
            goto invalid;
        if (strcmp(argv[i], "--prefix") == 0 && parsed.prefix == NULL) {
            parsed.prefix = argv[i + 1];
        } else if (strcmp(argv[i], "--type") == 0 && !seen_type) {
            seen_type = true;
            if (strcmp(argv[i + 1], "function") == 0)
                parsed.type = STT_FUNC;
            else if (strcmp(argv[i + 1], "object") == 0)
                parsed.type = STT_OBJECT;
            else if (strcmp(argv[i + 1], "label") == 0)
                parsed.type = STT_NOTYPE;
            else
                goto invalid;
        } else if (strcmp(argv[i], "--limit") == 0 && !seen_limit) {
            seen_limit = true;
            uint64_t limit;
            if (cli_parse_unsigned(argv[i + 1], &limit) != SUCCESS ||
                limit == 0 || limit > SIZE_MAX)
                goto invalid;
            parsed.limit = (size_t)limit;
        } else {
            goto invalid;
        }
    }
    *options = parsed;
    return SUCCESS;

invalid:
    err_set(err, ERR_BAD_INPUT,
            "usage: symbols [--prefix text] [--type function|object|label] [--limit count]");
    return FAILURE;
}

/**
 * Apply filters after shared eligibility/duplicate selection, then bound rows.
 *
 * @param out Caller-owned stream; not flushed/closed here.
 * @param ldr Borrowed image with optional symbols.
 * @param options Parsed prefix/type/positive limit; none persist after this call.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE/ERR_IO/ERR_INTERRUPTED, possibly after output.
 */
int cli_fprint_symbols(FILE *out, loader_t *ldr,
                        const cli_symbol_options_t *options, err_t *err) {
    size_t count = 0;
    for (size_t i = 0; i < ldr->symbol_count && count < options->limit; i++) {
        if (cli_interrupt_requested()) {
            err_set(err, ERR_INTERRUPTED, "symbol listing cancelled");
            return FAILURE;
        }
        const loader_symbol_t *symbol = &ldr->symbols[i];
        unsigned int type = ELF64_ST_TYPE(symbol->elf.st_info);
        if (!cli_symbol_available(ldr, symbol))
            continue;
        if (options->prefix != NULL &&
            strncmp(symbol->name, options->prefix, strlen(options->prefix)) != 0)
            continue;
        if (options->type != -1 && type != (unsigned int)options->type)
            continue;
        const char *type_name = "label";
        if (type == STT_FUNC)
            type_name = "function";
        else if (type == STT_OBJECT)
            type_name = "object";
        if (count == 0)
            fprintf(out, "%-18s %-8s %10s  %s\n", "Address", "Type", "Size", "Name");
        fprintf(out, "0x%016" PRIx64 " %-8s %10" PRIu64 "  ",
                (uint64_t)symbol->elf.st_value, type_name,
                (uint64_t)symbol->elf.st_size);
        if (text_fprint_escaped(out, symbol->name, err) != SUCCESS)
            return FAILURE;
        fputc('\n', out);
        count++;
        if (ferror(out)) {
            errno_set(err, ERR_IO, "failed to print symbol listing");
            return FAILURE;
        }
    }
    if (count == 0) {
        if (ldr->format == LOADER_IMAGE_RAW)
            fputs("Raw image has no symbol table. Use numeric addresses.\n", out);
        else if (options->prefix == NULL && options->type == -1 && options->limit == SIZE_MAX)
            fputs("No symbol names are available for read/decode.\n", out);
        else
            fputs("No matching symbol names.\n", out);
    }
    if (ferror(out)) {
        errno_set(err, ERR_IO, "failed to print symbol listing");
        return FAILURE;
    }
    return SUCCESS;
}

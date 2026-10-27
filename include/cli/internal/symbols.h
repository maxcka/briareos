/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CLI_INTERNAL_SYMBOLS_H
#define CLI_INTERNAL_SYMBOLS_H

#include "loader/loader.h"

typedef struct {
    const char *prefix;  // Borrows a token; NULL means no prefix filter.
    int type;            // STT_FUNC/STT_OBJECT/STT_NOTYPE, or -1 for any.
    size_t limit;        // Positive row bound, SIZE_MAX by default.
} cli_symbol_options_t;

/**
 * Parse paired --prefix, --type, and --limit filters, rejecting duplicates.
 *
 * @param argc Token count including the command.
 * @param argv Borrowed tokens; prefix output borrows this storage.
 * @param options Caller-owned output, unchanged on failure.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE/ERR_BAD_INPUT for malformed/unknown filters.
 */
int cli_parse_symbol_options(int argc, char **argv, cli_symbol_options_t *options,
                               err_t *err);

/**
 * Print selected usable symbols in original table/entry order.
 *
 * @param out Caller-owned stream; never flushed/closed here.
 * @param ldr Borrowed current image, never modified.
 * @param options Valid parsed filters, borrowed only for this call.
 * @param err Optional error output, including interruption/stream failures.
 * @return SUCCESS, or FAILURE. Earlier output can remain on failure.
 */
int cli_fprint_symbols(FILE *out, loader_t *ldr,
                        const cli_symbol_options_t *options, err_t *err);

#endif

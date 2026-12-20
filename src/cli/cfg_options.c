/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#define _XOPEN_SOURCE 700
#include <langinfo.h>
#include <string.h>
#include <strings.h>

#include "cli/internal/address.h"
#include "cli/internal/cfg.h"
#include "cli/internal/cfg_graph.h"

/**
 * Parse the CFG entry, optional instruction limit, and trailing graph option.
 *
 * @param count Number of tokens after the command name.
 * @param args Borrowed tokens. Address resolution takes place separately.
 * @param result Caller-owned output. entry borrows its token from args.
 * @param err Optional diagnostic for malformed arguments.
 * @return SUCCESS, or FAILURE with result unchanged.
 */
int cli_cfg_parse_args(int count, char *const args[], cli_cfg_args_t *result, err_t *err) {
    if (args == NULL || result == NULL || count < 1 || count > 3)
        goto usage;
    cli_cfg_args_t options = {.entry = args[0], .instruction_limit = CLI_CFG_DEFAULT_INSTRUCTIONS};
    if (strcmp(args[count - 1], "--graph") == 0) {
        options.graph = true;
        count--;
    }
    if (count < 1 || count > 2 || strcmp(options.entry, "--graph") == 0)
        goto usage;

    if (count == 2) {
        uint64_t limit;
        if (cli_parse_unsigned(args[1], &limit) != SUCCESS || limit == 0 ||
            limit > CLI_CFG_MAX_INSTRUCTIONS) {
            err_set(err, ERR_BAD_INPUT, "invalid instruction limit '%s' (expected 1..%d)",
                    args[1], CLI_CFG_MAX_INSTRUCTIONS);
            return FAILURE;
        }
        options.instruction_limit = (size_t)limit;
    }
    *result = options;
    return SUCCESS;

usage:
    err_set(err, ERR_BAD_INPUT, "usage: cfg <vaddr|symbol> [instruction_limit] [--graph]");
    return FAILURE;
}

/**
 * Check the active locale before producing any UTF-8 CFG diagram output.
 *
 * @param err Optional diagnostic for an incompatible encoding or glyph width.
 * @return SUCCESS when every diagram glyph is one cell, otherwise FAILURE.
 */
int cli_cfg_graph_check_locale(err_t *err) {
    const char *codeset = nl_langinfo(CODESET);
    if (strcasecmp(codeset, "UTF-8") != 0 && strcasecmp(codeset, "UTF8") != 0)
        goto unsupported;

    const wchar_t glyphs[] = {
        CLI_CFG_GRAPH_TOP_LEFT, CLI_CFG_GRAPH_TOP_RIGHT,
        CLI_CFG_GRAPH_BOTTOM_LEFT, CLI_CFG_GRAPH_BOTTOM_RIGHT,
        CLI_CFG_GRAPH_HORIZONTAL, CLI_CFG_GRAPH_VERTICAL,
        CLI_CFG_GRAPH_EXIT, CLI_CFG_GRAPH_ENTRY, CLI_CFG_GRAPH_ARROW
    };
    for (size_t i = 0; i < sizeof(glyphs) / sizeof(glyphs[0]); i++) {
        if (wcwidth(glyphs[i]) != 1)
            goto unsupported;
    }
    return SUCCESS;

unsupported:
    err_set(err, ERR_BAD_INPUT, "CFG diagrams require a UTF-8 locale with single-column graph glyphs");
    return FAILURE;
}

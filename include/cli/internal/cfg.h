/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CLI_INTERNAL_CFG_H
#define CLI_INTERNAL_CFG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "analysis/cfg.h"

#define CLI_CFG_DEFAULT_INSTRUCTIONS 256
#define CLI_CFG_MAX_INSTRUCTIONS 4096

typedef struct {
    const char *entry;
    size_t instruction_limit;
    bool graph;
} cli_cfg_args_t;

/**
 * Parse the CFG entry, optional instruction limit, and trailing graph option.
 *
 * @param count Number of argument tokens after the command name.
 * @param args Borrowed tokens from the CLI tokenizer.
 * @param result Caller-owned output. entry borrows its token from args.
 * @param err Optional diagnostic for malformed arguments.
 * @return SUCCESS, or FAILURE with result unchanged.
 */
int cli_cfg_parse_args(int count, char *const args[], cli_cfg_args_t *result, err_t *err);

/**
 * Print one retained instruction or decode barrier with a trailing newline.
 * @param out Borrowed stream positioned after any address/raw word prefix.
 * @param insn Retained CFG word and classification status.
 * @param err Optional diagnostic for decoding or output failure.
 * @return SUCCESS or FAILURE. Stream errors may leave partial output.
 */
int cli_fprint_cfg_instruction(FILE *out, const analysis_cfg_insn_t *insn, err_t *err);

/**
 * Print one outgoing edge and its destination with a trailing newline.
 * @param out Borrowed output stream.
 * @param ldr Borrowed image for import annotations, or NULL.
 * @param edge Borrowed edge from a successfully built graph.
 * @param compact Use diagram labels and omit the address for a resolved block.
 * @return SUCCESS or FAILURE on an immediate write error.
 */
int cli_fprint_cfg_edge(FILE *out, loader_t *ldr, const analysis_cfg_edge_t *edge, bool compact);

/**
 * Build, print, and release a graph for one CLI request.
 *
 * @param out Borrowed destination stream, neither flushed nor closed here.
 * @param ldr Borrowed loaded image used for the build.
 * @param entry Four-byte-aligned ELF virtual byte address.
 * @param instruction_limit Maximum distinct fetch attempts. This also bounds
 *                          the number of possible blocks.
 * @param diagram_columns Maximum diagram width in cells, or zero for a listing.
 * @param err Optional error output for build, cancellation, or stream failures.
 * @return SUCCESS, including graphs with barriers or limits, or FAILURE.
 *         A print failure may leave partial output.
 */
int cli_fprint_cfg(FILE *out, loader_t *ldr, uint64_t entry,
                   size_t instruction_limit, size_t diagram_columns, err_t *err);

#endif

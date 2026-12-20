/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CLI_INTERNAL_CFG_GRAPH_H
#define CLI_INTERNAL_CFG_GRAPH_H

#include <stdio.h>
#include <wchar.h>

#include "analysis/cfg.h"

#define CLI_CFG_GRAPH_MIN_COLUMNS 20

#define CLI_CFG_GRAPH_TOP_LEFT L'┌'
#define CLI_CFG_GRAPH_TOP_RIGHT L'┐'
#define CLI_CFG_GRAPH_BOTTOM_LEFT L'└'
#define CLI_CFG_GRAPH_BOTTOM_RIGHT L'┘'
#define CLI_CFG_GRAPH_HORIZONTAL L'─'
#define CLI_CFG_GRAPH_VERTICAL L'│'
#define CLI_CFG_GRAPH_EXIT L'┬'
#define CLI_CFG_GRAPH_ENTRY L'┴'
#define CLI_CFG_GRAPH_ARROW L'▼'

/**
 * Check the active LC_CTYPE for UTF-8 and single-column diagram glyphs.
 *
 * @param err Optional diagnostic for a locale that cannot display diagrams.
 * @return SUCCESS or FAILURE. This function writes no output.
 */
int cli_cfg_graph_check_locale(err_t *err);

/**
 * Draw the retained blocks and edges from a CFG within the supplied cell width.
 *
 * @param out Borrowed byte-oriented output stream.
 * @param ldr Borrowed image for import annotations, or NULL.
 * @param graph Borrowed successfully built CFG with an entry block.
 * @param columns Maximum diagram width in terminal cells.
 * @param err Optional diagnostic for layout limits, cancellation or failure.
 * @return SUCCESS or FAILURE. Cancellation or I/O during emission can leave
 *         partial output. Layout and routing failures leave the stream intact.
 */
int cli_fprint_cfg_graph(FILE *out, loader_t *ldr, const analysis_cfg_t *graph,
                         size_t columns, err_t *err);

#endif

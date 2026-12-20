/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CLI_INTERNAL_PAGER_H
#define CLI_INTERNAL_PAGER_H

#include <stdbool.h>
#include <stdio.h>

#include "base/error.h"

typedef enum {
    CLI_PAGER_TEXT,
    CLI_PAGER_DIAGRAM
} cli_pager_mode_t;

/**
 * Get the available width for an output renderer.
 * @param interactive Whether command input uses the interactive CLI.
 * @return Terminal columns for interactive TTY output, or 80 otherwise.
 */
size_t cli_pager_columns(bool interactive);

/**
 * Select direct output or a temporary capture for terminal command output.
 *
 * @param interactive Whether command input uses the interactive CLI.
 * @param err Optional error output.
 * @return Borrowed stdout or an owned capture, to pass to cli_pager_close();
 *         NULL on failure. Batch and redirected output always use stdout.
 */
FILE *cli_pager_open(bool interactive, err_t *err);

/**
 * Present captured rows, paging long output, and release the capture.
 *
 * @param out Successful open() result; consumed unless it is borrowed stdout.
 * @param title Short non-NULL status-line title, such as "Help".
 * @param mode Text, or a diagram made of single-cell UTF-8 glyphs and newlines.
 * @param err Optional presentation error output, separate from command errors.
 * @return SUCCESS or FAILURE; output may be partial. Does not flush/close stdout
 *         or modify the captured command output. Quitting less succeeds.
 */
int cli_pager_close(FILE *out, const char *title, cli_pager_mode_t mode, err_t *err);

#endif

/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CLI_INTERNAL_PAGER_H
#define CLI_INTERNAL_PAGER_H

#include <stdbool.h>
#include <stdio.h>

#include "base/error.h"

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
 * @param err Optional presentation error output, separate from command errors.
 * @return SUCCESS or FAILURE; output may be partial. Does not flush/close stdout
 *         or modify the captured command output. Quitting less succeeds.
 */
int cli_pager_close(FILE *out, const char *title, err_t *err);

#endif

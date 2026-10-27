/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CLI_INTERNAL_HELP_H
#define CLI_INTERNAL_HELP_H

#include <stdio.h>

#include "base/error.h"

/**
 * Print a compact command reference, a command page, or general usage guidance.
 *
 * @param out Borrowed output stream, neither flushed nor closed.
 * @param topic Exact command name or "usage"; NULL selects the command list.
 * @param err Optional error output. Unknown topics produce no output.
 * @return SUCCESS or FAILURE; I/O failures may leave partial output.
 */
int cli_fprint_help(FILE *out, const char *topic, err_t *err);

#endif

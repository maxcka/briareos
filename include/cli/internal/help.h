/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CLI_INTERNAL_HELP_H
#define CLI_INTERNAL_HELP_H

#include <stdio.h>

#include "base/error.h"

/**
 * Look up a dedicated system register help page by its canonical name.
 * @param name Borrowed lowercase name from the A64 register catalog, or NULL.
 * @return Borrowed static help text, or NULL when the register has no page.
 */
const char *cli_sysreg_help_page(const char *name);

/**
 * Print the command list, a command or register page, or general usage guidance.
 *
 * @param out Borrowed output stream, neither flushed nor closed.
 * @param topic Exact command name or "usage"; NULL selects the command list.
 * @param subtopic Register name or selector for "sysreg", or NULL.
 * @param err Optional error output. Unknown topics produce no output.
 * @return SUCCESS or FAILURE; I/O failures may leave partial output.
 */
int cli_fprint_help(FILE *out, const char *topic, const char *subtopic, err_t *err);

#endif

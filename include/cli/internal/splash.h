/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CLI_INTERNAL_SPLASH_H
#define CLI_INTERNAL_SPLASH_H

#include <stdio.h>

#include "base/error.h"

/**
 * Show the startup logo with a spin, then a left-to-right lighting sweep.
 * A Greek key scrolls beside it when the terminal has room, stopping at the prompt.
 *
 * @param out Borrowed output stream, neither closed nor retained. Only call for
 *            interactive startup; redirected/dumb/small terminals get static art.
 *            Lighting requires extended color support and honors NO_COLOR.
 *            Key width uses startup terminal dimensions, with a minimum of one tile.
 * @param err Optional error output; output failures may leave partial artwork.
 * @return SUCCESS or FAILURE. SIGINT skips animation and remains pending for the
 *         command loop. Default foreground, cursor visibility, and terminal echo
 *         are restored before returning, including cancellation and error paths
 *         when the TTY allows it.
 */
int cli_print_splash(FILE *out, err_t *err);

#endif

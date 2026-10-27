/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CLI_INTERNAL_INTERRUPT_H
#define CLI_INTERNAL_INTERRUPT_H

#include <stdbool.h>

#include "base/error.h"

/**
 * Install SIGINT notification without restarting blocked system calls.
 *
 * The signal handler only sets a volatile sig_atomic_t flag. Callers check it
 * in ordinary control flow; no loader cleanup or libedit work runs in a handler.
 *
 * @param err Optional error output; initialization failure preserves the handler.
 * @return SUCCESS, or FAILURE with ERR_IO/ERR_INTERNAL. Initialize only once
 *         before shutdown; the previous signal disposition is retained.
 */
int cli_interrupt_init(err_t *err);

/**
 * Restore the previous SIGINT disposition after releasing CLI resources.
 *
 * @param err Optional error output.
 * @return SUCCESS (also before initialization), or FAILURE with ERR_IO.
 */
int cli_interrupt_shutdown(err_t *err);

/** @return Whether SIGINT requested cancellation since the last clear. */
bool cli_interrupt_requested(void);

/** Acknowledge cancellation in ordinary control flow before reading new input. */
void cli_interrupt_clear(void);

#endif

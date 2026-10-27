/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CLI_INTERNAL_HISTORY_H
#define CLI_INTERNAL_HISTORY_H

#include <histedit.h>

#include "base/error.h"

#define CLI_HISTORY_LIMIT 100

typedef struct {
    History *session; // Borrowed native recall list, owned by cli_editor_t.
    char *path; // Owned filename; NULL disables persistence but keeps recall.
} cli_history_t;

/**
 * Load bounded interactive history using XDG_STATE_HOME or HOME/.local/state.
 *
 * @param state Zero-initialized caller-owned state; release with close().
 * @param session Borrowed empty bounded recall list, alive until close().
 * @param err Optional error output. Failure leaves in-memory history usable.
 * @return SUCCESS or FAILURE; persistence is disabled on failure. Only call
 *         for interactive sessions. The supplied recall list is populated.
 */
int cli_history_init(cli_history_t *state, History *session, err_t *err);

/**
 * Remember an interactive line and merge it into bounded persistent history.
 *
 * @param state Initialized session state; persistence may already be disabled.
 * @param line Borrowed validated command, at most CLI_MAX_LINE_BYTES, no newline.
 * @param err Optional error output. A failed save disables further disk attempts.
 * @return SUCCESS or FAILURE. Nonblank lines enter libedit even if saving fails;
 *         blank lines are ignored. The command itself is never executed here.
 */
int cli_history_add(cli_history_t *state, const char *line, err_t *err);

/**
 * Release persistent history state without writing snapshots or freeing recall.
 *
 * @param state Caller-owned initialized or zero-initialized state; reset to zero.
 */
void cli_history_close(cli_history_t *state);

#endif

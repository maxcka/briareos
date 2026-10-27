/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CLI_INTERNAL_COMPLETION_H
#define CLI_INTERNAL_COMPLETION_H

#include <histedit.h>

#include "loader/loader.h"

typedef struct {
    loader_t *loader; // Borrowed stable object; never cache its symbol records.
    char *previous_line; // Owned snapshot for detecting a repeated Tab.
    size_t previous_cursor; // Byte offset within previous_line.
} cli_completion_t;

/**
 * Generate logical matches for one command word or its first argument.
 *
 * @param ldr Borrowed loader, whose current symbols are inspected on each call.
 * @param line Complete borrowed input, including any suffix after the cursor.
 * @param start Byte offset of the raw word, including opening quotes/escapes.
 * @param end Cursor byte offset, at or after start and at most strlen(line).
 * @return Allocated NULL-terminated vector: common replacement at index zero,
 *         alternatives at indices 1 onward for ambiguous matches. A unique
 *         match has only index zero. Caller frees all strings and the vector.
 *         NULL means no matches or allocation failure. Input is never modified.
 */
char **cli_completion_matches(loader_t *ldr, const char *line, int start, int end);

/**
 * Forget a pending repeated Tab before another read or after editor teardown.
 *
 * @param state Initialized or zero-initialized state; loader binding is retained.
 */
void cli_completion_reset(cli_completion_t *state);

/**
 * Complete the current native editor word using CLI quoting and match rules.
 *
 * @param editor Borrowed native libedit instance.
 * @param state Completion state borrowing the stable loader object.
 * @return Libedit CC_REFRESH/CC_REDISPLAY, or CC_ERROR for no match/edit failure.
 */
unsigned char cli_completion_edit(EditLine *editor, cli_completion_t *state);

#endif

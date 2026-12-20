/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CLI_INTERNAL_EDITOR_H
#define CLI_INTERNAL_EDITOR_H

#include <wchar.h>

#include <histedit.h>

#include "cli/internal/completion.h"
#include "cli/internal/input.h"

typedef struct {
    EditLine *line;
    History *history;
    cli_completion_t completion;
    int input_fd;
    wchar_t escape_tail[2];
    size_t escape_tail_count;
} cli_editor_t;

/**
 * Create a libedit terminal editor with bounded recall and CLI completion.
 *
 * @param editor Zero-initialized caller-owned state, released with close().
 * @param input Borrowed terminal stream, never closed by the editor.
 * @param loader Stable loader object borrowed until close(), including reloads.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE after releasing partially created resources.
 */
int cli_editor_init(cli_editor_t *editor, FILE *input, loader_t *loader, err_t *err);

/**
 * Read and validate one terminal command, excluding the terminating newline.
 *
 * @param editor Initialized editor; cancelled edits are discarded before return.
 * @param buffer Caller-owned CLI_MAX_LINE_BYTES+1 bytes, written only on READY.
 * @param err Optional rejection/I/O/cancellation error output.
 * @return READY, EOF, REJECTED, or ERROR. No partial command is published.
 */
cli_input_result_t cli_editor_read(cli_editor_t *editor, char *buffer, err_t *err);

/**
 * Restore the terminal and release editor, recall, and completion resources.
 *
 * @param editor Initialized or zero-initialized state; repeated calls are safe.
 */
void cli_editor_close(cli_editor_t *editor);

#endif

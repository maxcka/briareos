/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CLI_INTERNAL_INPUT_H
#define CLI_INTERNAL_INPUT_H

#include <stddef.h>
#include <stdio.h>

#include "base/error.h"

#define CLI_MAX_ARGS 8
#define CLI_MAX_LINE_BYTES 4096

typedef enum {
    CLI_INPUT_ERROR = -1,
    CLI_INPUT_EOF,
    CLI_INPUT_READY,
    CLI_INPUT_REJECTED
} cli_input_result_t;

/**
 * Validate one complete input line before tokenization or history insertion.
 *
 * @param line Borrowed bytes, not including a newline terminator.
 * @param length Byte count; embedded NUL and lengths over CLI_MAX_LINE_BYTES fail.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE/ERR_BAD_INPUT without modifying input.
 */
int cli_validate_line(const char *line, size_t length, err_t *err);

/**
 * Read one bounded line, draining rejected input through newline or EOF.
 *
 * @param stream Caller-owned input stream, never closed here.
 * @param buffer Caller-owned CLI_MAX_LINE_BYTES+1 storage; use only on READY.
 * @param err Optional error output for rejected lines or input errors.
 * @return READY for a complete line (including a final line without newline),
 *         EOF if no bytes remain, REJECTED for overlong/NUL input, or ERROR
 *         with ERR_IO/ERR_BAD_INPUT/ERR_INTERRUPTED. Cancellation may leave the
 *         line partially consumed; the batch caller must exit without dispatch.
 */
cli_input_result_t cli_read_line(FILE *stream, char *buffer, err_t *err);

/**
 * Split one command in place, removing literal quotes and backslash escapes.
 *
 * Whitespace separates tokens outside quotes. Single quotes preserve all bytes;
 * elsewhere backslash quotes the next byte. Adjacent fragments form one token.
 * No expansion, substitution, comments, or command separators are interpreted.
 *
 * @param line Writable NUL-terminated input; may be modified on failure.
 * @param argv Caller-owned token slots borrowing line storage, not NULL-terminated.
 *             Slots may be partially modified on failure and must then be ignored.
 * @param capacity Number of slots, including the command itself.
 * @param argc Caller-owned token count, written only on success.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE/ERR_BAD_INPUT for malformed input or excess tokens.
 */
int cli_tokenize(char *line, char **argv, int capacity, int *argc, err_t *err);

#endif

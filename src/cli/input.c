/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <ctype.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>

#include "cli/internal/interrupt.h"
#include "cli/internal/input.h"

/**
 * Check the common terminal/stream command-byte limit and reject embedded NUL.
 *
 * @param line Borrowed input bytes, preserved on failure.
 * @param length Bytes excluding the newline terminator.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE with ERR_BAD_INPUT for invalid input.
 */
int cli_validate_line(const char *line, size_t length, err_t *err) {
    if (line == NULL) {
        err_set(err, ERR_BAD_INPUT, "missing command line");
        return FAILURE;
    }
    if (length > CLI_MAX_LINE_BYTES) {
        err_set(err, ERR_BAD_INPUT, "command exceeds %d bytes", CLI_MAX_LINE_BYTES);
        return FAILURE;
    }
    if (memchr(line, '\0', length) != NULL) {
        err_set(err, ERR_BAD_INPUT, "command contains a NUL byte");
        return FAILURE;
    }
    return SUCCESS;
}

/**
 * Read through one newline/EOF, storing a bounded prefix but never executing it.
 *
 * @param stream Caller-owned readable stream.
 * @param buffer Caller-owned CLI_MAX_LINE_BYTES+1 storage, valid only on READY.
 * @param err Optional error output.
 * @return READY, EOF, REJECTED, or ERROR; rejected lines are fully consumed.
 */
cli_input_result_t cli_read_line(FILE *stream, char *buffer, err_t *err) {
    if (stream == NULL || buffer == NULL) {
        err_set(err, ERR_BAD_INPUT, "missing command input stream or buffer");
        return CLI_INPUT_ERROR;
    }
    size_t length = 0;
    bool overlong = false;
    int c;
    while (true) {
        if (cli_interrupt_requested()) {
            err_set(err, ERR_INTERRUPTED, "command input cancelled");
            return CLI_INPUT_ERROR;
        }
        c = fgetc(stream);
        if (c == EOF || c == '\n')
            break;
        if (length < CLI_MAX_LINE_BYTES)
            buffer[length++] = (char)c;
        else
            overlong = true;
    }
    if (ferror(stream)) {
        errno_set(err, ERR_IO, "failed to read command input");
        return CLI_INPUT_ERROR;
    }
    if (c == EOF && length == 0 && !overlong)
        return CLI_INPUT_EOF;
    buffer[length] = '\0';
    if (overlong) {
        err_set(err, ERR_BAD_INPUT, "command exceeds %d bytes", CLI_MAX_LINE_BYTES);
        return CLI_INPUT_REJECTED;
    }
    if (cli_validate_line(buffer, length, err) != SUCCESS)
        return CLI_INPUT_REJECTED;
    return CLI_INPUT_READY;
}

/**
 * Decode one literal command into tokens without executing a partial prefix.
 *
 * @param line Mutable input, compacted in place and possibly modified on failure.
 * @param argv Borrowed-token output slots, valid only on success.
 * @param capacity Positive number of token slots, including the command.
 * @param argc Token count output, preserved on failure.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE with ERR_BAD_INPUT for invalid input/arguments.
 */
int cli_tokenize(char *line, char **argv, int capacity, int *argc, err_t *err) {
    if (line == NULL || argv == NULL || argc == NULL || capacity < 1) {
        err_set(err, ERR_BAD_INPUT, "missing command parser arguments");
        return FAILURE;
    }
    char *read = line;
    char *write = line;
    int count = 0;
    while (*read) {
        while (isspace((unsigned char)*read))
            read++;
        if (!*read)
            break;
        if (count == capacity) {
            err_set(err, ERR_BAD_INPUT, "too many command arguments (maximum %d tokens)", capacity);
            return FAILURE;
        }
        argv[count++] = write;
        char quote = '\0';
        while (*read) {
            char c = *read++;
            if (quote == '\'') {
                if (c == '\'')
                    quote = '\0';
                else
                    *write++ = c;
            } else if (c == '\\') {
                if (!*read) {
                    err_set(err, ERR_BAD_INPUT, "trailing escape in command");
                    return FAILURE;
                }
                *write++ = *read++;
            } else if (quote != '\0') {
                if (c == quote)
                    quote = '\0';
                else
                    *write++ = c;
            } else if (c == '\'' || c == '"') {
                quote = c;
            } else if (isspace((unsigned char)c)) {
                break; // Consume the delimiter before writing NUL into the compacted buffer.
            } else {
                *write++ = c;
            }
        }
        if (quote != '\0') {
            err_set(err, ERR_BAD_INPUT, "unterminated quote in command");
            return FAILURE;
        }
        *write++ = '\0';
    }
    *argc = count;
    return SUCCESS;
}

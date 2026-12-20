/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "base/internal/text.h"

/**
 * Recognize one printable ASCII byte or a complete non-control UTF-8 sequence.
 *
 * @param text Borrowed bytes, not necessarily NUL-terminated.
 * @param remaining Available bytes; must be positive.
 * @return Sequence length, or zero when the first byte must be escaped. Range
 *         checks exclude overlong encodings, surrogates, and values above U+10FFFF.
 */
static size_t safe_sequence(const unsigned char *text, size_t remaining) {
    unsigned char first = text[0];
    if (first >= 0x20 && first < 0x7f)
        return 1;
    size_t length;
    if (first >= 0xc2 && first <= 0xdf)
        length = 2;
    else if (first >= 0xe0 && first <= 0xef)
        length = 3;
    else if (first >= 0xf0 && first <= 0xf4)
        length = 4;
    else
        return 0;
    if (remaining < length)
        return 0;
    for (size_t i = 1; i < length; i++) {
        if (text[i] < 0x80 || text[i] > 0xbf)
            return 0;
    }
    // C1 controls U+0080..U+009F are unsafe even when encoded as valid UTF-8.
    if ((first == 0xc2 && text[1] < 0xa0) ||
        (first == 0xe0 && text[1] < 0xa0) ||
        (first == 0xed && text[1] > 0x9f) ||
        (first == 0xf0 && text[1] < 0x90) ||
        (first == 0xf4 && text[1] > 0x8f))
        return 0;
    return length;
}

size_t text_escaped_width(const char *text) {
    if (text == NULL)
        return 0;
    size_t length = strlen(text);
    size_t width = 0;
    for (size_t offset = 0; offset < length;) {
        size_t sequence = safe_sequence((const unsigned char *)text + offset, length - offset);
        size_t addition = sequence != 0 ? sequence : 4;
        if (addition > SIZE_MAX - width)
            return SIZE_MAX;
        width += addition;
        offset += sequence != 0 ? sequence : 1;
    }
    return width;
}

/**
 * Print a bounded byte range, sharing the same escaping rules as measurement.
 *
 * @param out Borrowed writable stream.
 * @param text Borrowed bytes; embedded NULs are data and are escaped.
 * @param length Available byte count, excluding any terminator.
 * @param ascii_only Whether every non-ASCII byte must be escaped.
 * @param err Optional stream error output.
 * @return SUCCESS or FAILURE/ERR_IO; earlier output is retained on failure.
 */
static int print_bytes(FILE *out, const char *text, size_t length, bool ascii_only, err_t *err) {
    static const char hex[] = "0123456789abcdef";
    for (size_t offset = 0; offset < length;) {
        unsigned char byte = (unsigned char)text[offset];
        size_t sequence = ascii_only && byte >= 0x80 ? 0 :
            safe_sequence((const unsigned char *)text + offset, length - offset);
        if (sequence != 0) {
            if (fwrite(text + offset, 1, sequence, out) != sequence)
                goto failed;
            offset += sequence;
        } else {
            char escaped[] = {'\\', 'x', hex[byte >> 4], hex[byte & 15]};
            if (fwrite(escaped, 1, sizeof(escaped), out) != sizeof(escaped))
                goto failed;
            offset++;
        }
    }
    if (!ferror(out))
        return SUCCESS;
failed:
    errno_set(err, ERR_IO, "failed to print escaped text");
    return FAILURE;
}

int text_fprint_escaped(FILE *out, const char *text, err_t *err) {
    if (out == NULL || text == NULL) {
        err_set(err, ERR_BAD_INPUT, "text and output stream are required");
        return FAILURE;
    }
    return print_bytes(out, text, strlen(text), false, err);
}

/**
 * Escape bytes for output that requires every character to occupy one cell.
 * @param out Borrowed stream.
 * @param text Borrowed byte range.
 * @param length Byte count.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE on invalid input or I/O.
 */
int text_fprint_ascii_escaped(FILE *out, const char *text, size_t length, err_t *err) {
    if (out == NULL || text == NULL) {
        err_set(err, ERR_BAD_INPUT, "text and output stream are required");
        return FAILURE;
    }
    return print_bytes(out, text, length, true, err);
}

int text_vfprint_escaped(FILE *out, const char *fmt, va_list args, err_t *err) {
    if (out == NULL || fmt == NULL) {
        err_set(err, ERR_BAD_INPUT, "format and output stream are required");
        return FAILURE;
    }
    char buffer[ERR_MSG_MAX];
    va_list copy;
    va_copy(copy, args);
    int length = vsnprintf(buffer, sizeof(buffer), fmt, copy);
    va_end(copy);
    if (length < 0) {
        err_set(err, ERR_BAD_INPUT, "failed to format diagnostic text");
        return FAILURE;
    }
    char *message = buffer;
    if ((size_t)length >= sizeof(buffer)) {
        message = malloc((size_t)length + 1);
        if (message == NULL) {
            errno_set(err, ERR_HEAP, "allocating diagnostic text");
            return FAILURE;
        }
        va_copy(copy, args);
        int written = vsnprintf(message, (size_t)length + 1, fmt, copy);
        va_end(copy);
        if (written != length) {
            free(message);
            err_set(err, ERR_BAD_INPUT, "diagnostic format length changed");
            return FAILURE;
        }
    }
    int result = print_bytes(out, message, (size_t)length, false, err);
    if (message != buffer)
        free(message);
    return result;
}

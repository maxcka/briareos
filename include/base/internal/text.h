/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef BASE_INTERNAL_TEXT_H
#define BASE_INTERNAL_TEXT_H

#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>

#include "base/error.h"

/**
 * Measure text after escaping terminal controls and invalid UTF-8 bytes.
 *
 * @param text Borrowed NUL-terminated string; NULL is treated as empty.
 * @return Output byte count, excluding NUL, or SIZE_MAX on overflow. This is
 *         a byte width for existing output alignment, not a terminal cell count.
 */
size_t text_escaped_width(const char *text);

/**
 * Print untrusted text as data, rendering unsafe bytes as literal \\xHH escapes.
 *
 * C0 controls, DEL, C1 controls, and malformed UTF-8 are escaped. Other valid
 * UTF-8 is preserved independently of the process locale. Original strings
 * are never changed; the display spelling is not an input escape syntax.
 *
 * @param out Borrowed destination stream, neither flushed nor closed.
 * @param text Borrowed NUL-terminated text; NULL is invalid.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE/ERR_BAD_INPUT/ERR_IO; output may be partial.
 */
int text_fprint_escaped(FILE *out, const char *text, err_t *err);

/**
 * Print an untrusted byte prefix as single-column ASCII, escaping other bytes.
 * @param out Borrowed destination stream.
 * @param text Borrowed bytes, which can include NUL.
 * @param length Number of available input bytes.
 * @param err Optional write diagnostic.
 * @return SUCCESS or FAILURE; writes may leave partial output.
 */
int text_fprint_ascii_escaped(FILE *out, const char *text, size_t length, err_t *err);

/**
 * Format a diagnostic and escape its complete contents before printing it.
 *
 * @param out Borrowed destination, neither flushed nor closed.
 * @param fmt Trusted printf format; text arguments may contain unsafe bytes.
 * @param args Borrowed argument list, copied before use and never consumed.
 * @param err Optional error output for formatting, allocation, or output failure.
 * @return SUCCESS or FAILURE. Long messages use temporary owned storage; embedded
 *         NULs are escaped too. Formatting/allocation failures produce no output.
 */
int text_vfprint_escaped(FILE *out, const char *fmt, va_list args, err_t *err);

#endif

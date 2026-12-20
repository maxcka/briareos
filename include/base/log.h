/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef LOG_H
#define LOG_H

#include "base/error.h"

#define LOG_CLI    "CLI"
#define LOG_LOADER "Loader"
#define LOG_A64    "A64"

typedef enum {
    /* Increasing severity; a threshold includes itself and higher levels. */
    LOG_DEBUG,
    LOG_INFO,
    LOG_ERROR
} log_level_t;

/**
 * Initialize logging to use stderr, preserving the current severity threshold.
 *
 * Logging initializes lazily; the process-wide default threshold is LOG_INFO.
 */
void log_init(void);

/**
 * Set the process-wide minimum severity emitted to stderr.
 *
 * @param level LOG_DEBUG, LOG_INFO, or LOG_ERROR; lower severities are suppressed.
 * @param err Optional error object populated for invalid levels.
 * @return SUCCESS, or FAILURE with ERR_BAD_INPUT, preserving the old threshold.
 */
int log_set_level(log_level_t level, err_t *err);

/**
 * Read the current process-wide minimum log severity.
 *
 * @return The configured threshold, initially LOG_INFO.
 */
log_level_t log_get_level(void);

/**
 * Write a formatted message when its severity meets the current threshold.
 *
 * Filtering affects logs only, not command output. Suppressed printf arguments
 * are still evaluated by C before this function is called.
 * Terminal controls and invalid UTF-8 bytes in the prefix and formatted message
 * are displayed as literal \\xHH escapes. A formatting/allocation failure prints
 * a fixed placeholder; logging does not modify the original error or arguments.
 *
 * @param level Severity of the message.
 * @param component Name of the component producing the message.
 * @param file Source filename associated with the message.
 * @param line Source line associated with the message.
 * @param fmt printf-style message.
 * @param ... Values referenced by fmt.
 */
void log_write(log_level_t level, const char *component, const char *file,
               int line, const char *fmt, ...);

/**
 * Log a populated error object at error severity.
 *
 * @param component Name of the component reporting the error.
 * @param err Error to log; NULL and success errors are ignored.
 */
void log_err(const char *component, const err_t *err);

/**
 * Write a debug message with the caller's source location.
 *
 * @param component Name of the component producing the message.
 * @param ... printf-style message and arguments.
 */
#define log_debug(component, ...) \
    log_write(LOG_DEBUG, component, __FILE__, __LINE__, __VA_ARGS__)

/**
 * Write an informational message with the caller's source location.
 *
 * @param component Name of the component producing the message.
 * @param ... printf-style message and arguments.
 */
#define log_info(component, ...) \
    log_write(LOG_INFO, component, __FILE__, __LINE__, __VA_ARGS__)

#endif

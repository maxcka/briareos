/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "base/log.h"

static FILE *log_stream;
static log_level_t minimum_level = LOG_INFO;

/**
 * Convert a log severity to its printable name.
 *
 * @param level Log severity to convert.
 * @return A static string naming the severity.
 */
static const char *log_level_str(log_level_t level) {
    switch (level) {
    case LOG_DEBUG:
        return "DEBUG";
    case LOG_INFO:
        return "INFO";
    case LOG_ERROR:
        return "ERROR";
    default:
        return "UNKNOWN";
    }
}

/** Initialize stderr logging without resetting the configured severity. */
void log_init(void) {
    log_stream = stderr;
}

/**
 * Set the process-wide minimum emitted severity.
 *
 * @param level Valid threshold from LOG_DEBUG through LOG_ERROR.
 * @param err Optional error output for invalid levels.
 * @return SUCCESS, or FAILURE with ERR_BAD_INPUT; failure preserves the level.
 */
int log_set_level(log_level_t level, err_t *err) {
    if (level < LOG_DEBUG || level > LOG_ERROR) {
        err_set(err, ERR_BAD_INPUT, "invalid log level %d", level);
        return FAILURE;
    }
    minimum_level = level;
    return SUCCESS;
}

/**
 * Return the current minimum severity without initializing the log stream.
 *
 * @return The process-wide threshold, initially LOG_INFO.
 */
log_level_t log_get_level(void) {
    return minimum_level;
}

/**
 * Write a log message using an existing variadic argument list.
 *
 * @param level Severity of the message.
 * @param component Name of the component producing the message.
 * @param file Source filename associated with the message.
 * @param line Source line associated with the message.
 * @param fmt printf-style message.
 * @param args Values referenced by fmt.
 */
static void log_vwrite(log_level_t level, const char *component,
                       const char *file, int line, const char *fmt,
                       va_list args) {
    if (level < minimum_level)
        return;
    if (!log_stream)
        log_init();

    fprintf(log_stream, "[%-5s] %s: %s:%d: ",
            log_level_str(level), component, file, line);
    vfprintf(log_stream, fmt, args);
    fputc('\n', log_stream);
    fflush(log_stream);
}

void log_write(log_level_t level, const char *component, const char *file,
               int line, const char *fmt, ...) {
    va_list args;

    va_start(args, fmt);
    log_vwrite(level, component, file, line, fmt, args);
    va_end(args);
}

void log_err(const char *component, const err_t *err) {
    if (!err || err->code == ERR_SUCCESS)
        return;

    if (err->sys_errno) {
        log_write(LOG_ERROR, component, err->file, err->line, "%s: %s",
                  err->msg, strerror(err->sys_errno));
    }
    else {
        log_write(LOG_ERROR, component, err->file, err->line, "%s", err->msg);
    }
}

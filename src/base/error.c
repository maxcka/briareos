/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <string.h>
#include <errno.h>
#include "base/error.h"

/**
 * Set a project error using an existing variadic argument list.
 *
 * @param err Error object to populate; may be NULL.
 * @param code Project error code.
 * @param file Source filename where the error occurred.
 * @param line Source line where the error occurred.
 * @param fmt printf-style error message.
 * @param vargs Values referenced by fmt.
 */
static void err_vset(err_t *err, err_code_t code, const char *file, int line,
                     const char *fmt, va_list vargs) {
    if (!err)
        return;

    err->code = code;
    err->sys_errno = 0;
    err->file = file;
    err->line = line;

    vsnprintf(err->msg, sizeof(err->msg), fmt, vargs);
}

/**
 * Set a system error using an existing variadic argument list.
 *
 * @param err Error object to populate; may be NULL.
 * @param code Project error code.
 * @param file Source filename where the error occurred.
 * @param line Source line where the error occurred.
 * @param fmt printf-style error message.
 * @param vargs Values referenced by fmt.
 */
static void errno_vset(err_t *err, err_code_t code, const char *file, int line,
                       const char *fmt, va_list vargs) {
    // prob unnecessary but safe
    int saved_errno = errno;

    err_vset(err, code, file, line, fmt, vargs);

    if (err)
        err->sys_errno = saved_errno;   
}

/**
 * Prepend context using an existing variadic argument list.
 *
 * @param err Error object to update; may be NULL.
 * @param fmt printf-style context message.
 * @param vargs Values referenced by fmt.
 */
static void err_vctx(err_t *err, const char *fmt, va_list vargs) {
    if (!err || err->code == 0)
        return;

    char orig_msg[ERR_MSG_MAX];
    snprintf(orig_msg, sizeof(orig_msg), "%s", err->msg);

    char ctx_buf[ERR_MSG_MAX];
    vsnprintf(ctx_buf, sizeof(ctx_buf), fmt, vargs);

    // ignore truncation warning from GCC. using snprintf and are aware of it
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wformat-truncation"
    snprintf(err->msg, sizeof(err->msg), "%s: %s", ctx_buf, orig_msg);
    #pragma GCC diagnostic pop

}

// set error message and code
void err_set_impl(err_t *err, err_code_t code, const char *file, int line, const char *fmt, ...) {
    va_list vargs;
    va_start(vargs, fmt);
    err_vset(err, code, file, line, fmt, vargs);
    va_end(vargs);
}

void errno_set_impl(err_t *err, err_code_t code, const char *file, int line, const char *fmt, ...) {
    va_list vargs;
    va_start(vargs, fmt);
    errno_vset(err, code, file, line, fmt, vargs);
    va_end(vargs);
}

// prepend to error message
void err_ctx(err_t *err, const char *fmt, ...) {
    va_list vargs;
    va_start(vargs, fmt);
    err_vctx(err, fmt, vargs);
    va_end(vargs);
}

// clear error message
void err_clear(err_t *err) {
    if (err == NULL)
        return;
    err->msg[0] = '\0';
    err->code = 0;
    err->sys_errno = 0;
    err->file = NULL;
    err->line = 0;
}

// return error code
int err_code(err_t *err) {
    return (err) ? err->code : 0;
}

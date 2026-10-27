/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ERROR_H
#define ERROR_H

#include <stdarg.h>

#define SUCCESS 0
#define FAILURE -1
#define ERR_MSG_MAX 512


typedef enum {
    ERR_SUCCESS = 0,
    ERR_IO,
    ERR_UNSUPP, // unsupported
    ERR_BAD_INPUT,
    ERR_BAD_PHDR, // bad program header
    ERR_HEAP,
    ERR_ELF_NOT_LOADED, // cli
    ERR_A64_UNALLOCATED,
    ERR_A64_UNPREDICTABLE,
    ERR_INTERNAL,
    ERR_BAD_SHDR, // malformed section or symbol metadata
    ERR_INTERRUPTED // cooperative CLI cancellation
} err_code_t;

typedef struct err {
    err_code_t code;
    int sys_errno;
    const char *file;
    int line;
    char msg[ERR_MSG_MAX];
} err_t;

/**
 * Set a project error and record the source location of the call.
 *
 * @param err Error object to populate; may be NULL.
 * @param code Project error code.
 * @param ... printf-style error message and arguments.
 */
#define err_set(err, code, ...) \
    err_set_impl(err, code, __FILE__, __LINE__, __VA_ARGS__)

/**
 * Set a system error and record errno and the source location of the call.
 *
 * @param err Error object to populate; may be NULL.
 * @param code Project error code.
 * @param ... printf-style error message and arguments.
 */
#define errno_set(err, code, ...) \
    errno_set_impl(err, code, __FILE__, __LINE__, __VA_ARGS__)

/**
 * Set a project error with an explicit source location.
 *
 * @param err Error object to populate; may be NULL.
 * @param code Project error code.
 * @param file Source filename where the error occurred.
 * @param line Source line where the error occurred.
 * @param fmt printf-style error message.
 * @param ... Values referenced by fmt.
 */
void err_set_impl(err_t *err, err_code_t code, const char *file, int line, const char *fmt, ...);

/**
 * Set a system error with an explicit source location and saved errno.
 *
 * @param err Error object to populate; may be NULL.
 * @param code Project error code.
 * @param file Source filename where the error occurred.
 * @param line Source line where the error occurred.
 * @param fmt printf-style error message.
 * @param ... Values referenced by fmt.
 */
void errno_set_impl(err_t *err, err_code_t code, const char *file, int line, const char *fmt, ...);

/**
 * Prepend context to an error that has already been set.
 *
 * @param err Error object to update; may be NULL.
 * @param fmt printf-style context message.
 * @param ... Values referenced by fmt.
 */
void err_ctx(err_t *err, const char *fmt, ...);

/**
 * Reset an error object to the success state.
 *
 * @param err Error object to clear; may be NULL.
 */
void err_clear(err_t *err);

/**
 * Get the code stored in an error object.
 *
 * @param err Error object to inspect; may be NULL.
 * @return The stored error code, or ERR_SUCCESS when err is NULL.
 */
int err_code(err_t *err);

#endif

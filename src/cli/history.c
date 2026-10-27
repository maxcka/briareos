/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <histedit.h>

#include "cli/internal/history.h"
#include "cli/internal/input.h"

typedef struct {
    char *lines[CLI_HISTORY_LIMIT];
    size_t count;
} history_entries_t;

/**
 * Test whether a line contains a command rather than just whitespace.
 *
 * @param line Borrowed NUL-terminated command text.
 * @return True for at least one non-whitespace byte.
 */
static bool has_command(const char *line) {
    while (*line != '\0') {
        if (!isspace((unsigned char)*line++))
            return true;
    }
    return false;
}

/**
 * Release a bounded disk snapshot independently of libedit's session history.
 *
 * @param entries Caller-owned collection; its strings are freed and count reset.
 */
static void clear_entries(history_entries_t *entries) {
    for (size_t i = 0; i < entries->count; i++)
        free(entries->lines[i]);
    entries->count = 0;
}

/**
 * Append one owned copy, evicting the oldest entry when the limit is reached.
 *
 * @param entries Caller-owned bounded collection.
 * @param line Borrowed text to copy.
 * @param err Optional allocation error output.
 * @return SUCCESS or FAILURE; allocation failure preserves the collection.
 */
static int push_entry(history_entries_t *entries, const char *line, err_t *err) {
    char *copy = strdup(line);
    if (copy == NULL) {
        errno_set(err, ERR_HEAP, "failed to allocate command history entry");
        return FAILURE;
    }
    if (entries->count == CLI_HISTORY_LIMIT) {
        free(entries->lines[0]);
        memmove(entries->lines, entries->lines + 1,
                (CLI_HISTORY_LIMIT - 1) * sizeof(entries->lines[0]));
        entries->count--;
    }
    entries->lines[entries->count++] = copy;
    return SUCCESS;
}

/**
 * Construct the user's history filename, ignoring a relative XDG state path.
 *
 * @param err Optional path/allocation error output.
 * @return Owned absolute filename, or NULL. No process environment is changed.
 */
static char *history_path(err_t *err) {
    const char *root = getenv("XDG_STATE_HOME");
    const char *suffix = "/briareos/history";
    if (root == NULL || root[0] != '/') {
        root = getenv("HOME");
        suffix = "/.local/state/briareos/history";
    }
    if (root == NULL || root[0] != '/') {
        err_set(err, ERR_BAD_INPUT, "command history needs an absolute XDG_STATE_HOME or HOME");
        return NULL;
    }
    char *path = NULL;
    if (asprintf(&path, "%s%s", root, suffix) == -1) {
        errno_set(err, ERR_HEAP, "failed to allocate command history path");
        return NULL;
    }
    return path;
}

/**
 * Create missing parent directories without changing existing permissions.
 *
 * @param path Owned absolute filename, temporarily split and restored in place.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE; directories already created are retained.
 */
static int make_directories(char *path, err_t *err) {
    for (char *p = path + 1; *p != '\0'; p++) {
        if (*p != '/')
            continue;
        *p = '\0';
        int result = mkdir(path, 0700);
        *p = '/';
        if (result == -1 && errno != EEXIST) {
            errno_set(err, ERR_IO, "failed to create command history directory");
            return FAILURE;
        }
    }
    return SUCCESS;
}

/**
 * Open a regular history/lock file without following a final symlink or FIFO.
 *
 * @param path Borrowed filename.
 * @param flags Open flags; O_CREAT uses private 0600 permissions.
 * @return Owned descriptor, or -1 with errno set. Missing files retain ENOENT.
 */
static int open_regular(const char *path, int flags) {
    int fd = open(path, flags | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600);
    if (fd == -1)
        return -1;
    struct stat metadata;
    if (fstat(fd, &metadata) == -1) {
        int cause = errno;
        close(fd);
        errno = cause;
        return -1;
    }
    if (!S_ISREG(metadata.st_mode)) {
        close(fd);
        errno = EINVAL;
        return -1;
    }
    return fd;
}

/**
 * Lock a stable companion file so atomic history replacements share one lock.
 *
 * @param path Borrowed history filename; the lock is path plus ".lock".
 * @param err Optional error output. SIGINT can interrupt a blocked lock wait.
 * @return Owned locked descriptor, or -1. Closing the descriptor releases it.
 */
static int lock_history(const char *path, err_t *err) {
    char *lock_path = NULL;
    if (asprintf(&lock_path, "%s.lock", path) == -1) {
        errno_set(err, ERR_HEAP, "failed to allocate command history lock path");
        return -1;
    }
    int fd = open_regular(lock_path, O_RDWR | O_CREAT);
    free(lock_path);
    if (fd == -1) {
        errno_set(err, ERR_IO, "failed to open command history lock");
        return -1;
    }
    if (flock(fd, LOCK_EX) == -1) {
        errno_set(err, ERR_IO, "failed to lock command history");
        close(fd);
        return -1;
    }
    return fd;
}

/**
 * Read a disk snapshot while retaining only the latest valid nonblank lines.
 *
 * @param path Borrowed filename; a missing file is an empty history.
 * @param entries Caller-owned collection, possibly partially filled on failure.
 * @param err Optional error output. Overlong/NUL lines are skipped, never recalled.
 * @return SUCCESS or FAILURE. Storage is bounded by the entry and command limits.
 */
static int load_entries(const char *path, history_entries_t *entries, err_t *err) {
    int fd = open_regular(path, O_RDONLY);
    if (fd == -1) {
        if (errno == ENOENT)
            return SUCCESS;
        errno_set(err, ERR_IO, "failed to read command history");
        return FAILURE;
    }
    FILE *input = fdopen(fd, "r");
    if (input == NULL) {
        errno_set(err, ERR_IO, "failed to open command history stream");
        close(fd);
        return FAILURE;
    }
    char line[CLI_MAX_LINE_BYTES + 1];
    int result = SUCCESS;
    while (true) {
        err_t line_error = {0};
        cli_input_result_t read = cli_read_line(input, line, &line_error);
        if (read == CLI_INPUT_EOF)
            break;
        if (read == CLI_INPUT_REJECTED)
            continue;
        if (read == CLI_INPUT_ERROR) {
            if (err != NULL)
                *err = line_error;
            err_ctx(err, "reading command history");
            result = FAILURE;
            break;
        }
        if (has_command(line) && push_entry(entries, line, err) != SUCCESS) {
            result = FAILURE;
            break;
        }
    }
    if (fclose(input) == EOF && result == SUCCESS) {
        errno_set(err, ERR_IO, "failed to close command history input");
        result = FAILURE;
    }
    return result;
}

/**
 * Replace history with a complete private snapshot, leaving the old file on error.
 *
 * @param path Borrowed destination; caller holds its companion lock.
 * @param entries Borrowed entries in oldest-to-newest order.
 * @param err Optional error output.
 * @return SUCCESS after rename, or FAILURE. An unfinished temporary file is removed.
 */
static int save_entries(const char *path, const history_entries_t *entries, err_t *err) {
    char *temporary = NULL;
    if (asprintf(&temporary, "%s.XXXXXX", path) == -1) {
        errno_set(err, ERR_HEAP, "failed to allocate command history temporary path");
        return FAILURE;
    }
    int result = FAILURE;
    int fd = mkstemp(temporary);
    if (fd == -1) {
        errno_set(err, ERR_IO, "failed to create command history temporary file");
        free(temporary);
        return FAILURE;
    }
    FILE *out = fdopen(fd, "w");
    if (out == NULL) {
        errno_set(err, ERR_IO, "failed to open command history output");
        close(fd);
        goto cleanup;
    }
    for (size_t i = 0; i < entries->count; i++)
        fprintf(out, "%s\n", entries->lines[i]);
    if (ferror(out) || fflush(out) == EOF || fsync(fd) == -1) {
        errno_set(err, ERR_IO, "failed to write command history");
        fclose(out);
        goto cleanup;
    }
    if (fclose(out) == EOF) {
        errno_set(err, ERR_IO, "failed to close command history output");
        goto cleanup;
    }
    if (rename(temporary, path) == -1)
        errno_set(err, ERR_IO, "failed to replace command history");
    else
        result = SUCCESS;
cleanup:
    if (result != SUCCESS)
        unlink(temporary);
    free(temporary);
    return result;
}

/**
 * Load any saved interactive commands into the editor-owned bounded recall.
 *
 * @param state Zero-initialized caller-owned session storage.
 * @param session Borrowed bounded libedit recall, alive until close().
 * @param err Optional error output; persistence errors are nonfatal to the CLI.
 * @return SUCCESS or FAILURE. Failure frees the path and disables disk access.
 */
int cli_history_init(cli_history_t *state, History *session, err_t *err) {
    state->session = session;
    state->path = history_path(err);
    if (state->path == NULL)
        return FAILURE;
    int result = make_directories(state->path, err);
    int lock = result == SUCCESS ? lock_history(state->path, err) : -1;
    history_entries_t entries = {0};
    if (lock == -1) {
        result = FAILURE;
    } else {
        result = load_entries(state->path, &entries, err);
        if (result == SUCCESS) {
            HistEvent event;
            for (size_t i = 0; i < entries.count; i++) {
                if (history(session, &event, H_ENTER, entries.lines[i]) < 0) {
                    err_set(err, ERR_INTERNAL, "failed to populate command recall");
                    result = FAILURE;
                    break;
                }
            }
        }
        close(lock);
    }
    clear_entries(&entries);
    if (result != SUCCESS) {
        free(state->path);
        state->path = NULL;
    }
    return result;
}

/**
 * Save one accepted command without replaying a stale session snapshot to disk.
 *
 * @param state Session history; a NULL path means in-memory recall only.
 * @param line Borrowed validated interactive command, not an executed result.
 * @param err Optional error output; save failure disables future disk attempts.
 * @return SUCCESS or FAILURE. libedit retains the line even if saving fails.
 */
int cli_history_add(cli_history_t *state, const char *line, err_t *err) {
    if (!has_command(line))
        return SUCCESS;
    HistEvent event;
    if (history(state->session, &event, H_ENTER, line) < 0) {
        err_set(err, ERR_INTERNAL, "failed to remember command line");
        return FAILURE;
    }
    if (state->path == NULL)
        return SUCCESS;
    int lock = lock_history(state->path, err);
    int result = FAILURE;
    history_entries_t entries = {0};
    if (lock != -1) {
        if (load_entries(state->path, &entries, err) == SUCCESS &&
            push_entry(&entries, line, err) == SUCCESS)
            result = save_entries(state->path, &entries, err);
        close(lock);
    }
    clear_entries(&entries);
    if (result != SUCCESS) {
        free(state->path);
        state->path = NULL;
    }
    return result;
}

/**
 * Release process-local history resources without changing the shared disk file.
 *
 * @param state Caller-owned state; repeated close calls are harmless.
 */
void cli_history_close(cli_history_t *state) {
    free(state->path);
    state->path = NULL;
    state->session = NULL;
}

/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include "cli/internal/interrupt.h"
#include "cli/internal/pager.h"

/**
 * Read dimensions from the terminal that will display the output.
 * @return Terminal rows and columns, with defaults for unavailable dimensions.
 */
static struct winsize terminal_size(void) {
    struct winsize size = {0};
    ioctl(STDOUT_FILENO, TIOCGWINSZ, &size);
    if (size.ws_row <= 1)
        size.ws_row = 24;
    if (size.ws_col == 0)
        size.ws_col = 80;
    return size;
}

size_t cli_pager_columns(bool interactive) {
    if (!interactive || !isatty(STDOUT_FILENO))
        return 80;
    return terminal_size().ws_col;
}

/**
 * Select direct stdout or a temporary capture for interactive terminal output.
 *
 * @param interactive Whether command input uses the interactive CLI.
 * @param err Optional error output for temporary-file creation failure.
 * @return Borrowed stdout for batch/redirected output, an owned temporary stream
 *         otherwise, or NULL on failure. Pass successful results to close().
 */
FILE *cli_pager_open(bool interactive, err_t *err) {
    if (!interactive || !isatty(STDOUT_FILENO))
        return stdout;
    FILE *out = tmpfile();
    if (out == NULL)
        errno_set(err, ERR_IO, "failed to capture command output");
    return out;
}

/**
 * Estimate whether captured text exceeds the screen, allowing for wrapped rows.
 *
 * Counting bytes conservatively overestimates multibyte names. less -F makes
 * the final decision for text. Diagrams contain only single-cell glyphs.
 *
 * @param input Rewound capture; advanced up to the first overflowing row.
 * @param mode Text or a UTF-8 diagram.
 * @return True if paging is useful. The caller checks read errors and rewinds.
 */
static bool exceeds_screen(FILE *input, cli_pager_mode_t mode) {
    struct winsize size = terminal_size();
    size_t rows = 0;
    size_t column = 0;
    int ch;
    while ((ch = fgetc(input)) != EOF) {
        if (ch == '\n') {
            rows++;
            column = 0;
        } else {
            // A leading UTF-8 byte accounts for the entire diagram cell.
            if (mode == CLI_PAGER_DIAGRAM && (ch & 0xc0) == 0x80)
                continue;
            if (column == size.ws_col) {
                // A resize may make earlier layout wider than the terminal.
                if (mode == CLI_PAGER_DIAGRAM)
                    return true;
                rows++;
                column = 0;
            }
            column++;
        }
        // Reserve one terminal row for the pager or the next CLI prompt.
        if (rows + (column != 0) >= size.ws_row)
            return true;
    }
    return false;
}

/**
 * Copy a rewound capture to stdout without changing command state.
 *
 * @param input Borrowed capture, consumed through EOF or failure.
 * @param err Optional error output. Earlier bytes may already be visible.
 * @return SUCCESS or FAILURE; stdout is flushed later by the command loop.
 */
static int print_capture(FILE *input, err_t *err) {
    char buffer[4096];
    size_t length;
    while ((length = fread(buffer, 1, sizeof(buffer), input)) != 0) {
        if (fwrite(buffer, 1, length, stdout) != length) {
            errno_set(err, ERR_IO, "failed to print command output");
            return FAILURE;
        }
    }
    if (ferror(input)) {
        errno_set(err, ERR_IO, "failed to read command output");
        return FAILURE;
    }
    return SUCCESS;
}

/**
 * Run less directly against a capture, then reap it before returning to libedit.
 *
 * Both processes remain in the terminal's foreground process group. SIGINT
 * cancels the viewer (-K); the parent forwards an interrupt received while
 * waiting, including signals sent directly to the CLI rather than its group.
 *
 * @param input Flushed, rewound capture; its descriptor becomes child stdin.
 * @param title Short caller-supplied title for the viewer status line.
 * @param mode Selects horizontal scrolling for diagram rows.
 * @param err Optional error output for process, pager, or fallback I/O failure.
 * @return SUCCESS after viewing/cancellation or an unavailable-pager fallback;
 *         FAILURE for other errors. This function does not close input.
 */
static int page_capture(FILE *input, const char *title, cli_pager_mode_t mode, err_t *err) {
    char prompt[128];
    int length = snprintf(prompt, sizeof(prompt),
                          "%s - Space/Enter forward, b back, / search, q quit", title);
    if (length < 0 || (size_t)length >= sizeof(prompt)) {
        err_set(err, ERR_BAD_INPUT, "pager title is too long");
        return FAILURE;
    }
    if (fflush(stdout) == EOF) {
        errno_set(err, ERR_IO, "failed to flush output before paging");
        return FAILURE;
    }
    pid_t child = fork();
    if (child == -1) {
        errno_set(err, ERR_IO, "failed to start output pager");
        return FAILURE;
    }
    if (child == 0) {
        // stdio may satisfy fseek from its read buffer. The viewer needs the
        // underlying descriptor at byte zero, independent of that buffer.
        if (dup2(fileno(input), STDIN_FILENO) == -1 ||
            lseek(STDIN_FILENO, 0, SEEK_SET) == -1)
            _exit(126);
        if (fileno(input) != STDIN_FILENO)
            close(fileno(input));
        // Keep viewer options predictable and avoid persistent search history.
        unsetenv("LESS");
        setenv("LESSHISTFILE", "-", 1);
        if (mode == CLI_PAGER_DIAGRAM) {
            // Match the encoding of the validated canvas in the viewer.
            unsetenv("LESSCHARDEF");
            setenv("LESSCHARSET", "utf-8", 1);
        }
        const char *view_option = mode == CLI_PAGER_DIAGRAM ? "-S" : "-F";
        execlp("less", "less", view_option, "-X", "-K", "-P",
               prompt, (char *)NULL);
        _exit(127);
    }
    int status;
    while (waitpid(child, &status, 0) == -1) {
        if (errno == EINTR) {
            if (cli_interrupt_requested())
                kill(child, SIGINT);
            continue;
        }
        errno_set(err, ERR_IO, "failed to wait for output pager");
        return FAILURE;
    }
    // less clears its status row on exit, leaving room for the CLI prompt.
    if (cli_interrupt_requested())
        return SUCCESS;
    if (WIFEXITED(status) && WEXITSTATUS(status) == 0)
        return SUCCESS;
    if (WIFEXITED(status) && WEXITSTATUS(status) == 127) {
        // exec failed: preserve access to the complete output without less.
        if (fseek(input, 0, SEEK_SET) == 0)
            return print_capture(input, err);
        errno_set(err, ERR_IO, "failed to rewind command output");
        return FAILURE;
    }
    err_set(err, ERR_IO, "output pager failed");
    return FAILURE;
}

/**
 * Present captured output and release its temporary file on every path.
 *
 * @param out Stream returned by open(); borrowed stdout is left open.
 * @param title Short non-NULL title such as "Help" or "Disassembly".
 * @param mode Text or a UTF-8 diagram.
 * @param err Optional presentation error output, independent of command errors.
 * @return SUCCESS or FAILURE. Quitting less closes the display successfully;
 *         command output generation has already finished.
 */
int cli_pager_close(FILE *out, const char *title, cli_pager_mode_t mode, err_t *err) {
    if (out == stdout)
        return SUCCESS;
    int result = FAILURE;
    if (fflush(out) == EOF || fseek(out, 0, SEEK_SET) != 0) {
        errno_set(err, ERR_IO, "failed to prepare command output");
    } else {
        bool page = exceeds_screen(out, mode);
        if (ferror(out) || fseek(out, 0, SEEK_SET) != 0)
            errno_set(err, ERR_IO, "failed to read command output");
        else if (mode == CLI_PAGER_DIAGRAM && cli_interrupt_requested())
            result = SUCCESS;
        else {
            page = page && !cli_interrupt_requested();
            result = page ? page_capture(out, title, mode, err) : print_capture(out, err);
        }
    }
    if (fclose(out) == EOF && result == SUCCESS) {
        errno_set(err, ERR_IO, "failed to close command output");
        result = FAILURE;
    }
    return result;
}

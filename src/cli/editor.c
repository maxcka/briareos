/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <poll.h>
#include <string.h>

#include "cli/internal/editor.h"
#include "cli/internal/history.h"
#include "cli/internal/interrupt.h"

/* Allow time for consecutive bytes of a key without blocking on bare Escape. */
#define ESCAPE_WAIT_MS 50

/**
 * Check for input that could continue a terminal Escape sequence.
 *
 * @param fd Borrowed terminal input descriptor.
 * @return True if input becomes available within ESCAPE_WAIT_MS milliseconds.
 */
static bool editor_escape_input_ready(int fd) {
    struct pollfd input = {.fd = fd, .events = POLLIN};
    return poll(&input, 1, ESCAPE_WAIT_MS) > 0 && (input.revents & POLLIN);
}

/**
 * Translate Right Arrow into the Emacs forward-character key (Ctrl-F).
 *
 * Incremental search reads characters before libedit checks key sequences.
 * Escape ends the search, leaving the arrow's trailing characters to be
 * inserted into the command. Ctrl-F ends the search and advances the cursor.
 * The same key moves one character during ordinary editing.
 *
 * @param line Native editor borrowing cli_editor_t as client data.
 * @param key Output character, valid when the result is 1.
 * @return 1 for a character, 0 for EOF, or -1 for a read error.
 */
static int editor_read_key(EditLine *line, wchar_t *key) {
    cli_editor_t *editor = NULL;
    el_get(line, EL_CLIENTDATA, &editor);
    if (editor->escape_tail_count != 0) {
        *key = editor->escape_tail[0];
        editor->escape_tail[0] = editor->escape_tail[1];
        editor->escape_tail_count--;
        return 1;
    }

    /* Use libedit's reader for multibyte characters and terminal errors.
     * Restoring it temporarily makes el_wgetc() call that reader directly. */
    el_wset(line, EL_GETCFN, (el_rfunc_t)EL_BUILTIN_GETCFN);
    int result = el_wgetc(line, key);
    if (result == 1 && *key == L'\x1b' && editor_escape_input_ready(editor->input_fd) &&
        el_wgetc(line, &editor->escape_tail[0]) == 1) {
        /* Replay lookahead in order unless it completes a Right Arrow key. */
        editor->escape_tail_count = 1;
        if ((editor->escape_tail[0] == L'[' || editor->escape_tail[0] == L'O') &&
            editor_escape_input_ready(editor->input_fd) &&
            el_wgetc(line, &editor->escape_tail[1]) == 1) {
            if (editor->escape_tail[1] == L'C') {
                *key = L'\x06';
                editor->escape_tail_count = 0;
            } else {
                editor->escape_tail_count = 2;
            }
        }
    }
    el_wset(line, EL_GETCFN, editor_read_key);
    return result;
}

/**
 * Supply the fixed prompt without allocating or transferring ownership.
 *
 * @param line Libedit instance requesting its prompt.
 * @return Static prompt text, borrowed by libedit.
 */
static char *editor_prompt(EditLine *line) {
    (void)line;
    return "> ";
}

/**
 * Adapt libedit's key callback to the CLI completion state.
 *
 * @param line Native editor borrowing cli_editor_t as client data.
 * @param key Invoking Tab key.
 * @return Libedit completion refresh/error result.
 */
static unsigned char editor_complete(EditLine *line, int key) {
    (void)key;
    cli_editor_t *editor = NULL;
    el_get(line, EL_CLIENTDATA, &editor);
    return cli_completion_edit(line, &editor->completion);
}

/**
 * Recall the oldest retained command using the existing Escape-< binding.
 *
 * @param line Native editor borrowing cli_editor_t as client data.
 * @param key Invoking key.
 * @return CC_REFRESH after replacement, or CC_ERROR for an empty history.
 */
static unsigned char editor_oldest(EditLine *line, int key) {
    (void)key;
    cli_editor_t *editor = NULL;
    el_get(line, EL_CLIENTDATA, &editor);
    HistEvent event;
    if (history(editor->history, &event, H_LAST) < 0 || el_replacestr(line, event.str) < 0)
        return CC_ERROR;
    return CC_REFRESH;
}

/**
 * Initialize native libedit editing, bounded history, and CLI key bindings.
 *
 * @param editor Zero-initialized caller-owned state, released with close().
 * @param input Borrowed terminal input stream, never closed here.
 * @param loader Stable loader object borrowed for completion until close().
 * @param err Optional allocation/configuration error output.
 * @return SUCCESS, or FAILURE after releasing all partial resources.
 */
int cli_editor_init(cli_editor_t *editor, FILE *input, loader_t *loader, err_t *err) {
    editor->line = el_init("briareos", input, stdout, stderr);
    editor->history = history_init();
    if (editor->line == NULL || editor->history == NULL) {
        err_set(err, ERR_HEAP, "failed to allocate libedit editor/history");
        goto failed;
    }
    editor->completion.loader = loader;
    editor->input_fd = fileno(input);
    HistEvent event;
    /* Keep duplicate commands: the on-disk and recalled histories share a limit. */
    if (history(editor->history, &event, H_SETSIZE, CLI_HISTORY_LIMIT) < 0 ||
        el_set(editor->line, EL_EDITOR, "emacs") < 0 ||
        el_set(editor->line, EL_PROMPT, editor_prompt) < 0 ||
        el_set(editor->line, EL_HIST, history, editor->history) < 0 ||
        el_set(editor->line, EL_SIGNAL, 0) < 0 ||
        el_set(editor->line, EL_SAFEREAD, 0) < 0 ||
        el_set(editor->line, EL_BIND, "^R", "em-inc-search-prev", NULL) < 0 ||
        /* Ctrl-arrow sequences used by xterm-compatible and rxvt terminals. */
        el_set(editor->line, EL_BIND, "^[[1;5D", "ed-prev-word", NULL) < 0 ||
        el_set(editor->line, EL_BIND, "^[[1;5C", "em-next-word", NULL) < 0 ||
        el_set(editor->line, EL_BIND, "^[Od", "ed-prev-word", NULL) < 0 ||
        el_set(editor->line, EL_BIND, "^[Oc", "em-next-word", NULL) < 0 ||
        el_set(editor->line, EL_CLIENTDATA, editor) < 0 ||
        el_wset(editor->line, EL_GETCFN, editor_read_key) < 0 ||
        el_set(editor->line, EL_ADDFN, "cli-oldest", "recall oldest command", editor_oldest) < 0 ||
        el_set(editor->line, EL_BIND, "^[<", "cli-oldest", NULL) < 0 ||
        el_set(editor->line, EL_ADDFN, "cli-complete", "complete a CLI word", editor_complete) < 0 ||
        el_set(editor->line, EL_BIND, "^I", "cli-complete", NULL) < 0) {
        err_set(err, ERR_INTERNAL, "failed to configure libedit editor");
        goto failed;
    }
    /* EL_SIGNAL=0 preserves our SIGINT handler. EL_SAFEREAD=0 lets EINTR return
     * to main instead of swallowing cancellation and waiting for another byte.
     * No personal editrc is sourced, so CLI bindings and quoting stay predictable. */
    return SUCCESS;

failed:
    cli_editor_close(editor);
    return FAILURE;
}

/**
 * Read a complete terminal command and validate its byte count before copying.
 *
 * @param editor Initialized native editor, reset on cancellation/read errors.
 * @param buffer Caller-owned CLI_MAX_LINE_BYTES+1 bytes, written only on READY.
 * @param err Optional rejection/I/O/cancellation error output.
 * @return READY, EOF, REJECTED, or ERROR. Libedit owns the temporary read result;
 *         a cancelled or rejected edit never publishes a command prefix.
 */
cli_input_result_t cli_editor_read(cli_editor_t *editor, char *buffer, err_t *err) {
    cli_completion_reset(&editor->completion);
    el_resize(editor->line);
    int count = 0;
    const char *line = el_gets(editor->line, &count);
    if (cli_interrupt_requested()) {
        editor->escape_tail_count = 0;
        el_reset(editor->line);
        err_set(err, ERR_INTERRUPTED, "command input cancelled");
        return CLI_INPUT_ERROR;
    }
    if (count < 0) {
        errno_set(err, ERR_IO, "failed to read command input");
        editor->escape_tail_count = 0;
        el_reset(editor->line);
        return CLI_INPUT_ERROR;
    }
    if (line == NULL || count == 0) {
        putchar('\n');
        return CLI_INPUT_EOF;
    }
    size_t length = (size_t)count;
    if (line[length - 1] == '\n')
        length--;
    if (cli_validate_line(line, length, err) != SUCCESS)
        return CLI_INPUT_REJECTED;
    memcpy(buffer, line, length);
    buffer[length] = '\0';
    return CLI_INPUT_READY;
}

/**
 * Restore terminal settings and release editor, history, and completion storage.
 *
 * @param editor Initialized or zero-initialized state, safe to close repeatedly.
 */
void cli_editor_close(cli_editor_t *editor) {
    if (editor->line != NULL)
        el_end(editor->line);
    if (editor->history != NULL)
        history_end(editor->history);
    cli_completion_reset(&editor->completion);
    editor->line = NULL;
    editor->history = NULL;
    editor->completion.loader = NULL;
    editor->escape_tail_count = 0;
}

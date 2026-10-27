/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "cli/internal/interrupt.h"
#include "cli/internal/splash.h"

/* Each row contains 60 terminal cells: ASCII spaces or three-byte UTF-8 glyphs.
 * Keep glyph boundaries intact when sampling compressed or mirrored frames. */
#define LOGO_COLUMNS 60
static const char *const logo[] = {
    "██████╗ ██████╗ ██╗ █████╗ ██████╗ ███████╗ ██████╗ ███████╗",
    "██╔══██╗██╔══██╗██║██╔══██╗██╔══██╗██╔════╝██╔═══██╗██╔════╝",
    "██████╔╝██████╔╝██║███████║██████╔╝█████╗  ██║   ██║███████╗",
    "██╔══██╗██╔══██╗██║██╔══██║██╔══██╗██╔══╝  ██║   ██║╚════██║",
    "██████╔╝██║  ██║██║██║  ██║██║  ██║███████╗╚██████╔╝███████║",
    "╚═════╝ ╚═╝  ╚═╝╚═╝╚═╝  ╚═╝╚═╝  ╚═╝╚══════╝ ╚═════╝ ╚══════╝"
};
#define LOGO_ROWS (sizeof(logo) / sizeof(logo[0]))

/* A 16-cell tile repeats without a seam. The fourth row's horizontal stroke
 * joins the first cell of the following tile, completing the bottom turn. */
#define KEY_PERIOD 16
#define KEY_GAP 3
#define KEY_ROWS 6
static const char *const key_pattern[] = {
    "█▀▀▀▀▀▀▀▀▀▀▀█   ",
    "█   █▀▀▀█   █   ",
    "█   █   ▀▀▀▀▀   ",
    "▀   ▀▀▀▀▀▀▀▀▀▀▀▀"
};

/* Projected widths for 0..360 degrees in 15-degree steps. Negative values
 * show the mirrored back. Twenty-four 30 ms intervals make one 0.72 s turn. */
static const int projections[] = {
    100, 97, 87, 71, 50, 26, 2, -26, -50, -71, -87, -97, -100,
    -97, -87, -71, -50, -26, -2, 26, 50, 71, 87, 97, 100
};

/**
 * Append one row of the Greek key in the space to the logo's right.
 *
 * @param out Borrowed output stream, not flushed here.
 * @param row Artwork row: top border, four motif rows, bottom border.
 * @param written_columns Terminal cells already printed in this row.
 * @param key_columns Visible key width in cells; zero omits it and its padding.
 * @param phase Horizontal displacement in cells, wrapping every 16 frames.
 * @return SUCCESS or FAILURE. Sampling whole glyphs keeps valid UTF-8 even when
 *         the right edge clips a tile; borders remain stationary.
 */
static int print_key_row(FILE *out, size_t row, int written_columns,
                         int key_columns, size_t phase) {
    if (key_columns == 0)
        return SUCCESS;
    for (int column = written_columns; column < LOGO_COLUMNS + KEY_GAP; column++)
        fputc(' ', out);

    const char *cells[KEY_PERIOD];
    if (row >= 1 && row < KEY_ROWS - 1) {
        const char *glyph = key_pattern[row - 1];
        for (int column = 0; column < KEY_PERIOD; column++) {
            cells[column] = glyph;
            glyph += *glyph == ' ' ? 1 : 3;
        }
    }
    for (int column = 0; column < key_columns; column++) {
        const char *glyph;
        if (row == 0 || row == KEY_ROWS - 1)
            glyph = "▀";
        else {
            int source = (column + KEY_PERIOD - (int)(phase % KEY_PERIOD)) % KEY_PERIOD;
            glyph = cells[source];
        }
        size_t length = *glyph == ' ' ? 1 : 3;
        if (fwrite(glyph, 1, length, out) != length)
            return FAILURE;
    }
    return ferror(out) ? FAILURE : SUCCESS;
}

/**
 * Print the initial artwork with no animation controls or timing delay.
 *
 * @param out Borrowed output stream; not flushed here.
 * @param key_columns Greek key width in cells, or zero for the original logo.
 * @return SUCCESS or FAILURE; the caller supplies the output error context.
 */
static int print_static(FILE *out, int key_columns) {
    for (size_t row = 0; row < LOGO_ROWS; row++) {
        if (fputs(logo[row], out) == EOF ||
            print_key_row(out, row, LOGO_COLUMNS, key_columns, 0) != SUCCESS ||
            fputc('\n', out) == EOF)
            return FAILURE;
    }
    return SUCCESS;
}

/**
 * Check that cursor movement cannot wrap the artwork or leave the screen.
 *
 * @param out Borrowed output, which must be a terminal for animation.
 * @param saved Caller-owned output for terminal settings, used only on true.
 * @param key_columns Caller-owned width output, used only on true. A full tile,
 *                    three-cell gap, and unused rightmost column must fit.
 * @return True for a non-dumb terminal with enough columns and rows and readable
 *         attributes. Unknown sizes and redirected output use the static logo.
 */
static bool can_animate(FILE *out, struct termios *saved, int *key_columns) {
    const char *term = getenv("TERM");
    struct winsize size = {0};
    bool supported = isatty(fileno(out)) && term != NULL && term[0] != '\0' &&
        strcmp(term, "dumb") != 0 &&
        ioctl(fileno(out), TIOCGWINSZ, &size) == 0 &&
        size.ws_col > LOGO_COLUMNS && size.ws_row > LOGO_ROWS &&
        tcgetattr(fileno(out), saved) == 0;
    if (!supported)
        return false;
    // Leave the last column unused to avoid terminal autowrap. The key and logo
    // share six rows, so only the available width can exclude the ornament.
    int available = (int)size.ws_col - LOGO_COLUMNS - KEY_GAP - 1;
    *key_columns = available >= KEY_PERIOD ? available : 0;
    return true;
}

/**
 * Check for an advertised extended palette and the user's color preference.
 *
 * @return True for 256-color or true-color terminals unless NO_COLOR is nonempty.
 *         Called only after the terminal has passed the animation checks.
 */
static bool can_light(void) {
    const char *no_color = getenv("NO_COLOR");
    const char *term = getenv("TERM");
    const char *color_term = getenv("COLORTERM");
    if (no_color != NULL && no_color[0] != '\0')
        return false;
    return (term != NULL && strstr(term, "256color") != NULL) ||
        (color_term != NULL && (strcmp(color_term, "truecolor") == 0 ||
                                strcmp(color_term, "24bit") == 0));
}

/**
 * Wait between frames, allowing Ctrl-C to end the animation promptly.
 *
 * @param nanoseconds Frame delay in nanoseconds, less than one second.
 * @return SUCCESS on completion or cancellation, FAILURE on another sleep error.
 *         The caller checks the pending interrupt before drawing another frame.
 */
static int pause_frame(long nanoseconds) {
    struct timespec remaining = {.tv_nsec = nanoseconds};
    while (nanosleep(&remaining, &remaining) == -1) {
        if (errno == EINTR && !cli_interrupt_requested())
            continue;
        if (cli_interrupt_requested())
            return SUCCESS;
        return FAILURE;
    }
    return SUCCESS;
}

/**
 * Reflect the corner shape of a built-in UTF-8 glyph for the logo's back face.
 *
 * @param glyph Borrowed pointer to one glyph in a logo row, not NUL-terminated.
 * @return Borrowed reflected glyph, or the original space/block/straight line.
 */
static const char *mirror_glyph(const char *glyph) {
    if (strncmp(glyph, "╔", 3) == 0)
        return "╗";
    if (strncmp(glyph, "╗", 3) == 0)
        return "╔";
    if (strncmp(glyph, "╚", 3) == 0)
        return "╝";
    if (strncmp(glyph, "╝", 3) == 0)
        return "╚";
    return glyph;
}

/**
 * Redraw one projected logo frame and the key in the reserved rows above it.
 *
 * @param out Borrowed terminal stream, flushed after drawing.
 * @param projection Signed percentage of the full width; negative mirrors it.
 * @param key_columns Greek key width in cells, or zero to omit it.
 * @param phase Horizontal displacement of the key motif in terminal cells.
 * @return SUCCESS or FAILURE. Full-glyph sampling preserves valid UTF-8. The
 *         cursor returns below the artwork, ready for another frame or a prompt.
 */
static int print_frame(FILE *out, int projection, int key_columns, size_t phase) {
    bool mirrored = projection < 0;
    int width = LOGO_COLUMNS * abs(projection) / 100;
    if (width < 1)
        width = 1;
    int margin = (LOGO_COLUMNS - width) / 2;
    fprintf(out, "\033[%zuA", LOGO_ROWS);
    for (size_t row = 0; row < LOGO_ROWS; row++) {
        fputs("\r\033[2K", out);
        const char *cells[LOGO_COLUMNS];
        const char *p = logo[row];
        for (size_t column = 0; column < LOGO_COLUMNS; column++) {
            cells[column] = p;
            p += *p == ' ' ? 1 : 3;
        }
        for (int column = 0; column < margin; column++)
            fputc(' ', out);
        for (int column = 0; column < width; column++) {
            int source = column * LOGO_COLUMNS / width;
            if (mirrored)
                source = LOGO_COLUMNS - 1 - source;
            const char *glyph = width == 1 ? "║" : cells[source];
            if (mirrored)
                glyph = mirror_glyph(glyph);
            size_t length = *glyph == ' ' ? 1 : 3;
            if (fwrite(glyph, 1, length, out) != length)
                return FAILURE;
        }
        if (print_key_row(out, row, margin + width, key_columns, phase) != SUCCESS)
            return FAILURE;
        fputc('\n', out);
    }
    return ferror(out) || fflush(out) == EOF ? FAILURE : SUCCESS;
}

/**
 * Redraw the stationary front face with a narrow white highlight.
 *
 * @param out Borrowed terminal stream supporting the 256-color palette.
 * @param center Highlight center in terminal columns; may lie outside the logo.
 * @param key_columns Greek key width in cells, or zero to omit it.
 * @param phase Horizontal displacement of the uncolored key motif in cells.
 * @return SUCCESS or FAILURE. Rows end with the default foreground restored.
 *         Only glyphs within six columns of the light receive a foreground color;
 *         the remaining glyphs, spaces, and background retain their normal look.
 */
static int print_light_frame(FILE *out, int center, int key_columns, size_t phase) {
    fprintf(out, "\033[%zuA", LOGO_ROWS);
    for (size_t row = 0; row < LOGO_ROWS; row++) {
        const char *glyph = logo[row];
        int previous_color = -1;
        fputs("\r\033[2K", out);
        for (int column = 0; column < LOGO_COLUMNS; column++) {
            size_t length = *glyph == ' ' ? 1 : 3;
            if (*glyph != ' ') {
                // Color only the six-cell falloff around the white center.
                // Restore the default foreground as soon as the band passes.
                int distance = abs(column - center);
                int color = -1;
                if (distance <= 1)
                    color = 231;
                else if (distance <= 6)
                    color = 255 - distance;
                if (color != previous_color) {
                    if (color == -1)
                        fputs("\033[39m", out);
                    else
                        fprintf(out, "\033[38;5;%dm", color);
                    previous_color = color;
                }
            }
            if (fwrite(glyph, 1, length, out) != length)
                return FAILURE;
            glyph += length;
        }
        fputs("\033[39m", out);
        if (print_key_row(out, row, LOGO_COLUMNS, key_columns, phase) != SUCCESS)
            return FAILURE;
        fputc('\n', out);
    }
    return ferror(out) || fflush(out) == EOF ? FAILURE : SUCCESS;
}

/**
 * Sweep a highlight left to right after the spin has reached its front face.
 *
 * @param out Borrowed terminal stream supporting the extended palette.
 * @param key_columns Greek key width in cells, or zero to omit it.
 * @param phase Caller-owned motif displacement, advanced for each frame.
 * @return SUCCESS or FAILURE. Cancellation leaves the interrupt pending; the
 *         caller redraws the normal uncolored logo before restoring the terminal.
 */
static int print_light_sweep(FILE *out, int key_columns, size_t *phase) {
    // Start and finish beyond the edges so the entire band enters and leaves.
    for (int center = -6; center <= LOGO_COLUMNS + 6; center += 3) {
        if (cli_interrupt_requested())
            return SUCCESS;
        if (pause_frame(20000000) != SUCCESS)
            return FAILURE;
        if (cli_interrupt_requested())
            return SUCCESS;
        *phase += 1;
        if (print_light_frame(out, center, key_columns, *phase) != SUCCESS)
            return FAILURE;
    }
    *phase += 1;
    return print_frame(out, 100, key_columns, *phase);
}

/**
 * Restore foreground, terminal echo, and cursor after drawing, even on failure.
 *
 * @param out Borrowed terminal output.
 * @param saved Original terminal attributes, restored without dropping input.
 * @return SUCCESS or FAILURE. Raw writes bypass an already-failed stdio stream;
 *         EINTR retries are necessary to finish restoration after Ctrl-C.
 */
static int restore_terminal(FILE *out, const struct termios *saved) {
    const char visible[] = "\033[39m\033[?25h";
    size_t position = 0;
    int result = SUCCESS;
    while (position < sizeof(visible) - 1) {
        ssize_t written = write(fileno(out), visible + position,
                                sizeof(visible) - 1 - position);
        if (written > 0)
            position += (size_t)written;
        else if (written == -1 && errno == EINTR)
            continue;
        else {
            result = FAILURE;
            break;
        }
    }
    while (tcsetattr(fileno(out), TCSANOW, saved) == -1) {
        if (errno == EINTR)
            continue;
        return FAILURE;
    }
    return result;
}

/**
 * Spin the startup logo, sweep light across it, and leave it above the prompt.
 *
 * @param out Borrowed output; animation flushes frames but never closes it.
 * @param err Optional error output, including restoration failures.
 * @return SUCCESS or FAILURE. Unsupported terminals retain static output. SIGINT
 *         skips remaining frames and stays pending for normal command-loop recovery.
 */
int cli_print_splash(FILE *out, err_t *err) {
    if (out == NULL) {
        err_set(err, ERR_BAD_INPUT, "missing splash output stream");
        return FAILURE;
    }
    struct termios saved;
    int key_columns = 0;
    size_t phase = 0;
    if (!can_animate(out, &saved, &key_columns)) {
        if (print_static(out, 0) == SUCCESS)
            return SUCCESS;
        errno_set(err, ERR_IO, "failed to print startup logo");
        return FAILURE;
    }
    // Suppress input echo during redraws, retaining canonical input and signals.
    // Typed commands remain queued until libedit receives them after startup.
    struct termios quiet = saved;
    quiet.c_lflag &= ~(ECHO | ECHONL);
    int changed;
    do {
        changed = tcsetattr(fileno(out), TCSANOW, &quiet);
    } while (changed == -1 && errno == EINTR);
    if (changed == -1) {
        if (print_static(out, 0) == SUCCESS)
            return SUCCESS;
        errno_set(err, ERR_IO, "failed to print startup logo");
        return FAILURE;
    }
    int result = FAILURE;
    if (print_static(out, key_columns) != SUCCESS ||
        fputs("\033[?25l", out) == EOF || fflush(out) == EOF)
        goto finish;
    for (size_t frame = 1; frame < sizeof(projections) / sizeof(projections[0]); frame++) {
        if (cli_interrupt_requested())
            break;
        if (pause_frame(30000000) != SUCCESS)
            goto finish;
        if (cli_interrupt_requested())
            break;
        if (print_frame(out, projections[frame], key_columns, ++phase) != SUCCESS)
            goto finish;
    }
    if (!cli_interrupt_requested() && can_light() &&
        print_light_sweep(out, key_columns, &phase) != SUCCESS)
        goto finish;
    result = SUCCESS;
finish:
    if (result != SUCCESS && errno == EINTR && cli_interrupt_requested()) {
        clearerr(out);
        result = SUCCESS;
    }
    // Cancellation in either phase still ends on the uncolored front face.
    if (cli_interrupt_requested() && result == SUCCESS) {
        if (fputs("\033[39m", out) == EOF)
            result = FAILURE;
        else
            result = print_frame(out, 100, key_columns, phase);
    }
    if (result != SUCCESS)
        errno_set(err, ERR_IO, "failed to animate startup logo");
    if (restore_terminal(out, &saved) != SUCCESS && result == SUCCESS) {
        errno_set(err, ERR_IO, "failed to restore terminal after startup logo");
        result = FAILURE;
    }
    return result;
}

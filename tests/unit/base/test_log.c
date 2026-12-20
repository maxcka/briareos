#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "base/log.h"

/**
 * Capture real stderr and verify default/changed thresholds across logging paths.
 *
 * @return Zero after all assertions pass and stderr has been restored.
 */
int main(void) {
    assert(log_get_level() == LOG_INFO);
    FILE *capture = tmpfile();
    assert(capture != NULL);
    assert(fflush(stderr) == 0);
    int saved_stderr = dup(STDERR_FILENO);
    assert(saved_stderr >= 0);
    assert(dup2(fileno(capture), STDERR_FILENO) == STDERR_FILENO);

    // The first message initializes logging lazily with the default threshold.
    log_debug(LOG_CLI, "hidden default debug");
    log_info(LOG_CLI, "visible default info %d", 42);
    err_t error;
    err_clear(&error);
    err_set(&error, ERR_BAD_INPUT, "visible default error");
    log_err(LOG_CLI, &error);

    assert(log_set_level(LOG_DEBUG, NULL) == SUCCESS);
    log_init(); // Explicit initialization must preserve the selected threshold.
    assert(log_get_level() == LOG_DEBUG);
    log_debug(LOG_LOADER, "visible enabled debug %s", "message");
    log_info(LOG_LOADER, "visible enabled info");
    log_write(LOG_ERROR, LOG_LOADER, __FILE__, __LINE__, "visible enabled error");

    assert(log_set_level(LOG_ERROR, NULL) == SUCCESS);
    log_debug(LOG_CLI, "hidden error-level debug");
    log_info(LOG_CLI, "hidden error-level info");
    err_set(&error, ERR_BAD_INPUT, "visible error-level error");
    log_err(LOG_CLI, &error);
    log_err(LOG_CLI, NULL);
    err_clear(&error);
    log_err(LOG_CLI, &error);

    const log_level_t invalid_levels[] = {
        (log_level_t)-1,
        (log_level_t)(LOG_ERROR + 1)
    };
    for (size_t i = 0; i < sizeof(invalid_levels) / sizeof(invalid_levels[0]); i++) {
        err_clear(&error);
        assert(log_set_level(invalid_levels[i], &error) == FAILURE);
        assert(error.code == ERR_BAD_INPUT && log_get_level() == LOG_ERROR);
        assert(log_set_level(invalid_levels[i], NULL) == FAILURE);
        assert(log_get_level() == LOG_ERROR);
    }
    assert(log_set_level(LOG_INFO, NULL) == SUCCESS);
    log_debug(LOG_CLI, "hidden restored debug");
    log_info(LOG_CLI, "visible restored info");

    assert(fflush(stderr) == 0);
    assert(dup2(saved_stderr, STDERR_FILENO) == STDERR_FILENO);
    assert(close(saved_stderr) == 0);
    rewind(capture);
    char output[4096];
    size_t size = fread(output, 1, sizeof(output) - 1, capture);
    assert(!ferror(capture) && feof(capture));
    output[size] = '\0';
    assert(strstr(output, "hidden") == NULL);
    assert(strstr(output, "[DEBUG] Loader:") != NULL);
    assert(strstr(output, "[INFO ] CLI:") != NULL);
    assert(strstr(output, "[ERROR] CLI:") != NULL);
    const char *messages[] = {"visible default info 42", "visible default error",
        "visible enabled debug message", "visible enabled info", "visible enabled error",
        "visible error-level error", "visible restored info"};
    for (size_t i = 0; i < sizeof(messages) / sizeof(messages[0]); i++)
        assert(strstr(output, messages[i]) != NULL);
    size_t lines = 0;
    for (size_t i = 0; i < size; i++) {
        if (output[i] == '\n')
            lines++;
    }
    assert(lines == sizeof(messages) / sizeof(messages[0]));
    assert(fclose(capture) == 0);

    capture = tmpfile();
    assert(capture != NULL);
    saved_stderr = dup(STDERR_FILENO);
    assert(saved_stderr >= 0);
    assert(dup2(fileno(capture), STDERR_FILENO) == STDERR_FILENO);
    // Hostile arguments must not inject a second line or terminal controls.
    log_write(LOG_ERROR, "CLI\033[2J", "path\nfile", 7, "%s", "bad\007\033]0;title\007");
    err_set(&error, ERR_BAD_INPUT, "symbol '%s' not found", "bad\033[31m");
    log_err(LOG_CLI, &error);
    assert(fflush(stderr) == 0);
    assert(dup2(saved_stderr, STDERR_FILENO) == STDERR_FILENO);
    assert(close(saved_stderr) == 0);
    rewind(capture);
    size = fread(output, 1, sizeof(output) - 1, capture);
    output[size] = '\0';
    assert(strchr(output, '\033') == NULL && strchr(output, '\007') == NULL);
    assert(strstr(output, "CLI\\x1b[2J: path\\x0afile:7: bad\\x07\\x1b]0;title\\x07\n"));
    assert(strstr(output, "symbol 'bad\\x1b[31m' not found"));
    assert(fclose(capture) == 0);
    puts("base logging level tests: PASSED");
    return 0;
}

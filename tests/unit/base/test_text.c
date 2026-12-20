#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "base/internal/text.h"

/**
 * Compare a complete escaped string and its measured byte width.
 *
 * @param input Raw NUL-terminated bytes, including arbitrary ELF-name data.
 * @param expected Independently specified display spelling, with no terminator.
 */
static void check_text(const char *input, const char *expected) {
    FILE *out = tmpfile();
    assert(out != NULL);
    assert(text_fprint_escaped(out, input, NULL) == SUCCESS);
    assert(text_escaped_width(input) == strlen(expected));
    rewind(out);
    char actual[1024];
    size_t length = fread(actual, 1, sizeof(actual) - 1, out);
    actual[length] = '\0';
    assert(feof(out) && !ferror(out));
    assert(strcmp(actual, expected) == 0);
    assert(fclose(out) == 0);
}

/**
 * Exercise the variadic path used by logging, including embedded NUL bytes.
 *
 * @param out Borrowed stream owned by the caller.
 * @param fmt Trusted printf format followed by its arguments.
 * @return SUCCESS or FAILURE from the production formatter.
 */
static int print_formatted(FILE *out, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int result = text_vfprint_escaped(out, fmt, args, NULL);
    va_end(args);
    return result;
}

/** @return Zero after byte escaping, UTF-8, formatting, and I/O contracts pass. */
int main(void) {
    check_text("", "");
    check_text("main+0x10 path\\file", "main+0x10 path\\file");
    check_text("a\033[2J\007\n\r\t\177", "a\\x1b[2J\\x07\\x0a\\x0d\\x09\\x7f");
    check_text("\233[31m", "\\x9b[31m");
    check_text("\302\233[31m", "\\xc2\\x9b[31m");
    // These valid sequences contain 0x80..0x9f continuation bytes. Escaping
    // each high byte independently would corrupt ordinary Unicode filenames.
    check_text("caf\303\251 \344\270\255 \360\237\230\200",
               "caf\303\251 \344\270\255 \360\237\230\200");
    check_text("\302", "\\xc2");
    check_text("\342\202", "\\xe2\\x82");
    check_text("\300\257", "\\xc0\\xaf");
    check_text("\355\240\200", "\\xed\\xa0\\x80");
    check_text("\364\220\200\200", "\\xf4\\x90\\x80\\x80");
    check_text("\377\033", "\\xff\\x1b");
    assert(text_escaped_width(NULL) == 0);
    err_t err = {0};
    assert(text_fprint_escaped(NULL, "test", &err) == FAILURE && err.code == ERR_BAD_INPUT);
    FILE *out = tmpfile();
    assert(out != NULL);
    assert(text_fprint_escaped(out, NULL, &err) == FAILURE && err.code == ERR_BAD_INPUT);
    assert(print_formatted(out, "%s:%c:%d", "\033[2J", 0, 42) == SUCCESS);
    rewind(out);
    char actual[128];
    assert(fgets(actual, sizeof(actual), out) != NULL);
    assert(strcmp(actual, "\\x1b[2J:\\x00:42") == 0);
    assert(fclose(out) == 0);

    // Long formatted messages must retain their suffix, beyond the stack buffer.
    char long_text[2048];
    memset(long_text, 'x', sizeof(long_text) - 1);
    long_text[sizeof(long_text) - 1] = '\0';
    out = tmpfile();
    assert(out != NULL);
    assert(print_formatted(out, "%s%s", long_text, "\033[0m") == SUCCESS);
    assert(ftell(out) == (long)strlen(long_text) + 7);
    assert(fseek(out, -7, SEEK_END) == 0);
    assert(fread(actual, 1, 7, out) == 7 && memcmp(actual, "\\x1b[0m", 7) == 0);
    assert(fclose(out) == 0);
    out = fopen("/dev/null", "r");
    assert(out != NULL);
    assert(text_fprint_escaped(out, "\033", &err) == FAILURE && err.code == ERR_IO);
    assert(fclose(out) == 0);
    puts("base escaped text tests: PASSED");
    return 0;
}

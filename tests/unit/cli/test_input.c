#include <assert.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>

#include "cli/internal/input.h"
#include "cli/internal/interrupt.h"

/**
 * Check literal tokens against explicit expected values.
 *
 * @param input Complete command spelling, copied before in-place parsing.
 * @param expected Expected token strings, or NULL for an empty command.
 * @param count Expected token count.
 */
static void check(const char *input, const char *const *expected, int count) {
    char line[512];
    snprintf(line, sizeof(line), "%s", input);
    char *args[CLI_MAX_ARGS];
    int argc = -1;
    err_t error;
    err_clear(&error);
    assert(cli_tokenize(line, args, CLI_MAX_ARGS, &argc, &error) == SUCCESS);
    assert(argc == count && error.code == ERR_SUCCESS);
    for (int i = 0; i < argc; i++) {
        assert(args[i] >= line && args[i] < line + sizeof(line));
        assert(strcmp(args[i], expected[i]) == 0);
    }
}

/** Verify token boundaries, quote concatenation, escapes, and literal shell syntax. */
static void test_tokens(void) {
    check(" \t\r\n", NULL, 0);
    const char *plain[] = {"read", "main", "4"};
    check("  read\tmain 4  ", plain, 3);
    const char *path[] = {"load", "space file.elf"};
    check("load 'space file.elf'", path, 2);
    check("load \"space file.elf\"", path, 2);
    check("load space\\ file.elf", path, 2);
    check("lo'ad' 'space 'file.elf", path, 2);
    const char *quotes[] = {"load", "a'b\"c\\d"};
    check("load a\\'b\\\"c\\\\d", quotes, 2);
    check("load \"a'b\\\"c\\\\d\"", quotes, 2);
    const char *single[] = {"load", "a\\b"};
    check("load 'a\\b'", single, 2);
    const char *empty[] = {"load", ""};
    check("load ''", empty, 2);
    check("load \"\"", empty, 2);
    const char *literal[] = {"load", "$HOME/*;`id`$(id)#file"};
    check("load $HOME/*;`id`$(id)#file", literal, 2);
    const char *eight[] = {"a", "b", "c", "d", "e", "f", "g", "h"};
    check("a b c d e f g h", eight, 8);
}

/** Ensure malformed/excess input never publishes a token count for dispatch. */
static void test_failures(void) {
    const char *bad[] = {"load 'missing", "load \"missing", "load trailing\\",
                         "load \"trailing\\", "help a b c d e f g h"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        char line[128];
        snprintf(line, sizeof(line), "%s", bad[i]);
        char *args[CLI_MAX_ARGS];
        int argc = 77;
        err_t error;
        err_clear(&error);
        assert(cli_tokenize(line, args, CLI_MAX_ARGS, &argc, &error) == FAILURE);
        assert(argc == 77 && error.code == ERR_BAD_INPUT);
        snprintf(line, sizeof(line), "%s", bad[i]);
        assert(cli_tokenize(line, args, CLI_MAX_ARGS, &argc, NULL) == FAILURE);
    }
    char text[] = "help";
    char *args[1];
    int argc = 0;
    assert(cli_tokenize(NULL, args, 1, &argc, NULL) == FAILURE);
    assert(cli_tokenize(text, NULL, 1, &argc, NULL) == FAILURE);
    assert(cli_tokenize(text, args, 0, &argc, NULL) == FAILURE);
    assert(cli_tokenize(text, args, 1, NULL, NULL) == FAILURE);
}

/** Check exact limits, line draining, final EOF lines, and binary input rejection. */
static void test_lines(void) {
    char buffer[CLI_MAX_LINE_BYTES + 1];
    const size_t sizes[] = {CLI_MAX_LINE_BYTES - 1, CLI_MAX_LINE_BYTES,
                           CLI_MAX_LINE_BYTES + 1, CLI_MAX_LINE_BYTES * 5};
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        FILE *stream = tmpfile();
        assert(stream != NULL);
        for (size_t n = 0; n < sizes[i]; n++)
            assert(fputc('x', stream) != EOF);
        assert(fputs("\nloglevel", stream) >= 0);
        rewind(stream);
        err_t error;
        err_clear(&error);
        cli_input_result_t result = cli_read_line(stream, buffer, &error);
        if (sizes[i] <= CLI_MAX_LINE_BYTES) {
            assert(result == CLI_INPUT_READY && strlen(buffer) == sizes[i]);
        } else {
            assert(result == CLI_INPUT_REJECTED && error.code == ERR_BAD_INPUT);
        }
        assert(cli_read_line(stream, buffer, NULL) == CLI_INPUT_READY);
        assert(strcmp(buffer, "loglevel") == 0);
        assert(cli_read_line(stream, buffer, NULL) == CLI_INPUT_EOF);
        assert(fclose(stream) == 0);
    }
    FILE *stream = tmpfile();
    assert(stream != NULL);
    const char binary[] = {'h','e','l','p','\0','e','x','i','t','\n','\n'};
    assert(fwrite(binary, 1, sizeof(binary), stream) == sizeof(binary));
    rewind(stream);
    assert(cli_read_line(stream, buffer, NULL) == CLI_INPUT_REJECTED);
    assert(cli_read_line(stream, buffer, NULL) == CLI_INPUT_READY && !*buffer);
    assert(cli_read_line(stream, buffer, NULL) == CLI_INPUT_EOF);
    assert(fclose(stream) == 0);
    assert(cli_read_line(NULL, buffer, NULL) == CLI_INPUT_ERROR);
    assert(cli_validate_line(NULL, 0, NULL) == FAILURE);
    assert(cli_validate_line("\0", 1, NULL) == FAILURE);
}

/** Check that cancelled input is never published or consumed as a command. */
static void test_interrupted_input(void) {
    FILE *input = tmpfile();
    char line[CLI_MAX_LINE_BYTES + 1];
    err_t err;
    assert(input != NULL);
    assert(fputs("help\n", input) >= 0);
    rewind(input);
    assert(cli_interrupt_init(&err) == SUCCESS);
    assert(raise(SIGINT) == 0);
    assert(cli_read_line(input, line, &err) == CLI_INPUT_ERROR);
    assert(err.code == ERR_INTERRUPTED && ftell(input) == 0);
    cli_interrupt_clear();
    assert(cli_read_line(input, line, &err) == CLI_INPUT_READY);
    assert(strcmp(line, "help") == 0);
    assert(fclose(input) == 0);
    assert(cli_interrupt_shutdown(&err) == SUCCESS);
}

/** @return Zero after parser contracts and failure paths pass. */
int main(void) {
    test_tokens();
    test_failures();
    test_lines();
    test_interrupted_input();
    puts("CLI quoted input tests: PASSED");
    return 0;
}

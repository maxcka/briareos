#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cli/internal/completion.h"
#include "cli/internal/commands.h"

static loader_t loader;

/**
 * Invoke production match generation independently of terminal display.
 *
 * @param line Complete input, including preceding tokens.
 * @param start Byte offset of the prefix being completed at the end of line.
 * @return Matches owned by the test, freed with free_matches(), or NULL.
 */
static char **matches(const char *line, int start) {
    return cli_completion_matches(&loader, line, start, (int)strlen(line));
}

/**
 * Release the match vector and each allocated string, as libedit would.
 *
 * @param values NULL or a NULL-terminated completion result.
 */
static void free_matches(char **values) {
    if (values == NULL)
        return;
    for (size_t i = 0; values[i] != NULL; i++)
        free(values[i]);
    free(values);
}

/**
 * Require one unique completion, including a substitution with no alternatives.
 *
 * @param line Input ending in a word prefix.
 * @param start Prefix byte offset.
 * @param expected Exact logical completion.
 */
static void check_unique(const char *line, int start, const char *expected) {
    char **values = matches(line, start);
    assert(values != NULL && strcmp(values[0], expected) == 0 && values[1] == NULL);
    free_matches(values);
}

/**
 * Check selectors, eligible symbols, duplicate precedence, and reload lifetimes.
 *
 * @return Zero after all assertions pass and owned loader resources are released.
 */
int main(void) {
    assert(cli_completion_matches(&loader, NULL, 0, 0) == NULL);
    assert(cli_completion_matches(&loader, "help", -1, 4) == NULL);
    assert(cli_completion_matches(&loader, "help", 3, 2) == NULL);
    assert(cli_completion_matches(&loader, "help", 0, 5) == NULL);
    char line[] = "loglevel error";
    char **inside = cli_completion_matches(&loader, line, 0, 4);
    assert(inside != NULL && strcmp(inside[0], "loglevel") == 0 && inside[1] == NULL);
    assert(strcmp(line, "loglevel error") == 0); // Match generation never edits input.
    free_matches(inside);
    check_unique("help \"dec", 5, "decode");
    check_unique("help di", 5, "disassemble");
    check_unique("help u", 5, "usage");
    check_unique("  help dec", 7, "decode");
    assert(matches("help D", 5) == NULL);
    assert(matches("help unknown", 5) == NULL);
    assert(matches("help usage d", 11) == NULL);
    char **topics = matches("help ", 5);
    assert(topics != NULL);
    size_t topic_count = 0;
    bool found_usage = false;
    for (size_t i = 1; topics[i] != NULL; i++) {
        topic_count++;
        if (strcmp(topics[i], "usage") == 0)
            found_usage = true;
    }
    assert(found_usage && topic_count == cli_command_count + 1);
    free_matches(topics);
    check_unique("print e", 6, "ehdr");
    check_unique("print i", 6, "image");
    check_unique("print m", 6, "maps");
    check_unique("print s", 6, "sections");
    check_unique("loglevel d", 9, "debug");
    assert(matches("print ehdr e", 11) == NULL);
    assert(matches("decode ma", 7) == NULL);

    err_t error;
    err_clear(&error);
    assert(loader_load_elf(&loader, "../../data/valid/decode_sample.elf", &error) == SUCCESS);
    assert(cli_find_command("function") == NULL);
    assert(matches("func", 0) == NULL);
    assert(matches("function mai", 9) == NULL);
    check_unique("read mai", 5, "main");
    check_unique("decode mai", 7, "main");
    check_unique("  disassemble mai", 14, "main");
    assert(matches("decode 0", 7) == NULL);
    assert(matches("read main ma", 10) == NULL);
    char **values = matches("read sample_", 5);
    assert(values != NULL && strcmp(values[0], "sample_") == 0);
    assert(strcmp(values[1], "sample_bss") == 0 && strcmp(values[2], "sample_data") == 0);
    assert(values[3] == NULL);
    free_matches(values);

    // Matched strings are copies: a successful replacement cannot invalidate them.
    values = matches("decode mai", 7);
    assert(loader_load_elf(&loader, "../../data/valid/symbols_both.elf", &error) == SUCCESS);
    assert(values != NULL && strcmp(values[0], "main") == 0);
    free_matches(values);
    check_unique("decode mai", 7, "main"); // SYMTAB/DYNSYM duplicates appear once.
    assert(matches("decode pu", 7) == NULL); // Undefined import puts.
    assert(loader_load_elf(&loader, "/does/not/exist/completion.elf", &error) == FAILURE);
    check_unique("decode mai", 7, "main"); // Failed replacement preserves current names.
    assert(loader_load_elf(&loader, "../../data/valid/symbols_relocatable.elf", &error) == FAILURE);
    assert(error.code == ERR_UNSUPP);
    check_unique("decode mai", 7, "main"); // Unsupported ELF type also preserves names.

    const char *variants[] = {"none", "no_sections", "special", "tls", "ifunc",
        "nonalloc", "tls_section", "unmapped", "numeric_name",
        "signed_name", "spaced_name"};
    for (size_t i = 0; i < sizeof(variants) / sizeof(variants[0]); i++) {
        char path[128];
        snprintf(path, sizeof(path), "../../data/valid/symbols_%s.elf", variants[i]);
        assert(loader_load_elf(&loader, path, &error) == SUCCESS);
        assert(matches("decode ", 7) == NULL);
    }
    assert(loader_load_elf(&loader, "../../data/valid/disassemble_stripped.elf", &error) == SUCCESS);
    assert(matches("decode ma", 7) == NULL);
    loader_unload_elf(&loader);
    assert(matches("decode ma", 7) == NULL);
    puts("CLI argument/symbol completion tests: PASSED");
    return 0;
}

/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <ctype.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <wchar.h>
#include <editline/readline.h>

#include "a64/a64.h"
#include "base/internal/text.h"
#include "cli/internal/address.h"
#include "cli/internal/cfg.h"
#include "cli/internal/commands.h"
#include "cli/internal/completion.h"
#include "cli/internal/help.h"
#include "cli/internal/input.h"

static loader_t *completion_loader;
static const char *const *argument_choices;
static size_t argument_choice_count;

/**
 * Return one command-name match for libedit's successive generator calls.
 *
 * @param text Case-sensitive command prefix before the cursor.
 * @param state Zero starts a new enumeration; other calls continue it.
 * @return Allocated match transferred to the libedit match builder, or NULL.
 */
static char *command_match(const char *text, int state) {
    static size_t index;
    if (state == 0)
        index = 0;
    size_t length = strlen(text);
    while (index < cli_command_count) {
        const char *name = cli_commands[index++].name;
        if (strncmp(name, text, length) == 0)
            return strdup(name);
    }
    return NULL;
}

/**
 * Enumerate command help topics plus general usage without duplicating names.
 *
 * @param text Case-sensitive prefix for the first argument of help.
 * @param state Zero starts a fresh enumeration.
 * @return Allocated match transferred to the libedit match builder, or NULL.
 */
static char *help_match(const char *text, int state) {
    static size_t index;
    if (state == 0)
        index = 0;
    size_t length = strlen(text);
    while (index <= cli_command_count) {
        const char *name = index == cli_command_count ? "usage" : cli_commands[index].name;
        index++;
        if (strncmp(name, text, length) == 0)
            return strdup(name);
    }
    return NULL;
}

/**
 * Return one fixed argument match from the choices selected by the callback.
 *
 * @param text Case-sensitive prefix for a selector or log-level name.
 * @param state Zero restarts enumeration.
 * @return Allocated match transferred to the libedit match builder, or NULL.
 */
static char *argument_match(const char *text, int state) {
    static size_t index;
    if (state == 0)
        index = 0;
    size_t length = strlen(text);
    while (index < argument_choice_count) {
        const char *name = argument_choices[index++];
        if (strncmp(name, text, length) == 0)
            return strdup(name);
    }
    return NULL;
}

/**
 * Enumerate register name matches from the A64 catalog for libedit.
 * @param text Case-insensitive register name prefix.
 * @param state Zero starts a fresh enumeration.
 * @return Allocated match transferred to the libedit match builder, or NULL.
 */
static char *system_register_match(const char *text, int state) {
    static size_t cursor;
    if (state == 0)
        cursor = 0;
    const char *name = a64_next_system_register_name(text, &cursor);
    return name != NULL ? strdup(name) : NULL;
}

/**
 * Complete register names that resolve to a dedicated help page.
 * @param text Case-insensitive register name prefix after help sysreg.
 * @param state Zero starts a fresh enumeration.
 * @return Allocated match transferred to libedit, or NULL when exhausted.
 */
static char *system_register_help_match(const char *text, int state) {
    static size_t cursor;
    if (state == 0)
        cursor = 0;
    const char *name;
    while ((name = a64_next_system_register_name(text, &cursor)) != NULL) {
        if (cli_sysreg_help_page(name) != NULL)
            return strdup(name);
    }
    return NULL;
}

/**
 * Enumerate usable names from the current loader without caching its records.
 *
 * @param text Case-sensitive symbol prefix.
 * @param state Zero starts a fresh search in the currently loaded image.
 * @return Allocated match transferred to the libedit match builder, or NULL.
 */
static char *symbol_match(const char *text, int state) {
    static size_t index;
    if (state == 0)
        index = 0;
    if (completion_loader == NULL)
        return NULL;
    size_t length = strlen(text);
    while (index < completion_loader->symbol_count) {
        const loader_symbol_t *symbol = &completion_loader->symbols[index++];
        if (strncmp(symbol->name, text, length) == 0 &&
            cli_symbol_available(completion_loader, symbol))
            return strdup(symbol->name);
    }
    return NULL;
}

/**
 * Order completion alternatives independently of their enumeration source.
 *
 * @param left Pointer to one borrowed match string.
 * @param right Pointer to another borrowed match string.
 * @return Negative, zero, or positive lexical comparison result.
 */
static int compare_matches(const void *left, const void *right) {
    return strcmp(*(char *const *)left, *(char *const *)right);
}

/**
 * Escape a complete word for insertion outside quotes in the CLI grammar.
 *
 * @param text Borrowed literal word; no shell expansion is performed.
 * @param suffix Space, directory slash, or zero for no appended delimiter.
 * @return Allocated spelling owned by the caller, or NULL on allocation failure.
 */
static char *quote_word(const char *text, char suffix) {
    size_t length = strlen(text);
    if (length > (SIZE_MAX - 2) / 2)
        return NULL;
    char *result = malloc(length * 2 + 2);
    if (result == NULL)
        return NULL;
    char *out = result;
    for (const char *p = text; *p; p++) {
        if (isspace((unsigned char)*p) || *p == '\\' || *p == '\'' || *p == '"')
            *out++ = '\\';
        *out++ = *p;
    }
    if (suffix != '\0' && !(suffix == '/' && out > result && out[-1] == '/'))
        *out++ = suffix;
    *out = '\0';
    return result;
}

/**
 * Decode a word prefix, accepting an unfinished quote at the cursor.
 *
 * @param text Borrowed raw word, including any opening quote.
 * @return Allocated literal prefix owned by the caller, or NULL on failure.
 */
static char *dequote_word(const char *text) {
    char *result = malloc(strlen(text) + 1);
    if (result == NULL)
        return NULL;
    char quote = '\0';
    const char *p = text;
    char *out = result;
    while (*p) {
        if (*p == '\\' && quote != '\'' && p[1]) {
            *out++ = p[1];
            p += 2;
        } else if (quote != '\0' && *p == quote) {
            quote = '\0';
            p++;
        } else if (quote == '\0' && (*p == '\'' || *p == '"')) {
            quote = *p++;
        } else {
            *out++ = *p++;
        }
    }
    *out = '\0';
    return result;
}

/**
 * Resolve the first command and locate its first raw argument.
 *
 * @param line Borrowed complete or cursor-truncated input string.
 * @param argument_start Optional output for the first argument's byte offset.
 * @return Borrowed command metadata, or NULL for unknown input/allocation failure.
 */
static const cli_command_t *completion_command(const char *line, size_t *argument_start) {
    size_t start = 0;
    while (isspace((unsigned char)line[start]))
        start++;
    size_t end = start;
    while (line[end] && !isspace((unsigned char)line[end]))
        end++;
    char *name = strndup(line + start, end - start);
    if (name == NULL)
        return NULL;
    const cli_command_t *command = cli_find_command(name);
    free(name);
    while (isspace((unsigned char)line[end]))
        end++;
    if (argument_start != NULL)
        *argument_start = end;
    return command;
}

/**
 * Complete an argument after the command's first argument.
 *
 * Parse the preceding words with the CLI tokenizer so quoted or escaped
 * tokens get the same interpretation here and during command execution.
 *
 * @param id Command whose arguments are being completed.
 * @param line Borrowed input including the active word.
 * @param text Decoded prefix of the active word.
 * @param start Byte offset of the active word.
 * @return Caller-owned matches as documented in completion.h, or NULL.
 */
static char **complete_later_argument(cli_command_id_t id, const char *line,
                                      const char *text, size_t start) {
    if (id != CLI_COMMAND_LOAD && id != CLI_COMMAND_CFG &&
        id != CLI_COMMAND_HELP && id != CLI_COMMAND_READ)
        return NULL;
    char *prefix = strndup(line, start);
    if (prefix == NULL)
        return NULL;
    char *argv[CLI_MAX_ARGS];
    int argc;
    char **matches = NULL;
    if (cli_tokenize(prefix, argv, CLI_MAX_ARGS, &argc, NULL) == SUCCESS) {
        if (id == CLI_COMMAND_LOAD) {
            if (argc == 2 && strcmp(argv[1], "--raw") == 0)
                matches = rl_completion_matches(text, rl_filename_completion_function);
        } else if (id == CLI_COMMAND_HELP) {
            if (argc == 2 && strcmp(argv[1], "sysreg") == 0)
                matches = rl_completion_matches(text, system_register_help_match);
        } else if (id == CLI_COMMAND_READ) {
            uint64_t count;
            if (argc == 2 || (argc == 3 &&
                              cli_parse_unsigned(argv[2], &count) == SUCCESS && count != 0)) {
                static const char *const read_choices[] = {"--u16", "--u32", "--u64"};
                argument_choices = read_choices;
                argument_choice_count = sizeof(read_choices) / sizeof(read_choices[0]);
                matches = rl_completion_matches(text, argument_match);
            }
        } else {
            cli_cfg_args_t args;
            if (cli_cfg_parse_args(argc - 1, argv + 1, &args, NULL) == SUCCESS && !args.graph) {
                static const char *const cfg_choices[] = {"--graph"};
                argument_choices = cfg_choices;
                argument_choice_count = sizeof(cfg_choices) / sizeof(cfg_choices[0]);
                matches = rl_completion_matches(text, argument_match);
            }
        }
    }
    free(prefix);
    return matches;
}

/**
 * Complete commands and supported argument positions.
 *
 * @param ldr Borrowed current loader object.
 * @param line Borrowed complete input text.
 * @param text Decoded word prefix, without its raw quotes/escapes.
 * @param start Raw word-start byte offset in line.
 * @return Caller-owned matches as documented in completion.h, or NULL.
 */
static char **complete_line(loader_t *ldr, const char *line, const char *text, int start) {
    completion_loader = ldr;
    bool first_word = true;
    for (int i = 0; i < start; i++) {
        if (!isspace((unsigned char)line[i])) {
            first_word = false;
            break;
        }
    }
    if (first_word) {
        return rl_completion_matches(text, command_match);
    }

    size_t argument_start;
    const cli_command_t *command = completion_command(line, &argument_start);
    if (command == NULL)
        return NULL;
    if ((size_t)start != argument_start)
        return complete_later_argument(command->id, line, text, (size_t)start);

    static const char *const print_choices[] = {"ehdr", "phdrs", "image", "maps", "sections", "relocs"};
    static const char *const log_choices[] = {"debug", "info", "error"};
    static const char *const disassemble_choices[] = {"--all"};
    switch (command->id) {
        case CLI_COMMAND_HELP:
            return rl_completion_matches(text, help_match);
        case CLI_COMMAND_LOAD:
            return rl_completion_matches(text, rl_filename_completion_function);
        case CLI_COMMAND_PRINT:
            argument_choices = print_choices;
            argument_choice_count = sizeof(print_choices) / sizeof(print_choices[0]);
            return rl_completion_matches(text, argument_match);
        case CLI_COMMAND_LOGLEVEL:
            argument_choices = log_choices;
            argument_choice_count = sizeof(log_choices) / sizeof(log_choices[0]);
            return rl_completion_matches(text, argument_match);
        case CLI_COMMAND_SYSREG:
            return rl_completion_matches(text, system_register_match);
        case CLI_COMMAND_DISASSEMBLE:
            if (text[0] == '-' && text[1] == '-') {
                argument_choices = disassemble_choices;
                argument_choice_count = sizeof(disassemble_choices) / sizeof(disassemble_choices[0]);
                return rl_completion_matches(text, argument_match);
            }
            return rl_completion_matches(text, symbol_match);
        case CLI_COMMAND_READ:
        case CLI_COMMAND_DECODE:
        case CLI_COMMAND_CFG:
            return rl_completion_matches(text, symbol_match);
        default:
            return NULL;
    }
}

/**
 * Generate matches from an isolated prefix without modifying the editable line.
 *
 * @param ldr Stable borrowed loader object, including its current symbol records.
 * @param line Borrowed full input string.
 * @param start Raw word-start byte offset.
 * @param end Cursor byte offset, bounded by strlen(line).
 * @return Caller-owned match vector described in completion.h, or NULL.
 */
char **cli_completion_matches(loader_t *ldr, const char *line, int start, int end) {
    if (line == NULL || start < 0 || end < start || (size_t)end > strlen(line))
        return NULL;
    char *prefix = strndup(line, (size_t)end);
    if (prefix == NULL)
        return NULL;
    char *word = dequote_word(prefix + start);
    char **matches = word == NULL ? NULL : complete_line(ldr, prefix, word, start);
    free(word);
    free(prefix);
    /* libedit retains a duplicate alternative for one unique match. Keep the
     * CLI's common-prefix/alternatives contract independent of that detail. */
    if (matches != NULL && matches[1] != NULL && matches[2] == NULL &&
        strcmp(matches[0], matches[1]) == 0) {
        free(matches[1]);
        matches[1] = NULL;
    }
    if (matches != NULL && matches[1] != NULL) {
        size_t count = 0;
        while (matches[count + 1] != NULL)
            count++;
        qsort(matches + 1, count, sizeof(*matches), compare_matches);
    }
    return matches;
}

/**
 * Locate the current raw word using the CLI's literal quoting rules.
 *
 * @param line Borrowed input string.
 * @param cursor Cursor byte offset.
 * @return Byte offset including the word's opening quote, if present.
 */
static size_t word_start(const char *line, size_t cursor) {
    size_t start = 0;
    char quote = '\0';
    bool escaped = false;
    for (size_t i = 0; i < cursor; i++) {
        char c = line[i];
        if (escaped)
            escaped = false;
        else if (c == '\\' && quote != '\'')
            escaped = true;
        else if (quote != '\0' && c == quote)
            quote = '\0';
        else if (quote == '\0' && (c == '\'' || c == '"'))
            quote = c;
        else if (quote == '\0' && isspace((unsigned char)c))
            start = i + 1;
    }
    return start;
}

/**
 * Convert byte ranges from el_line() to character counts for native editing.
 *
 * @param text Borrowed bytes in the current locale.
 * @param length Byte count, ending on a complete character boundary.
 * @return Character count, or -1 for invalid/incomplete input or overflow.
 */
static int character_count(const char *text, size_t length) {
    mbstate_t state = {0};
    int count = 0;
    for (size_t offset = 0; offset < length; count++) {
        size_t width = mbrlen(text + offset, length - offset, &state);
        if (width == (size_t)-1 || width == (size_t)-2 || width == 0 || count == INT_MAX)
            return -1;
        offset += width;
    }
    return count;
}

/**
 * Replace one raw word prefix, optionally including an old command suffix.
 *
 * @param editor Borrowed native editor.
 * @param start First replaced byte, at or before the cursor.
 * @param end First retained byte, at or after the cursor.
 * @param replacement Borrowed escaped spelling to insert.
 * @return Zero on success, or -1 on invalid encoding/edit failure. An insertion
 *         failure may leave the old word deleted; no command is executed here.
 */
static int replace_word(EditLine *editor, size_t start, size_t end, const char *replacement) {
    const LineInfo *info = el_line(editor);
    size_t cursor = (size_t)(info->cursor - info->buffer);
    int after = character_count(info->cursor, end - cursor);
    int total = character_count(info->buffer + start, end - start);
    if (after < 0 || total < 0)
        return -1;
    el_cursor(editor, after);
    el_deletestr(editor, total);
    if (*replacement == '\0')
        return 0;
    return el_insertstr(editor, replacement);
}

/**
 * Release a pending repeated-Tab snapshot while retaining the loader binding.
 *
 * @param state Initialized or zero-initialized completion state.
 */
void cli_completion_reset(cli_completion_t *state) {
    free(state->previous_line);
    state->previous_line = NULL;
    state->previous_cursor = 0;
}

/**
 * Complete with native libedit editing and CLI-specific filename escaping.
 *
 * @param editor Borrowed native editor.
 * @param state Completion state borrowing the stable loader.
 * @return Libedit refresh/redisplay code, or CC_ERROR for no match/edit failure.
 */
unsigned char cli_completion_edit(EditLine *editor, cli_completion_t *state) {
    const LineInfo *info = el_line(editor);
    size_t cursor = (size_t)(info->cursor - info->buffer);
    size_t start = word_start(info->buffer, cursor);
    if (state == NULL || cursor > INT_MAX)
        return CC_ERROR;
    bool repeated = state->previous_line != NULL && state->previous_cursor == cursor &&
        strlen(state->previous_line) == (size_t)(info->lastchar - info->buffer) &&
        memcmp(state->previous_line, info->buffer, (size_t)(info->lastchar - info->buffer)) == 0;
    cli_completion_reset(state);
    char *line = strndup(info->buffer, (size_t)(info->lastchar - info->buffer));
    if (line == NULL)
        return CC_ERROR;
    char **matches = cli_completion_matches(state->loader, line, (int)start, (int)cursor);
    if (matches == NULL) {
        free(line);
        return CC_ERROR;
    }
    bool unique = matches[1] == NULL;
    bool first_word = true;
    for (size_t i = 0; i < start; i++) {
        if (!isspace((unsigned char)line[i]))
            first_word = false;
    }
    size_t argument_start = 0;
    const cli_command_t *command = first_word ? NULL : completion_command(line, &argument_start);
    bool filename = command != NULL && command->id == CLI_COMMAND_LOAD;
    /* The only completion after help's first argument is a sysreg help page. */
    bool system_register = command != NULL && (command->id == CLI_COMMAND_SYSREG ||
        (command->id == CLI_COMMAND_HELP && start != argument_start));
    bool directory = false;
    if (filename && unique) {
        struct stat attributes;
        directory = stat(matches[0], &attributes) == 0 && S_ISDIR(attributes.st_mode);
    }
    size_t end = cursor;
    /* A unique command or register name replaces the rest of that token. */
    if (unique && (first_word || system_register)) {
        while (line[end] && !isspace((unsigned char)line[end]))
            end++;
    }
    /* Replace the entire raw prefix, closing any unfinished quote by emitting
     * one equivalent backslash-escaped word. The CLI tokenizer owns this syntax. */
    char suffix = '\0';
    if (unique && (directory || end == strlen(line)))
        suffix = directory ? '/' : ' ';
    char *replacement = quote_word(matches[0], suffix);
    unsigned char result = CC_ERROR;
    if (replacement != NULL) {
        if (replace_word(editor, start, end, replacement) >= 0)
            result = CC_REFRESH;
        free(replacement);
    }
    if (!unique && result != CC_ERROR) {
        if (repeated) {
            FILE *output = NULL;
            el_get(editor, EL_GETFP, 1, &output);
            fputc('\n', output);
            for (size_t i = 1; matches[i] != NULL; i++) {
                if ((i != 1 && fputs("  ", output) == EOF) ||
                    text_fprint_escaped(output, matches[i], NULL) != SUCCESS) {
                    result = CC_ERROR;
                    break;
                }
            }
            fputc('\n', output);
            if (result != CC_ERROR)
                result = CC_REDISPLAY;
        }
        info = el_line(editor);
        state->previous_line = strndup(info->buffer, (size_t)(info->lastchar - info->buffer));
        state->previous_cursor = (size_t)(info->cursor - info->buffer);
    }
    for (size_t i = 0; matches[i] != NULL; i++)
        free(matches[i]);
    free(matches);
    free(line);
    return result;
}

/*
 * Copyright 2025-2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdbool.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <unistd.h>
#include <locale.h>
#include "a64/a64.h"
#include "cli/internal/disassemble.h"
#include "cli/internal/pager.h"
#include "cli/internal/splash.h"
#include "cli/internal/commands.h"
#include "cli/internal/help.h"
#include "cli/internal/history.h"
#include "cli/internal/address.h"
#include "cli/internal/symbols.h"
#include "cli/internal/read.h"
#include "cli/internal/editor.h"
#include "cli/internal/input.h"
#include "cli/internal/interrupt.h"
#include "base/error.h"
#include "base/log.h"
#include "loader/loader.h"


static int elf_loaded = 0;

/**
 * Show or change the process-wide minimum logging severity.
 *
 * This command works before loading an ELF and does not affect command output.
 * Invalid arguments leave the threshold unchanged; errors are always visible.
 *
 * @param argc Number of command tokens, including loglevel.
 * @param argv Command tokens; an optional level name is at index one.
 * @param err Caller-owned error populated on invalid input.
 * @return SUCCESS, or FAILURE with err populated. The command loop also checks
 *         stdout/stderr errors; output may be partial on failure.
 */
static int cmd_loglevel(int argc, char **argv, err_t *err) {
    if (argc == 2) {
        log_level_t level;
        if (strcmp(argv[1], "debug") == 0)
            level = LOG_DEBUG;
        else if (strcmp(argv[1], "info") == 0)
            level = LOG_INFO;
        else if (strcmp(argv[1], "error") == 0)
            level = LOG_ERROR;
        else {
            err_set(err, ERR_BAD_INPUT, "usage: loglevel [debug|info|error]");
            return FAILURE;
        }
        if (log_set_level(level, err) != SUCCESS) {
            return FAILURE;
        }
    }

    const char *name;
    switch (log_get_level()) {
        case LOG_DEBUG: name = "debug"; break;
        case LOG_INFO: name = "info"; break;
        default: name = "error"; break;
    }
    printf("log level: %s\n", name);
    return SUCCESS;
}

/**
 * Load the ELF file named by a CLI argument.
 *
 * @param ldr Loader to populate.
 * @param argv Command arguments, with the filename at index 1.
 * @param err Error object populated on failure.
 * @return SUCCESS, or FAILURE with err populated. The command loop also checks
 *         stdout/stderr errors; output may be partial on failure.
 */
static int cmd_load_elf(loader_t *ldr, char **argv, err_t *err) {
    char *filename = argv[1];
    if (loader_load_elf(ldr, filename, err) != SUCCESS) {
        return FAILURE;
    }

    elf_loaded = 1;

    log_info(LOG_CLI, "file loaded: %s", filename);
    return SUCCESS;
}

/**
 * Print ELF metadata selected by a CLI argument.
 *
 * @param ldr Loader containing the ELF metadata.
 * @param argv Command arguments, with the metadata type at index 1.
 * @param err Error object populated on failure.
 * @return SUCCESS, or FAILURE with err populated. The command loop also checks
 *         stdout/stderr errors; output may be partial on failure.
 */
static int cmd_print(loader_t *ldr, char **argv, err_t *err) {
    if (!elf_loaded) {
        err_set(err, ERR_ELF_NOT_LOADED, "no ELF is loaded");
        return FAILURE;
    }

    if (strcmp(argv[1], "ehdr") == 0)
        return loader_fprint_ehdr(stdout, &ldr->ehdr, err);
    if (strcmp(argv[1], "phdrs") == 0)
        return loader_fprint_phdrs(stdout, ldr->phdrs, ldr->phdr_count, err);

    if (strcmp(argv[1], "image") == 0)
        return loader_fprint_image(stdout, ldr, err);
    if (strcmp(argv[1], "maps") == 0)
        return loader_fprint_maps(stdout, ldr, err);
    if (strcmp(argv[1], "sections") == 0)
        return loader_fprint_sections(stdout, ldr, err);

    err_set(err, ERR_BAD_INPUT, "usage: print <ehdr|phdrs|image|maps|sections>");
    return FAILURE;
}

/**
 * List usable symbol names with optional prefix/type/limit filters.
 *
 * @param ldr Borrowed current image.
 * @param argc Number of command tokens, including symbols.
 * @param argv Tokens containing paired filters; borrowed during formatting.
 * @param err Optional error output, including malformed filters/no loaded image.
 * @return SUCCESS or FAILURE; output may be partial on stream/interruption errors.
 */
static int cmd_symbols(loader_t *ldr, int argc, char **argv, err_t *err) {
    cli_symbol_options_t options;
    if (cli_parse_symbol_options(argc, argv, &options, err) != SUCCESS)
        return FAILURE;
    if (!elf_loaded) {
        err_set(err, ERR_ELF_NOT_LOADED, "no ELF is loaded");
        return FAILURE;
    }
    return cli_fprint_symbols(stdout, ldr, &options, err);
}

/**
 * Read and print bytes from a virtual address or symbol supplied by the user.
 *
 * @param ldr Loader containing the mapped ELF segments.
 * @param argc Number of command arguments.
 * @param argv Command arguments containing the address and optional size.
 * @param err Error object populated on failure.
 * @return SUCCESS, or FAILURE with err populated. The command loop also checks
 *         stdout/stderr errors; output may be partial on failure.
 */
static int cmd_read(loader_t *ldr, int argc, char **argv, err_t *err) {
    Elf64_Addr vaddr;
    size_t size = 4;

    if (!elf_loaded) {
        err_set(err, ERR_ELF_NOT_LOADED, "no ELF is loaded");
        return FAILURE;
    }

    if (cli_resolve_address(ldr, argv[1], &vaddr, err) != SUCCESS) {
        return FAILURE;
    }

    if (argc == 3) {
        uint64_t requested_size;
        // Validate before narrowing to size_t or writing into the fixed buffer.
        if (cli_parse_unsigned(argv[2], &requested_size) != SUCCESS ||
            requested_size > CLI_READ_MAX_BYTES) {
            err_set(err, ERR_BAD_INPUT, "invalid size '%s' (expected 0..%d)",
                    argv[2], CLI_READ_MAX_BYTES);
            return FAILURE;
        }
        size = (size_t)requested_size;
    }

    return cli_fprint_memory(stdout, ldr, vaddr, size, err);
}

/**
 * Fetch, decode, and print one instruction from the loaded ELF image.
 *
 * The loader's instruction-fetch interface checks alignment and supplies a
 * little-endian word. The decoder interprets it, and the formatter renders
 * the resulting a64_insn_t. No instruction is executed.
 *
 * @param ldr Loader containing the mapped ELF segments.
 * @param argv Command arguments containing the instruction address.
 * @param err Error object populated on failure.
 * @return SUCCESS, or FAILURE with err populated. The command loop also checks
 *         stdout/stderr errors; output may be partial on failure.
 */
static int cmd_decode(loader_t *ldr, char **argv, err_t *err) {
    Elf64_Addr vaddr;
    uint32_t word;
    a64_insn_t insn;

    if (!elf_loaded) {
        err_set(err, ERR_ELF_NOT_LOADED, "no ELF is loaded");
        return FAILURE;
    }

    if (cli_resolve_address(ldr, argv[1], &vaddr, err) != SUCCESS) {
        return FAILURE;
    }

    if (loader_fetch_instruction(ldr, vaddr, &word, err) != SUCCESS) {
        return FAILURE;
    }

    if (a64_decode(word, vaddr, &insn, err) != SUCCESS) {
        return FAILURE;
    }

    return a64_fprint_insn(stdout, &insn, err);
}

/**
 * Disassemble an entire exact named function, or an explicit linear word count.
 *
 * Without a count, ordinary function symbols use their recorded extent. Other
 * addresses retain the 16-word default. An explicit count always selects the
 * linear scan, even when the address token names a function.
 *
 * @param out Borrowed output stream, captured for interactive paging.
 * @param ldr Loader supplying the mapped image and optional symbol metadata.
 * @param argc Number of command tokens, including the command itself.
 * @param argv Tokens containing the address and optional instruction count.
 * @param err Error object populated on failure. Earlier rows remain
 *            visible if fetching or printing fails partway through the scan.
 * @return SUCCESS, or FAILURE with err populated. The command loop also checks
 *         stdout/stderr errors; output may be partial on failure.
 */
static int cmd_disassemble(FILE *out, loader_t *ldr, int argc, char **argv, err_t *err) {
    Elf64_Addr address;
    uint64_t count = CLI_DISASSEMBLE_DEFAULT_COUNT;

    if (!elf_loaded) {
        err_set(err, ERR_ELF_NOT_LOADED, "no ELF is loaded");
        return FAILURE;
    }
    if (argc == 3 &&
        (cli_parse_unsigned(argv[2], &count) != SUCCESS || count == 0 ||
         count > CLI_DISASSEMBLE_MAX_COUNT)) {
        err_set(err, ERR_BAD_INPUT, "invalid count '%s' (expected 1..%d)",
                argv[2], CLI_DISASSEMBLE_MAX_COUNT);
        return FAILURE;
    }
    if (argc == 2 && !isdigit((unsigned char)argv[1][0]) &&
        argv[1][0] != '+' && argv[1][0] != '-') {
        const loader_symbol_t *symbol = loader_find_symbol(ldr, argv[1]);
        if (symbol != NULL && ELF64_ST_TYPE(symbol->elf.st_info) == STT_FUNC)
            return cli_disassemble_function(out, ldr, argv[1], err);
    }
    if (cli_resolve_address(ldr, argv[1], &address, err) != SUCCESS) {
        return FAILURE;
    }
    return cli_fprint_disassembly(out, ldr, address, (size_t)count, err);
}

#define CLI_VERSION "0.1.0"

typedef struct {
    bool help;
    bool version;
    bool batch;
    const char *script;
    log_level_t log_level;
} cli_options_t;

/**
 * Parse startup options without opening input or modifying the logging level.
 *
 * @param argc Number of process arguments, including the executable name.
 * @param argv Borrowed process arguments; option values borrow this storage.
 * @param options Caller-owned output, written only on success.
 * @param err Error object populated for unknown/missing/invalid options.
 * @return SUCCESS, or FAILURE with options unchanged.
 */
static int cli_parse_options(int argc, char **argv, cli_options_t *options,
                              err_t *err) {
    cli_options_t parsed = {.log_level = LOG_INFO};
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--help") == 0) {
            parsed.help = true;
        } else if (strcmp(argv[i], "--version") == 0) {
            parsed.version = true;
        } else if (strcmp(argv[i], "--batch") == 0) {
            parsed.batch = true;
        } else if (strcmp(argv[i], "--script") == 0) {
            if (i + 1 >= argc || parsed.script != NULL) {
                err_set(err, ERR_BAD_INPUT, "--script requires one input filename");
                return FAILURE;
            }
            parsed.script = argv[++i];
            parsed.batch = true;
        } else if (strcmp(argv[i], "--log-level") == 0) {
            if (++i >= argc) {
                err_set(err, ERR_BAD_INPUT, "--log-level requires debug, info, or error");
                return FAILURE;
            }
            if (strcmp(argv[i], "debug") == 0)
                parsed.log_level = LOG_DEBUG;
            else if (strcmp(argv[i], "info") == 0)
                parsed.log_level = LOG_INFO;
            else if (strcmp(argv[i], "error") == 0)
                parsed.log_level = LOG_ERROR;
            else {
                err_set(err, ERR_BAD_INPUT, "invalid log level '%s'", argv[i]);
                return FAILURE;
            }
        } else {
            err_set(err, ERR_BAD_INPUT, "unknown option '%s'", argv[i]);
            return FAILURE;
        }
    }
    *options = parsed;
    return SUCCESS;
}

/**
 * Print startup usage; main checks stream errors after writing.
 *
 * @param out Caller-owned output stream, neither flushed nor closed here.
 */
static void cli_print_usage(FILE *out) {
    fputs("Usage: briareos [--help] [--version] [--log-level LEVEL] "
          "[--batch] [--script FILE]\n"
          "  --help             show startup options and command help\n"
          "  --version          show the program version\n"
          "  --log-level LEVEL  debug, info (default), or error\n"
          "  --batch            read commands from stdin without a banner/prompt\n"
          "  --script FILE      read a command file (- for stdin); implies batch\n"
          "Piped stdin also selects batch mode. Command errors continue; any\n"
          "failure gives status 1. Bad options give status 2; batch SIGINT gives 130.\n"
          "I/O errors stop. Interactive Ctrl-C cancels the current command.\n",
          out);
}

/**
 * Flush results and diagnostics, detecting buffered writes and broken pipes.
 *
 * @param err Caller-owned error populated for a stdout failure. A stderr
 *            failure cannot reliably emit its own diagnostic.
 * @return SUCCESS, or FAILURE if either standard output stream failed.
 */
static int cli_flush_output(err_t *err) {
    int result = SUCCESS;
    if (fflush(stdout) == EOF || ferror(stdout)) {
        errno_set(err, ERR_IO, "failed to write command output");
        /* The loop handles SIGINT in normal flow, including interrupted writes. */
        if (!(err->sys_errno == EINTR && cli_interrupt_requested()))
            log_err(LOG_CLI, err);
        result = FAILURE;
    }
    if (fflush(stderr) == EOF || ferror(stderr))
        result = FAILURE;
    return result;
}

/**
 * Recover the terminal after cancellation, preserving the loader and ignoring
 * only stream errors caused by interrupted system calls.
 *
 * @param input Borrowed terminal input stream.
 * @param err Last operation's error; populated for an unrecoverable stream error.
 * @return SUCCESS after clearing the notification and printing a fresh line,
 *         or FAILURE for a real stream error. No loader resources are released.
 */
static int cli_resume_after_interrupt(FILE *input, err_t *err) {
    int cause = err->sys_errno != 0 ? err->sys_errno : errno;
    if (ferror(stderr) || ((ferror(input) || ferror(stdout)) && cause != EINTR)) {
        err_set(err, ERR_IO, "stream failed during command cancellation");
        log_err(LOG_CLI, err);
        return FAILURE;
    }
    clearerr(input);
    clearerr(stdout);
    cli_interrupt_clear();
    putchar('\n');
    return cli_flush_output(err);
}

/**
 * Validate and execute one complete command, retaining the current image on
 * rejected input or a failed transactional load. Diagnostics belong to main.
 *
 * @param ldr Stable loader object owned by main.
 * @param line Mutable input, compacted in place by the literal tokenizer.
 * @param interactive Whether terminal help/disassembly may use a pager.
 * @param done Set to true only by a valid exit command; otherwise unchanged.
 * @param err Error output, including command, parsing, and arity failures.
 * @return SUCCESS or FAILURE. Output can be partial on a command failure.
 */
static int cli_execute_line(loader_t *ldr, char *line, bool interactive, bool *done, err_t *err) {
    char *argv[CLI_MAX_ARGS];
    int argc = 0;
    if (cli_tokenize(line, argv, CLI_MAX_ARGS, &argc, err) != SUCCESS)
        return FAILURE;
    if (argc == 0)
        return SUCCESS;

    const cli_command_t *command = cli_find_command(argv[0]);
    if (command == NULL) {
        err_set(err, ERR_BAD_INPUT, "unknown command");
        return FAILURE;
    }
    if (argc - 1 < command->min_args || argc - 1 > command->max_args) {
        err_set(err, ERR_BAD_INPUT, "usage: %s", command->usage);
        return FAILURE;
    }
    switch (command->id) {
        case CLI_COMMAND_LOGLEVEL: return cmd_loglevel(argc, argv, err);
        case CLI_COMMAND_LOAD: return cmd_load_elf(ldr, argv, err);
        case CLI_COMMAND_PRINT: return cmd_print(ldr, argv, err);
        case CLI_COMMAND_SYMBOLS: return cmd_symbols(ldr, argc, argv, err);
        case CLI_COMMAND_READ: return cmd_read(ldr, argc, argv, err);
        case CLI_COMMAND_DECODE: return cmd_decode(ldr, argv, err);
        case CLI_COMMAND_HELP:
        case CLI_COMMAND_DISASSEMBLE: {
            FILE *out = cli_pager_open(interactive, err);
            if (out == NULL)
                return FAILURE;
            int result;
            const char *title;
            if (command->id == CLI_COMMAND_HELP) {
                title = "Help";
                result = cli_fprint_help(out, argc == 2 ? argv[1] : NULL, err);
            } else {
                title = "Disassembly";
                result = cmd_disassemble(out, ldr, argc, argv, err);
            }
            // Present partial output too, preserving the original command error
            // unless presenting that output itself fails.
            err_t presentation_error = {0};
            if (cli_pager_close(out, title, &presentation_error) != SUCCESS) {
                *err = presentation_error;
                return FAILURE;
            }
            return result;
        }
        case CLI_COMMAND_EXIT:
            *done = true;
            return SUCCESS;
    }
    err_set(err, ERR_INTERNAL, "command has no handler");
    return FAILURE;
}

/**
 * Run interactive or batch inspection with one resource-cleanup path.
 *
 * @param argc Process argument count.
 * @param argv Process arguments, parsed before opening a script or loading ELF.
 * @return 0 for success (including interactive recovery), 1 for batch command
 *         or fatal I/O failures, 2 for invalid startup options, or 130 for SIGINT
 *         in batch mode. Interactive SIGINT cancels input/current work.
 */
int main(int argc, char **argv) {
    err_t err;
    loader_t ldr = {0};
    cli_history_t history = {0};
    cli_editor_t editor = {0};
    cli_options_t options;
    FILE *input = stdin;
    int status = 0;
    bool done = false;
    bool interactive = false;
    char buf[CLI_MAX_LINE_BYTES + 1];

    err_clear(&err);
    /* Native libedit uses LC_CTYPE for multibyte terminal and filename editing. */
    setlocale(LC_CTYPE, "");
    /* Turn a closed reader into a checked write error, including stderr. */
    struct sigaction pipe_action = {.sa_handler = SIG_IGN};
    sigemptyset(&pipe_action.sa_mask);
    if (sigaction(SIGPIPE, &pipe_action, NULL) != 0) {
        errno_set(&err, ERR_IO, "failed to configure SIGPIPE");
        log_err(LOG_CLI, &err);
        status = 1;
        goto cleanup;
    }
    if (cli_parse_options(argc, argv, &options, &err) != SUCCESS) {
        log_err(LOG_CLI, &err);
        cli_print_usage(stderr);
        status = 2;
        goto cleanup;
    }
    if (log_set_level(options.log_level, &err) != SUCCESS) {
        log_err(LOG_CLI, &err);
        status = 1;
        goto cleanup;
    }
    if (options.help || options.version) {
        if (options.help) {
            cli_print_usage(stdout);
            if (cli_fprint_help(stdout, NULL, &err) != SUCCESS) {
                log_err(LOG_CLI, &err);
                status = 1;
            }
        } else {
            printf("briareos %s\n", CLI_VERSION);
        }
        goto cleanup;
    }
    if (cli_interrupt_init(&err) != SUCCESS) {
        log_err(LOG_CLI, &err);
        status = 1;
        goto cleanup;
    }
    if (options.script != NULL && strcmp(options.script, "-") != 0) {
        input = fopen(options.script, "r");
        if (input == NULL) {
            errno_set(&err, ERR_IO, "failed to open script '%s'", options.script);
            if (cli_interrupt_requested()) {
                status = 130;
            } else {
                log_err(LOG_CLI, &err);
                status = 1;
            }
            goto cleanup;
        }
    }
    interactive = !options.batch && isatty(fileno(input));
    if (interactive) {
        if (cli_editor_init(&editor, input, &ldr, &err) != SUCCESS) {
            log_err(LOG_CLI, &err);
            status = 1;
            goto cleanup;
        }
        if (cli_history_init(&history, editor.history, &err) != SUCCESS && !cli_interrupt_requested())
            log_err(LOG_CLI, &err);
        if (cli_print_splash(stdout, &err) != SUCCESS) {
            log_err(LOG_CLI, &err);
            status = 1;
            goto cleanup;
        }
        printf("briareos %s\n", CLI_VERSION);
    }
    if (cli_flush_output(&err) != SUCCESS) {
        status = 1;
        goto cleanup;
    }

    while (!done) {
        err_clear(&err);
        errno = 0;
        if (cli_interrupt_requested())
            goto interrupted;
        cli_input_result_t result;
        if (interactive) {
            result = cli_editor_read(&editor, buf, &err);
            if (result == CLI_INPUT_READY) {
                err_t history_error = {0};
                if (cli_history_add(&history, buf, &history_error) != SUCCESS &&
                    !cli_interrupt_requested())
                    log_err(LOG_CLI, &history_error);
            }
        } else {
            result = cli_read_line(input, buf, &err);
        }
        if (cli_interrupt_requested())
            goto interrupted;
        if (result == CLI_INPUT_EOF)
            break;
        if (result == CLI_INPUT_ERROR || result == CLI_INPUT_REJECTED) {
            log_err(LOG_CLI, &err);
            if (!interactive || result == CLI_INPUT_ERROR)
                status = 1;
            if (result == CLI_INPUT_ERROR)
                done = true;
        } else {
            int command_status = cli_execute_line(&ldr, buf, interactive, &done, &err);
            if (cli_interrupt_requested())
                goto interrupted;
            if (command_status != SUCCESS) {
                log_err(LOG_CLI, &err);
                if (!interactive)
                    status = 1;
            }
        }
        int output_status = cli_flush_output(&err);
        if (cli_interrupt_requested())
            goto interrupted;
        if (output_status != SUCCESS) {
            status = 1;
            done = true;
        }
        continue;

interrupted:
        if (!interactive) {
            status = 130;
            break;
        }
        if (cli_resume_after_interrupt(input, &err) != SUCCESS) {
            status = 1;
            break;
        }
        done = false;
    }

cleanup:
    loader_unload_elf(&ldr);
    cli_history_close(&history);
    cli_editor_close(&editor);
    if (input != NULL && input != stdin && fclose(input) != 0) {
        errno_set(&err, ERR_IO, "failed to close script input");
        log_err(LOG_CLI, &err);
        status = 1;
    }
    if (cli_flush_output(&err) != SUCCESS)
        status = 1;
    if (cli_interrupt_shutdown(&err) != SUCCESS) {
        log_err(LOG_CLI, &err);
        status = 1;
    }
    return status;
}

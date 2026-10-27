/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>

#include "cli/internal/commands.h"
#include "cli/internal/help.h"

/* Global input and terminal conventions belong here, outside the command list. */
static const char usage_help[] =
    "General usage\n"
    "=============\n\n"
    "Input and quoting\n"
    "  Separate arguments with whitespace. Use single/double quotes or backslash\n"
    "  escapes for paths containing spaces: load \"path with spaces/program.elf\"\n"
    "  Single quotes preserve literal bytes. Outside quotes, backslash quotes\n"
    "  the following byte; double quotes also allow backslash escaping.\n"
    "  There is no shell expansion, command substitution, or command separator.\n"
    "  Commands are limited to 4096 bytes excluding the newline.\n\n"
    "Addresses and counts\n"
    "  Inspection uses ELF virtual byte addresses without runtime load bias/ASLR.\n"
    "  Addresses and counts accept decimal, hexadecimal (0x), or octal (0).\n"
    "  Symbol names are exact and case-sensitive. Use symbols to list usable names.\n"
    "  Addresses accept symbol+offset or symbol-offset, such as main+0x10.\n"
    "  Exact names win before offset parsing. Offsets are unsigned byte counts;\n"
    "  arithmetic cannot wrap. Decode/disassemble addresses must be aligned to 4.\n"
    "  Read sizes count bytes; disassembly counts measure instructions.\n\n"
    "Terminal controls\n"
    "  The startup logo spins, then sweeps light left to right on color terminals.\n"
    "  A Greek key scrolls beside it when the terminal has room, then stops.\n"
    "  Set NO_COLOR to skip lighting; Ctrl-C skips either animation.\n"
    "  Tab completes commands, help topics, print selectors, log levels, load\n"
    "  paths, and usable symbols for read/decode/disassemble.\n"
    "  Up/Down recalls the last 100 commands. Ctrl-R searches command history.\n"
    "  Interactive history persists in $XDG_STATE_HOME/briareos/history, or\n"
    "  $HOME/.local/state/briareos/history when XDG_STATE_HOME is unset/invalid.\n"
    "  Blank/cancelled/overlong input and batch/script commands are not saved.\n"
    "  Storage errors disable saving for this session; memory recall still works.\n"
    "  Ctrl-C cancels the current edit/work and preserves the loaded image.\n"
    "  Ctrl-D at an empty prompt exits.\n\n"
    "Paging\n"
    "  Long interactive disassembly and help output opens in less.\n"
    "  Space: next page. Enter: next line. b: previous page. /: search.\n"
    "  q or Ctrl-C: close the viewer and return to the CLI.\n"
    "  Short output prints directly. If less cannot start, output prints in full.\n"
    "  Batch, script, and redirected output is never paged.\n\n"
    "Batch mode and diagnostics\n"
    "  Piped stdin selects batch mode. --batch forces it; --script FILE reads\n"
    "  commands from a file (--script - uses stdin). No banner or prompt is shown.\n"
    "  Command failures continue with status 1 retained; I/O failures stop.\n"
    "  Exit status: 0 success, 1 command/I/O failure, 2 bad startup options,\n"
    "  130 for SIGINT in batch mode.\n"
    "  Results go to stdout; diagnostics go to stderr. Default log level is info.\n"
    "  Use loglevel debug|info|error or the --log-level startup option to change it.\n"
    "  briareos --help lists startup options; --version prints the version.\n\n"
    "Use help <command> for syntax, defaults, and examples.\n";

/**
 * Render the selected help page without requiring or modifying a loaded image.
 *
 * @param out Borrowed destination, neither flushed nor closed.
 * @param topic NULL for the compact list, "usage", or an exact command name.
 * @param err Optional error output. Invalid topics are rejected before printing.
 * @return SUCCESS or FAILURE; caller must also check buffered writes on flush.
 */
int cli_fprint_help(FILE *out, const char *topic, err_t *err) {
    if (out == NULL) {
        err_set(err, ERR_BAD_INPUT, "invalid help output stream");
        return FAILURE;
    }
    if (topic == NULL) {
        fputs("Commands:\n", out);
        for (size_t i = 0; i < cli_command_count; i++)
            fprintf(out, "  %-12s %s\n", cli_commands[i].name, cli_commands[i].summary);
        fputs("\nUse help <command> for details, or help usage for general guidance.\n", out);
    } else if (strcmp(topic, "usage") == 0) {
        fputs(usage_help, out);
    } else {
        const cli_command_t *command = cli_find_command(topic);
        if (command == NULL) {
            err_set(err, ERR_BAD_INPUT,
                    "unknown help topic '%s'; use help or help usage", topic);
            return FAILURE;
        }
        fprintf(out, "%s - %s\n\nUsage: %s\n\n%s",
                command->name, command->summary, command->usage, command->help);
    }
    if (ferror(out)) {
        errno_set(err, ERR_IO, "failed to print help");
        return FAILURE;
    }
    return SUCCESS;
}

/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CLI_INTERNAL_COMMANDS_H
#define CLI_INTERNAL_COMMANDS_H

#include <stddef.h>

typedef enum {
    CLI_COMMAND_LOAD,
    CLI_COMMAND_PRINT,
    CLI_COMMAND_SYMBOLS,
    CLI_COMMAND_READ,
    CLI_COMMAND_DECODE,
    CLI_COMMAND_SYSREG,
    CLI_COMMAND_DISASSEMBLE,
    CLI_COMMAND_CFG,
    CLI_COMMAND_LOGLEVEL,
    CLI_COMMAND_EXIT,
    CLI_COMMAND_HELP
} cli_command_id_t;

/* One source of command names for exact dispatch, help, and Tab completion. */
typedef struct {
    cli_command_id_t id;
    const char *name;
    const char *summary; // One line for the compact command list.
    const char *help; // Detailed body, following the command's usage line.
    const char *usage;
    int min_args; // Counts exclude the command token.
    int max_args;
} cli_command_t;

extern const cli_command_t cli_commands[];
extern const size_t cli_command_count;

/**
 * Find an exact, case-sensitive command name without allocating storage.
 *
 * @param name Command token; NULL and empty strings do not match.
 * @return Borrowed static command entry, or NULL if unknown.
 */
const cli_command_t *cli_find_command(const char *name);

#endif

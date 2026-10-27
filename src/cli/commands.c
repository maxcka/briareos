/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>

#include "cli/internal/commands.h"
#include "cli/internal/disassemble.h"

#define STRINGIFY_VALUE(value) #value
#define STRINGIFY(value) STRINGIFY_VALUE(value)

const cli_command_t cli_commands[] = {
    {
        .id = CLI_COMMAND_LOAD, .name = "load",
        .summary = "Load an AArch64 ELF file",
        .help = "Load an ELF64 little-endian AArch64 image for inspection.\n"
                "Requires a regular ET_EXEC/ET_DYN file; PIE and shared objects are supported.\n"
                "Limits: 512 MiB mapped memory and 128 MiB section/symbol metadata per image.\n"
                "ELF virtual addresses have no runtime load bias or relocations applied.\n"
                "A successful load replaces the current image. A failed load preserves it.\n"
                "Relative paths resolve from the CLI's working directory.\n\n"
                "Examples:\n"
                "  load examples/example3/example3\n"
                "  load \"path with spaces/program.elf\"\n",
        .usage = "load <filename>", .min_args = 1, .max_args = 1
    },
    {
        .id = CLI_COMMAND_PRINT, .name = "print",
        .summary = "Show ELF headers, mappings, or sections",
        .help = "Requires a loaded ELF. Choose one selector:\n"
                "  ehdr      ELF header\n"
                "  phdrs     Program headers\n"
                "  image     Source filename, ELF type, and entry address\n"
                "  maps      Loaded PT_LOAD virtual ranges and backing bytes\n"
                "  sections  Section metadata and file offsets\n\n"
                "Mappings include code and data. R/W/X marks read/write/execute permission;\n"
                "range ends are exclusive. File bytes have backing file offsets; extra\n"
                "memory bytes are zero-filled. Addresses have no runtime load bias.\n"
                "Sections describe metadata independently of segment mappings.\n\n"
                "Example:\n"
                "  print maps\n",
        .usage = "print <ehdr|phdrs|image|maps|sections>", .min_args = 1, .max_args = 1
    },
    {
        .id = CLI_COMMAND_SYMBOLS, .name = "symbols",
        .summary = "List usable symbols and their addresses",
        .help = "Requires a loaded ELF. List names usable by read, decode, and disassemble.\n"
                "Rows include ELF virtual address, symbol type, and size in bytes.\n\n"
                "Filters (optional, in any order, each at most once):\n"
                "  --prefix text                 Case-sensitive name prefix\n"
                "  --type function|object|label   Symbol kind\n"
                "  --limit count                 Positive maximum number of rows\n\n"
                "Without filters, list every usable name. Undefined imports and symbols\n"
                "without ordinary mapped addresses are excluded. Stripped images may\n"
                "have no usable symbols; no matches is a successful empty listing.\n\n"
                "Example:\n"
                "  symbols --type function --prefix main --limit 10\n",
        .usage = "symbols [--prefix text] [--type function|object|label] [--limit count]", .min_args = 0, .max_args = 6
    },
    {
        .id = CLI_COMMAND_READ, .name = "read",
        .summary = "Read mapped bytes as hex and ASCII",
        .help = "Requires a loaded ELF. Size is in bytes: 0..256, default 4.\n"
                "Print 16-byte rows containing addresses, hexadecimal bytes, and ASCII.\n"
                "The complete requested range must fit in one mapped segment.\n"
                "Size zero prints only a header and still requires a mapped start.\n\n"
                "Examples:\n"
                "  read main 32\n"
                "  read main+0x10 16\n",
        .usage = "read <vaddr|symbol> [size]", .min_args = 1, .max_args = 2
    },
    {
        .id = CLI_COMMAND_DECODE, .name = "decode",
        .summary = "Decode one AArch64 instruction",
        .help = "Requires a loaded ELF and a four-byte-aligned ELF virtual address.\n"
                "Fetch four little-endian bytes and print one instruction.\n"
                "Unsupported or invalid encodings report an error.\n"
                "Mapped data can also be inspected; execute permission is not required.\n\n"
                "Examples:\n"
                "  decode main\n"
                "  decode main+4\n",
        .usage = "decode <vaddr|symbol>", .min_args = 1, .max_args = 1
    },
    {
        .id = CLI_COMMAND_DISASSEMBLE, .name = "disassemble",
        .summary = "Disassemble a function or instruction range",
        .help = "Requires a loaded ELF and a four-byte-aligned ELF virtual address.\n\n"
                "Without count:\n"
                "  An exact function name selects its whole recorded extent, including\n"
                "  functions larger than " STRINGIFY(CLI_DISASSEMBLE_MAX_COUNT) " instructions. Missing, zero-sized, unaligned,\n"
                "  partial-word, or overflowing extents report an error.\n"
                "  Numeric addresses, labels, and symbol offsets default to "
                    STRINGIFY(CLI_DISASSEMBLE_DEFAULT_COUNT) " instructions.\n\n"
                "With count:\n"
                "  Scan 1.." STRINGIFY(CLI_DISASSEMBLE_MAX_COUNT) " instructions linearly, even across function boundaries.\n"
                "  Count measures instructions; symbol offsets measure bytes.\n\n"
                "Rows show addresses and full symbol labels, with aligned raw words\n"
                "and assembly.\n"
                "Unsupported or invalid words become annotated .inst rows. Unreadable\n"
                "memory stops the scan, retaining earlier output. Branches and returns\n"
                "do not change the scan direction. Stripped images accept numeric scans.\n\n"
                "Long interactive output uses less. Space/Enter moves forward, b moves\n"
                "back, / searches, and q returns to the CLI. See help usage for details.\n\n"
                "Examples:\n"
                "  disassemble main\n"
                "  disassemble main+0x10 4\n"
                "  disassemble 0x10000 16\n",
        .usage = "disassemble <vaddr|symbol> [count]", .min_args = 1, .max_args = 2
    },
    {
        .id = CLI_COMMAND_LOGLEVEL, .name = "loglevel",
        .summary = "Show or change diagnostic verbosity",
        .help = "Without an argument, show the current minimum diagnostic severity.\n"
                "Choose debug, info (default), or error to change it for this process.\n"
                "Diagnostics go to stderr; command results go to stdout.\n"
                "Works without a loaded ELF and does not suppress command output.\n\n"
                "Examples:\n"
                "  loglevel\n"
                "  loglevel error\n",
        .usage = "loglevel [debug|info|error]", .min_args = 0, .max_args = 1
    },
    {
        .id = CLI_COMMAND_EXIT, .name = "exit",
        .summary = "End the session",
        .help = "Unload the current image and end the session.\n"
                "In batch mode, earlier command failures still produce exit status 1.\n\n"
                "Example:\n"
                "  exit\n",
        .usage = "exit", .min_args = 0, .max_args = 0
    },
    {
        .id = CLI_COMMAND_HELP, .name = "help",
        .summary = "Show commands or detailed help",
        .help = "Without an argument, show a compact command reference.\n"
                "Give an exact command name for syntax, defaults, and examples.\n"
                "Use help usage for input rules, addresses, keyboard controls, and batch mode.\n"
                "Help works without a loaded ELF. Long interactive pages use less.\n\n"
                "Examples:\n"
                "  help\n"
                "  help disassemble\n"
                "  help usage\n",
        .usage = "help [command|usage]", .min_args = 0, .max_args = 1
    },
};
const size_t cli_command_count = sizeof(cli_commands) / sizeof(cli_commands[0]);

/**
 * Find a static command entry by exact name, shared with completion and help.
 *
 * @param name Command token; NULL or empty returns NULL.
 * @return Borrowed static entry, or NULL for an unknown name.
 */
const cli_command_t *cli_find_command(const char *name) {
    if (name == NULL)
        return NULL;
    for (size_t i = 0; i < cli_command_count; i++) {
        if (strcmp(cli_commands[i].name, name) == 0)
            return &cli_commands[i];
    }
    return NULL;
}

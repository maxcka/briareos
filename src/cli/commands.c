/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>

#include "cli/internal/cfg.h"
#include "cli/internal/cfg_graph.h"
#include "cli/internal/commands.h"
#include "cli/internal/disassemble.h"

#define STRINGIFY_VALUE(value) #value
#define STRINGIFY(value) STRINGIFY_VALUE(value)

const cli_command_t cli_commands[] = {
    {
        .id = CLI_COMMAND_LOAD, .name = "load",
        .summary = "Load an AArch64 ELF or raw binary",
        .help = "Load an ELF64 little-endian AArch64 image for inspection.\n"
                "Requires a regular ET_EXEC/ET_DYN file; PIE and shared objects are supported.\n"
                "Limits: 512 MiB mapped memory and 128 MiB section/symbol metadata per image.\n"
                "ELF virtual addresses have no runtime load bias or relocations applied.\n"
                "Use --raw to map a flat little-endian AArch64 file at a numeric base.\n"
                "Raw images have no ELF entry or symbols. Use numeric inspection addresses.\n"
                "A successful load replaces the current image. A failed load preserves it.\n"
                "Relative paths resolve from the CLI's working directory.\n\n"
                "Examples:\n"
                "  load examples/example3/example3\n"
                "  load \"path with spaces/program.elf\"\n"
                "  load --raw \"path with spaces/image.bin\" 0x10000\n",
        .usage = "load <filename> | load --raw <filename> <base>", .min_args = 1, .max_args = 3
    },
    {
        .id = CLI_COMMAND_PRINT, .name = "print",
        .summary = "Show ELF headers, mappings, or sections",
        .help = "Requires a loaded image. Choose one selector:\n"
                "  ehdr      ELF header\n"
                "  phdrs     Program headers\n"
                "  image     Source filename, format, and ELF entry or raw range\n"
                "  maps      Loaded virtual ranges and backing bytes\n"
                "  sections  Section metadata and file offsets\n"
                "  relocs    Dynamic relocations, addends, and referenced symbols\n\n"
                "Mappings include code and data. R/W/X marks read/write/execute permission;\n"
                "range ends are exclusive. File bytes have backing file offsets; extra\n"
                "memory bytes are zero-filled. Addresses have no runtime load bias.\n"
                "Raw images support image and maps, with permissions shown as ???.\n"
                "Sections describe metadata independently of segment mappings.\n\n"
                "Example:\n"
                "  print maps\n",
        .usage = "print <ehdr|phdrs|image|maps|sections|relocs>", .min_args = 1, .max_args = 1
    },
    {
        .id = CLI_COMMAND_SYMBOLS, .name = "symbols",
        .summary = "List usable symbols and their addresses",
        .help = "Requires a loaded image. List ELF names usable by read, decode, disassemble, and cfg.\n"
                "Rows include ELF virtual address, symbol type, and size in bytes.\n\n"
                "Filters (optional, in any order, each at most once):\n"
                "  --prefix text                 Case-sensitive name prefix\n"
                "  --type function|object|label   Symbol kind\n"
                "  --limit count                 Positive maximum number of rows\n\n"
                "Without filters, list every usable name. Undefined imports and symbols\n"
                "without ordinary mapped addresses are excluded. Stripped images may\n"
                "have no usable symbols; no matches is a successful empty listing.\n"
                "Raw images have no symbol table.\n"
                "Long interactive listings open in less. Use / to search and q to quit.\n\n"
                "Example:\n"
                "  symbols --type function --prefix main --limit 10\n",
        .usage = "symbols [--prefix text] [--type function|object|label] [--limit count]", .min_args = 0, .max_args = 6
    },
    {
        .id = CLI_COMMAND_READ, .name = "read",
        .summary = "Read mapped bytes or unsigned integers",
        .help = "Requires a loaded image. Size is in bytes: 0..256, default 4.\n"
                "Print up to 16 bytes per row in hex and ASCII with compact addresses.\n"
                "The complete requested range must fit in one mapped segment.\n"
                "Size zero prints only a header and still requires a mapped start.\n"
                "Use --u16, --u32, or --u64 for little-endian unsigned values of 2, 4,\n"
                "or 8 bytes. With a format, num counts values (default 1). Limits are\n"
                "1..128, 1..64, or 1..32 values, respectively, within 256 bytes.\n"
                "One value prints on its own. Multiple values include their addresses.\n"
                "Output uses 4, 8, or 16 hex digits. Unaligned reads are allowed.\n\n"
                "Examples:\n"
                "  read main 32\n"
                "  read main+0x10 16\n"
                "  read main+0x10 --u64\n"
                "  read main+0x10 4 --u64\n",
        .usage = "read <vaddr|symbol> [num] [--u16|--u32|--u64]", .min_args = 1, .max_args = 3
    },
    {
        .id = CLI_COMMAND_DECODE, .name = "decode",
        .summary = "Decode one AArch64 instruction",
        .help = "Requires a loaded image and a four-byte-aligned mapped address.\n"
                "Fetch four little-endian bytes and print one instruction.\n"
                "Unsupported or invalid encodings report an error.\n"
                "Mapped data can also be inspected; execute permission is not required.\n\n"
                "Examples:\n"
                "  decode main\n"
                "  decode main+4\n",
        .usage = "decode <vaddr|symbol>", .min_args = 1, .max_args = 1
    },
    {
        .id = CLI_COMMAND_SYSREG, .name = "sysreg",
        .summary = "Look up an AArch64 system register and decode a value",
        .help = "Look up a register\n"
                "  Use its name or its s<op0>_<op1>_c<CRn>_c<CRm>_<op2> selector.\n"
                "  Names and selector letters are case-insensitive.\n"
                "  Tab completes known register names in the first argument.\n\n"
                "Inspect a value\n"
                "  Supply an unsigned 64-bit value for VBAR_EL3, SCR_EL3, SCTLR_EL3, SPSR_EL3,\n"
                "  ELR_EL3, or SPSel. Other registers show the raw value. Works without a loaded image.\n\n"
                "Examples\n"
                "  sysreg VBAR_EL3 0x0e098000\n"
                "  sysreg s3_6_c4_c0_0 0x3c9\n\n"
                "Register help\n"
                "  help sysreg vbar_el3    EL3 exception vector table\n"
                "  help sysreg isr_el1     Pending interrupts and SError\n"
                "  help sysreg esr_el3     Exception syndrome at EL3\n"
                "  help sysreg spsel      Stack pointer selection\n"
                "  help sysreg scr_el3    Security state and exception routing\n"
                "  Tab completes register names that have a help page.\n",
        .usage = "sysreg <name|selector> [value]", .min_args = 1, .max_args = 2
    },
    {
        .id = CLI_COMMAND_DISASSEMBLE, .name = "disassemble",
        .summary = "Disassemble executable ELF ranges, a function, or a word range",
        .help = "Requires a loaded image. Address inputs must be four-byte aligned.\n\n"
                "With --all:\n"
                "  Scan the file bytes of executable, allocated ELF sections. Without\n"
                "  section headers, scan the file bytes of executable load segments.\n"
                "  Include only complete four-byte words at aligned addresses. Batch\n"
                "  output goes directly to stdout for filtering or redirection.\n\n"
                "Without count:\n"
                "  An exact function name selects its whole recorded extent, including\n"
                "  functions larger than " STRINGIFY(CLI_DISASSEMBLE_MAX_COUNT) " instructions. Missing, zero-sized, unaligned,\n"
                "  partial-word, or overflowing extents report an error.\n"
                "  Numeric addresses, labels, and symbol offsets scan all remaining\n"
                "  executable words from the address, skipping gaps and non-code ranges.\n"
                "  Raw images and addresses in mapped data scan to the end of their\n"
                "  containing segment. Trailing partial words are skipped.\n\n"
                "With count:\n"
                "  Scan 1.." STRINGIFY(CLI_DISASSEMBLE_MAX_COUNT) " instructions linearly, even across function boundaries.\n"
                "  Count measures instructions; symbol offsets measure bytes.\n\n"
                "Rows show compact hex addresses, full symbol labels, and eight-digit\n"
                "raw words. Function and counted scans align the raw words and assembly.\n"
                "Unsupported or invalid words become annotated .inst rows. Unreadable\n"
                "memory stops the scan, retaining earlier output. Branches and returns\n"
                "do not change the scan direction. Stripped images accept numeric scans.\n\n"
                "Long interactive output uses less. Space/Enter moves forward, b moves\n"
                "back, / searches, and q returns to the CLI. See help usage for details.\n\n"
                "Examples:\n"
                "  disassemble --all\n"
                "  disassemble main\n"
                "  disassemble main+0x10 4\n"
                "  disassemble 0x10000\n"
                "  disassemble 0x10000 16\n",
        .usage = "disassemble --all | <vaddr|symbol> [count]", .min_args = 1, .max_args = 2
    },
    {
        .id = CLI_COMMAND_CFG, .name = "cfg",
        .summary = "Show reachable basic blocks and edges",
        .help = "Requires a loaded image and a four-byte-aligned mapped address.\n"
                "A symbol selects the starting address. Discovery can cross symbol boundaries.\n"
                "The limit counts distinct instruction fetch attempts, including unreadable\n"
                "addresses. Range: 1.." STRINGIFY(CLI_CFG_MAX_INSTRUCTIONS)
                ", default " STRINGIFY(CLI_CFG_DEFAULT_INSTRUCTIONS) ".\n"
                "Blocks show their instructions and outgoing edges. Calls record their target\n"
                "and follow only the possible continuation. Register targets stay unresolved.\n"
                "Addresses use compact hexadecimal spelling, matching branch operands.\n"
                "ERET ends its block with an unresolved exception link register (ELR_ELx).\n"
                "UDF and SMC end their blocks with unresolved exception vectors.\n"
                "Unsupported or invalid words stop their path. Edges show unreadable or\n"
                "limited targets, and long interactive output uses less.\n\n"
                "Add --graph for a UTF-8 diagram. T marks a taken branch and F marks\n"
                "fallthrough. When an arrow cannot fit, its edge still names the target.\n"
                "The diagram needs at least " STRINGIFY(CLI_CFG_GRAPH_MIN_COLUMNS)
                " terminal columns. Batch and redirected\n"
                "output use 80 columns.\n\n"
                "Examples:\n"
                "  cfg main\n"
                "  cfg main --graph\n"
                "  cfg 0x1000 16\n",
        .usage = "cfg <vaddr|symbol> [instruction_limit] [--graph]", .min_args = 1, .max_args = 3
    },
    {
        .id = CLI_COMMAND_LOGLEVEL, .name = "loglevel",
        .summary = "Show or change diagnostic verbosity",
        .help = "Without an argument, show the current minimum diagnostic severity.\n"
                "Choose debug, info (default), or error to change it for this process.\n"
                "Diagnostics go to stderr; command results go to stdout.\n"
                "Works without a loaded image and does not suppress command output.\n\n"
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
                "Use help sysreg <register> for a dedicated system register page.\n"
                "Use help usage for input rules, addresses, keyboard controls, and batch mode.\n"
                "Help works without a loaded ELF. Long interactive pages use less.\n\n"
                "Examples:\n"
                "  help\n"
                "  help disassemble\n"
                "  help usage\n",
        .usage = "help [command|usage]\n       help sysreg <register>", .min_args = 0, .max_args = 2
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

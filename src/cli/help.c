/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>

#include "a64/a64.h"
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
    "  Raw files use mapped byte addresses starting at the supplied load base.\n"
    "  Addresses and counts accept decimal, hexadecimal (0x), or octal (0).\n"
    "  Symbol names are exact and case-sensitive. Use symbols to list usable names.\n"
    "  Addresses accept symbol+offset or symbol-offset, such as main+0x10.\n"
    "  Exact names win before offset parsing. Offsets are unsigned byte counts;\n"
    "  arithmetic cannot wrap. Decode, disassemble, and cfg require 4-byte alignment.\n"
    "  Read counts measure bytes, or values when --u16, --u32, or --u64 is supplied.\n"
    "  Disassembly counts words, and cfg limits fetch attempts.\n\n"
    "Display of names\n"
    "  Control bytes and malformed UTF-8 in paths and ELF names appear as\n"
    "  literal \\xHH escapes. Lookups still use the original name bytes.\n\n"
    "Terminal controls\n"
    "  The startup logo spins, then sweeps light left to right on color terminals.\n"
    "  A Greek key scrolls beside it when the terminal has room, then stops.\n"
    "  Set NO_COLOR to skip lighting; Ctrl-C skips either animation.\n"
    "  Tab completes commands, help topics, print selectors, log levels, load\n"
    "  paths, AArch64 register names for sysreg, and usable symbols for read,\n"
    "  decode, disassemble, and cfg.\n"
    "  Up/Down recalls the last 100 commands. Ctrl-R searches command history.\n"
    "  Right Arrow leaves the current search match on the command line to edit.\n"
    "  Ctrl+Left and Ctrl+Right move to the previous or next word boundary.\n"
    "  Interactive history persists in $XDG_STATE_HOME/briareos/history, or\n"
    "  $HOME/.local/state/briareos/history when XDG_STATE_HOME is unset/invalid.\n"
    "  Blank/cancelled/overlong input and batch/script commands are not saved.\n"
    "  Storage errors disable saving for this session; memory recall still works.\n"
    "  Ctrl-C cancels the current edit/work and preserves the loaded image.\n"
    "  Ctrl-D at an empty prompt exits.\n\n"
    "Paging\n"
    "  Long interactive symbol, disassembly, CFG, and help output opens in less.\n"
    "  Space: next page. Enter: next line. b: previous page. /: search.\n"
    "  q or Ctrl-C: close the viewer and return to the CLI.\n"
    "  Short output prints directly. If less cannot start, output prints in full.\n"
    "  Batch, script, and redirected output is never paged.\n\n"
    "Batch mode and diagnostics\n"
    "  Piped stdin selects batch mode. --batch forces it; --script FILE reads\n"
    "  commands from a file (--script - uses stdin). No banner or prompt is shown.\n"
    "  Run briareos -d FILE to write an ELF's executable disassembly to stdout.\n"
    "  Command failures continue with status 1 retained; I/O failures stop.\n"
    "  Exit status: 0 success, 1 command/I/O failure, 2 bad startup options,\n"
    "  130 for SIGINT in batch mode.\n"
    "  Results go to stdout; diagnostics go to stderr. Default log level is info.\n"
    "  Use loglevel debug|info|error or the --log-level startup option to change it.\n"
    "  briareos --help lists startup options; --version prints the version.\n\n"
    "Use help <command> for syntax, defaults, and examples.\n";

static const char vbar_el3_help[] =
    "VBAR_EL3 - Vector Base Address Register for Exception Level 3\n\n"
    "Purpose\n"
    "  Holds the start address of EL3's exception vector table. When the CPU\n"
    "  takes an exception to EL3, it starts executing at the matching entry.\n\n"
    "Read the vector table\n"
    "  Each entry address is the base plus its row and column offsets.\n"
    "  The base is 2 KiB-aligned, so bits [10:0] must be zero.\n"
    "  EL3 SP_EL0 and EL3 SP_EL3 show which stack pointer EL3 was using.\n"
    "  Lower AArch64 (64-bit execution) and Lower AArch32 (32-bit execution)\n"
    "  apply to exceptions from below EL3. Use EL2's state if EL2 is implemented\n"
    "  and enabled for the source Security state. Otherwise use EL1's state.\n\n"
    "Example\n"
    "  sysreg vbar_el3 0xe095800\n"
    "  A lower AArch64 synchronous exception starts at 0xe095c00 (+0x400).\n";

static const char isr_el1_help[] =
    "ISR_EL1 - Interrupt Status Register\n\n"
    "Purpose\n"
    "  Shows which IRQ, FIQ, or SError events are pending when read. Masking\n"
    "  and routing controls affect when and where a pending event is taken.\n\n"
    "Fields\n"
    "  A  [8]   SError pending\n"
    "  I  [7]   IRQ pending\n"
    "  F  [6]   FIQ pending\n"
    "  IS [10]  Superpriority IRQ pending, with FEAT_NMI\n"
    "  FS [9]   Superpriority FIQ pending, with FEAT_NMI\n"
    "  A set bit indicates a pending event. The execution context and routing\n"
    "  controls can select virtual interrupt status or delegated SError status.\n\n"
    "Example\n"
    "  sysreg isr_el1 0x100\n"
    "  In this value, bit 8 is set, indicating a pending SError.\n";

static const char spsel_help[] =
    "SPSel - Stack Pointer Select\n\n"
    "Purpose\n"
    "  Exposes PSTATE.SP, which selects the stack pointer used by instructions\n"
    "  that refer to SP. At EL0, SP always refers to SP_EL0. Access to SPSel\n"
    "  is available at EL1, EL2, and EL3 in AArch64 state.\n\n"
    "Fields\n"
    "  SP   [0]     0 = SP_EL0, 1 = SP of the current exception level\n"
    "  RES0 [63:1]  Reserved; reads return zero\n\n"
    "  Current EL | SPSel = 0 | SPSel = 1\n"
    "  -----------+-----------+----------\n"
    "  EL1        | SP_EL0    | SP_EL1\n"
    "  EL2        | SP_EL0    | SP_EL2\n"
    "  EL3        | SP_EL0    | SP_EL3\n\n"
    "Example\n"
    "  msr spsel, #1    Select the current EL's stack pointer.\n"
    "  sysreg spsel 1   Interpret that selection.\n";

static const char scr_el3_help[] =
    "SCR_EL3 - Secure Configuration Register for Exception Level 3\n\n"
    "Purpose\n"
    "  EL3 firmware configures the Security and execution states of lower\n"
    "  exception levels, routes exceptions, and controls instruction traps.\n"
    "  Before ERET, SCR_EL3 works alongside SPSR_EL3 (return processor state)\n"
    "  and ELR_EL3 (return address).\n\n"
    "Security state\n"
    "  NS  [0]   Non-secure selector\n"
    "  NSE [62]  Non-secure extension, with FEAT_RME\n"
    "  Without FEAT_RME, NS=0 selects Secure and NS=1 selects Non-secure.\n"
    "  With FEAT_RME (Realm Management Extension), interpret both bits.\n\n"
    "  NSE | NS | Lower-level Security state\n"
    "  ----+----+--------------------------\n"
    "   0  |  0 | Secure\n"
    "   0  |  1 | Non-secure\n"
    "   1  |  0 | Reserved\n"
    "   1  |  1 | Realm\n\n"
    "Other fields interpreted by sysreg\n"
    "  Field Bit   Effect\n"
    "  EEL2  [18]  1 enables Secure EL2 (FEAT_SEL2).\n"
    "  TWE   [13]  1 traps eligible WFE instructions from lower ELs to EL3.\n"
    "  TWI   [12]  1 traps eligible WFI instructions from lower ELs to EL3.\n"
    "  ST    [11]  0 traps Secure AArch64 EL1 physical secure timer accesses\n"
    "              to EL3 when Secure EL2 is disabled. 1 disables that trap.\n"
    "  RW    [10]  Execution state for the next lower EL (where configurable):\n"
    "              0 = AArch32, 1 = AArch64. EL2 can then configure EL1.\n"
    "  SIF   [9]   1 blocks Secure instruction fetches from memory marked\n"
    "              Non-secure by stage 1 translation.\n"
    "  HCE   [8]   1 enables HVC at EL3 if EL2 exists, and at EL1/EL2 if\n"
    "              EL2 is enabled in the current Security state.\n"
    "  SMD   [7]   1 disables SMC, subject to higher-priority traps.\n"
    "  EA    [3]   1 routes External aborts and physical SError to EL3.\n"
    "  FIQ   [2]   1 routes physical FIQ to EL3.\n"
    "  IRQ   [1]   1 routes physical IRQ to EL3.\n"
    "  With EA, FIQ, and IRQ clear, the corresponding events originating\n"
    "  below EL3 are handled at lower exception levels.\n"
    "  Actual behavior depends on implemented features, exception masks, and\n"
    "  other controls. Additional SCR_EL3 fields are architecture-dependent.\n\n"
    "Example\n"
    "  sysreg scr_el3 0x531\n"
    "  NS=1, RW=1, HCE=1 select Non-secure, AArch64 at the next lower EL,\n"
    "  and permit HVC where applicable. Bits [5:4] are reserved ones.\n"
    "  NSE=0 and EA=FIQ=IRQ=0. The return EL is selected by SPSR_EL3.\n";

/* ESR_EL3 exception classes from Arm DDI 0487 M.a.a, section D24.2.47. */
static const char esr_el3_help[] =
    "ESR_EL3 - Exception Syndrome Register for Exception Level 3\n\n"
    "Purpose\n"
    "  Records why an exception was taken to EL3. Start with the exception\n"
    "  class, which tells you how to interpret the syndrome fields.\n\n"
    "Fields\n"
    "  EC   [31:26]  Exception class\n"
    "  IL   [25]     Instruction length indicator for applicable classes\n"
    "  ISS  [24:0]   Syndrome details defined by the exception class\n"
    "  ISS2 [55:32]  Extra details when defined for the class and CPU features\n"
    "  For a Data Abort, ISS bits [5:0] give the Data Fault Status Code.\n\n"
    "Example\n"
    "  sysreg esr_el3 0x5e000000\n"
    "  Extract EC with (value >> 26) & 0x3f.\n"
    "  EC is 0x17, an AArch64 Secure Monitor Call (SMC). IL is 1 for the\n"
    "  32-bit instruction, and the SMC immediate in ISS[15:0] is zero.\n\n"
    "Exception classes (EC)\n"
    "  Code  Meaning\n"
    "  0x00  Unknown cause, such as an undefined instruction\n"
    "  0x01  Trap on a wait instruction such as WFI or WFE\n"
    "  0x03  AArch32 MCR or MRC trap on coprocessor 15\n"
    "  0x04  AArch32 MCRR or MRRC trap on coprocessor 15\n"
    "  0x05  AArch32 MCR or MRC trap on coprocessor 14\n"
    "  0x06  AArch32 LDC or STC trap\n"
    "  0x07  FP, Advanced SIMD, SVE, or SME access trapped by FP controls\n"
    "  0x09  Trap on a pointer authentication instruction (FEAT_PAuth)\n"
    "  0x0a  Other trapped instruction (FEAT_LS64)\n"
    "  0x0c  AArch32 MRRC trap on coprocessor 14\n"
    "  0x0d  Branch target check failure (FEAT_BTI)\n"
    "  0x0e  Illegal execution state\n"
    "  0x13  AArch32 secure monitor call (SMC)\n"
    "  0x14  128-bit system instruction trap (FEAT_SYSREG128 or FEAT_SYSINSTR128)\n"
    "  0x15  AArch64 supervisor call (SVC)\n"
    "  0x16  AArch64 hypervisor call (HVC)\n"
    "  0x17  AArch64 secure monitor call (SMC)\n"
    "  0x18  AArch64 MSR, MRS, or other system instruction trap\n"
    "  0x19  SVE access trap (FEAT_SVE)\n"
    "  0x1c  Pointer authentication failed (FEAT_FPAC)\n"
    "  0x1d  SME access trap or invalid SME instruction state (FEAT_SME)\n"
    "  0x1e  Granule protection check failed (FEAT_RME)\n"
    "  0x1f  Implementation-defined exception taken to EL3\n"
    "  0x20  Instruction Abort from a lower EL\n"
    "  0x21  Instruction Abort within EL3\n"
    "  0x22  Misaligned program counter (PC)\n"
    "  0x24  Data Abort from a lower EL\n"
    "  0x25  Data Abort within EL3\n"
    "  0x26  Misaligned stack pointer (SP)\n"
    "  0x27  Memory copy or set instruction exception (FEAT_MOPS)\n"
    "  0x2c  AArch64 floating-point exception on CPUs that support FP trapping\n"
    "  0x2d  Guarded Control Stack exception (FEAT_GCS)\n"
    "  0x2f  SError\n"
    "  0x3c  AArch64 BRK executed at EL3\n"
    "  0x3d  Profiling event (FEAT_EBEP, FEAT_SPE_EXC, or FEAT_TRBE_EXC)\n\n"
    "  Other EC values are reserved in Arm DDI 0487 M.a.a. Which classes\n"
    "  reach EL3 depends on exception routing and CPU features.\n";

/* Match canonical names from the A64 catalog for dispatch and completion. */
static const struct {
    const char *name;
    const char *text;
} sysreg_help_pages[] = {
    {"vbar_el3", vbar_el3_help},
    {"isr_el1", isr_el1_help},
    {"esr_el3", esr_el3_help},
    {"spsel", spsel_help},
    {"scr_el3", scr_el3_help},
};

const char *cli_sysreg_help_page(const char *name) {
    if (name == NULL)
        return NULL;
    for (size_t i = 0; i < sizeof(sysreg_help_pages) / sizeof(sysreg_help_pages[0]); i++) {
        if (strcmp(name, sysreg_help_pages[i].name) == 0)
            return sysreg_help_pages[i].text;
    }
    return NULL;
}

/**
 * Render the selected help page without requiring or modifying a loaded image.
 *
 * @param out Borrowed destination, neither flushed nor closed.
 * @param topic NULL for the compact list, "usage", or an exact command name.
 * @param subtopic Optional register name or selector after "sysreg".
 * @param err Optional error output. Invalid topics are rejected before printing.
 * @return SUCCESS or FAILURE; caller must also check buffered writes on flush.
 */
int cli_fprint_help(FILE *out, const char *topic, const char *subtopic, err_t *err) {
    if (out == NULL) {
        err_set(err, ERR_BAD_INPUT, "invalid help output stream");
        return FAILURE;
    }
    if (subtopic != NULL) {
        if (topic == NULL || strcmp(topic, "sysreg") != 0) {
            err_set(err, ERR_BAD_INPUT, "usage: %s", cli_find_command("help")->usage);
            return FAILURE;
        }
        a64_system_register_t reg;
        const char *name = NULL;
        if (a64_parse_system_register(subtopic, &reg))
            name = a64_system_register_name(&reg);
        const char *page = cli_sysreg_help_page(name);
        if (page == NULL) {
            err_set(err, ERR_BAD_INPUT, "no sysreg help page for '%s'; use help sysreg", subtopic);
            return FAILURE;
        }
        fputs(page, out);
    } else if (topic == NULL) {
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

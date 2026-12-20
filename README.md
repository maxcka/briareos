# Briareos

Briareos is a command-line static analysis tool for AArch64 ELF files and raw
binaries.

## Features

- **ELF inspection:** Load AArch64 executables, PIE binaries, and shared objects; inspect ELF headers, sections, and memory mappings.
- **Dynamic ELF inspection:** Recover dynamic symbols in sectionless ELF files,
  list supported dynamic relocations, and label imports for recognized PLT stubs.
- **Raw images:** Load a flat AArch64 file at an explicit address for mapped
  reads, disassembly, and CFG inspection.
- **Symbol lookup:** List and filter functions, objects, and labels; resolve symbols and offsets to addresses.
- **Memory inspection:** Read mapped memory by virtual address or symbol,
  with hexadecimal/ASCII output or unsigned 16-, 32-, and 64-bit values.
- **Disassembly:** Decode individual A64 instructions, disassemble functions
  and address ranges, or stream an executable ELF listing for shell filtering.
- **Control flow:** Build bounded graphs from an address or symbol and show
  the blocks and edges as a text listing or UTF-8 terminal diagram.
- **System registers:** Look up AArch64 register selectors and interpret
  selected fields in supplied EL3 register values and SPSel.
- **Interactive CLI:** Tab completion, persistent command history, searchable recall, built-in help, and paged output.
- **Batch processing:** Execute commands from scripts or piped input, with exit statuses for automation.

Instruction coverage is partial; see [Scope and Limitations](#scope-and-limitations).

## Build

Briareos supports 64-bit little-endian Linux hosts. Building requires GCC, GNU Make, and libedit development headers. Install `less` for interactive paging.

On Ubuntu or Debian:

```sh
sudo apt install build-essential libedit-dev less
make -C src
```

This produces the `briareos` executable at the repository root and static libraries under `lib/`.

To also build tests, ELF fixtures, and AArch64 examples:

```sh
sudo apt install python3 gcc-aarch64-linux-gnu binutils-aarch64-linux-gnu
make
```

## Quick Start

After a full build, start the CLI:

```sh
./briareos
```

Type `exit` when you’re done.

### Inspect an ELF file

Load an example ELF binary and inspect it:

```text
load examples/example3/example3
print image
print maps
print sections
print relocs
symbols --type function
decode main
disassemble main
disassemble main+0x10 4
cfg main
```

`disassemble main` uses the function's recorded size. An explicit count
selects 1–256 instructions. An address or symbol offset alone scans the
remaining executable code, or the rest of the containing mapping for raw
images and mapped data.

Addresses correspond to ELF virtual addresses, without runtime load bias. Briareos accepts exact, case-sensitive symbol names, numeric addresses such as `0x10000`, and symbol-relative byte offsets such as `main+0x10`.

Decoding, disassembly, and CFG entry addresses require four-byte alignment.
Stripped binaries can still be inspected using numeric addresses. Use
`disassemble --all` to disassemble all file-backed executable ranges of the
loaded ELF.

### Draw a control-flow graph

The CFG fixture includes a small function that returns 0 for a zero input
and 1 otherwise. Draw its two possible paths.

```text
load tests/data/valid/cfg_sample.elf
cfg cfg_is_nonzero --graph
```

```text
  ┌─────────────────────┐
  │ B0 @ 0x108c         │
  │ cbz w0, 0x1098      │
  │ T branch -> B1      │
  │ F fallthrough -> B2 │
  └┬───────────────────┬┘
   │T                 F└─────────────┐
   │                                 │
   │                                 │
   ▼                                 ▼
  ┌┴───────────────────────────┐    ┌┴───────────────────────────┐
  │ B1 @ 0x1098                │    │ B2 @ 0x1090                │
  │ movz w0, #0x0              │    │ movz w0, #0x1              │
  │ ret                        │    │ ret                        │
  │ return -> x30 (unresolved) │    │ return -> x30 (unresolved) │
  └────────────────────────────┘    └────────────────────────────┘
```

The `cbz` instruction in `B0` branches to `B1` if `w0` is zero.
Otherwise, execution falls through to `B2`. Each path returns its own value.

CFG diagrams require a UTF-8 locale and at least 20 terminal columns. Plain
`cfg` gives a listing in any locale. When an arrow cannot fit the diagram,
the block's outgoing edge text still identifies its target.

### Load a flat binary

To inspect a flat binary at a supplied address, use the raw fixture.

```text
load --raw tests/data/valid/raw_sample.bin 0x2345000
read 0x2345000 4
read 0x2345000 2 --u64
cfg 0x2345000
```

The first read displays four bytes in hexadecimal and ASCII. The second
reads two consecutive 64-bit little-endian unsigned values. The default byte
count is four. The `--u16`, `--u32`, and `--u64` formats count values (default
one), with a total limit of 256 bytes. Reads can be unaligned and must fit
within one mapped segment. Raw images also support `print image` and `print maps`.

### Inspect a system register

Arm64 system registers hold CPU settings and status. Use `sysreg` to look up
a register's encoding and interpret a supplied value, such as one captured
from a debugger.

```text
sysreg SPSR_EL3 0x3c9
```

```text
spsr_el3 (s3_6_c4_c0_0)
Value: 0x00000000000003c9
  M [4:0] = 0x9  AArch64 EL2h (SP_EL2)
  N [31] = 0  Saved negative flag
  Z [30] = 0  Saved zero flag
  C [29] = 0  Saved carry flag
  V [28] = 0  Saved overflow flag
  D [9] = 1  Saved debug exception mask
  A [8] = 1  Saved SError mask
  I [7] = 1  Saved IRQ mask
  F [6] = 1  Saved FIQ mask
```

`SPSR_EL3` holds saved processor state for an exception return. Here,
`0x3c9` selects AArch64 EL2h with stack pointer `SP_EL2` and all four
exception masks set. Use `help sysreg` for available options.

## Commands

| Command | Purpose |
| --- | --- |
| `load <filename>` | Load or replace the current ELF image |
| `load --raw <filename> <base>` | Map a flat binary at an explicit base address |
| `print <ehdr\|phdrs\|image\|maps\|sections\|relocs>` | Display image details, mappings, or ELF metadata |
| `symbols [--prefix text] [--type function\|object\|label] [--limit count]` | List and filter symbols |
| `read <vaddr\|symbol> [num] [--u16\|--u32\|--u64]` | Read bytes or unsigned integer values; maximum 256 bytes |
| `decode <vaddr\|symbol>` | Decode a single A64 instruction |
| `sysreg <name\|selector> [value]` | Look up a register and interpret a supplied value |
| `disassemble --all \| <vaddr\|symbol> [count]` | Disassemble a function, remaining code, an explicit count, or all executable ELF ranges |
| `cfg <vaddr\|symbol> [instruction_limit] [--graph]` | Show reachable blocks and edges as a listing or diagram |
| `loglevel [debug\|info\|error]` | Display or change diagnostic verbosity |
| `help [command\|usage]` | Display command help or general usage information |
| `help sysreg <name\|selector>` | Display register-specific help |
| `exit` | Exit the CLI |

Use `help disassemble` for command syntax and examples, or `help usage` for input rules, keyboard controls, and batch behavior. Paths containing spaces can be quoted, for example `load "path with spaces/program.elf"`.

### Interactive CLI

Tab completion is available for commands, filenames, loaded symbols, and
system register names. Up/Down recalls command history, while Ctrl-R searches
it. Right Arrow accepts a search match for editing. Ctrl+Left and Ctrl+Right
move by words. Ctrl-C cancels the current edit or inspection, and Ctrl-D exits
at an empty prompt.

Up to 100 accepted interactive commands persist across sessions in
`$XDG_STATE_HOME/briareos/history`, falling back to
`$HOME/.local/state/briareos/history` when `XDG_STATE_HOME` is unset, empty,
or relative.

## Batch and Scripts

Piped input automatically selects batch mode. The `--batch` option selects
it explicitly. Both forms suppress the banner and interactive prompts.

```sh
printf 'load examples/example3/example3\ndisassemble main\nexit\n' | ./briareos
```

For a whole-ELF listing, use the startup shortcut `-d FILE` (or
`--disassemble FILE`). It prints disassembly of complete aligned words in
allocated executable sections directly to stdout. For sectionless ELF images
it uses the file-backed bytes of executable load segments.

```sh
./briareos -d examples/example3/example3
```

You can also execute commands from a script or configure the initial log level:

```sh
./briareos --script commands.txt
./briareos --log-level error --script commands.txt
```

`--script -` reads from standard input. Paths are resolved relative to the process's working directory.

Command output is written to stdout, while diagnostics are written to stderr. In batch mode, command errors do not stop execution, but result in a nonzero exit status. Input/output failures terminate execution.

| Exit status | Meaning |
| --- | --- |
| `0` | Success or normal interactive exit |
| `1` | Batch command failure or fatal input/output/startup error |
| `2` | Invalid startup options |
| `130` | Batch execution interrupted by SIGINT (Ctrl-C) |

## Scope and Limitations

- **Images:** Little-endian AArch64 ELF64 (`ET_EXEC`, `ET_DYN`) and flat
  binaries. The loader reports relocations without applying them. Limits are
  512 MiB of mapped memory and 128 MiB of section and symbol metadata.
- **Instructions:** Partial A64 coverage ([supported encodings](isa/a64/encodings.json)).
  Unsupported or invalid words appear as annotated `.inst` directives in
  disassembly listings.
- **CFG:** Bounded static discovery (256 fetch attempts by default, maximum
  4,096). Calls record their targets and follow possible return paths.
  Indirect and exception destinations remain unresolved.

## License

Briareos is licensed under the [Apache License, Version 2.0](LICENSE).
See [NOTICE](NOTICE) and [third-party notices](THIRD_PARTY_NOTICES.md).

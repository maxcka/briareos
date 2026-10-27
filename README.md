# Briareos

Briareos is a command-line tool for static analysis of AArch64 ELF binaries.
It features an ELF loader and an ARM A64 instruction disassembler.

## Features

- **ELF inspection:** Load AArch64 executables, PIE binaries, and shared objects; inspect ELF headers, sections, and memory mappings.
- **Symbol lookup:** List and filter functions, objects, and labels; resolve symbols and offsets to addresses.
- **Memory inspection:** Read mapped memory by virtual address or symbol, with hexadecimal and ASCII output.
- **Disassembly:** Decode individual A64 instructions or disassemble functions and address ranges, with raw instruction words and symbol labels.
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

Fixture directories are created automatically.

## Quick Start

After a full build, start the CLI:

```sh
./briareos
```

Load an example ELF binary and inspect it:

```text
load examples/example3/example3
print image
print maps
symbols --type function
decode main
disassemble main
disassemble main+0x10 4
exit
```

`disassemble main` disassembles the entire function using its recorded symbol size. When an explicit instruction count is provided, disassembly is limited to that many instructions (1–256). Numeric addresses and symbol offsets default to 16 instructions when no count is specified.

Addresses correspond to ELF virtual addresses, without runtime load bias. Briareos accepts exact, case-sensitive symbol names, numeric addresses such as `0x10000`, and symbol-relative byte offsets such as `main+0x10`.

Decoding and disassembly require four-byte alignment. Stripped binaries can still be inspected using numeric addresses.

## Commands

| Command | Purpose |
| --- | --- |
| `load <filename>` | Load or replace the current ELF image |
| `print <ehdr\|phdrs\|image\|maps\|sections>` | Display ELF headers, image details, memory mappings, or sections |
| `symbols [--prefix text] [--type function\|object\|label] [--limit count]` | List and filter symbols |
| `read <vaddr\|symbol> [size]` | Read memory in hexadecimal and ASCII; default 4 bytes, maximum 256 |
| `decode <vaddr\|symbol>` | Decode a single A64 instruction |
| `disassemble <vaddr\|symbol> [count]` | Disassemble a function or instruction range |
| `loglevel [debug\|info\|error]` | Display or change diagnostic verbosity |
| `help [command\|usage]` | Display command help or general usage information |
| `exit` | Exit the CLI |

Use `help disassemble` for command syntax and examples, or `help usage` for input rules, keyboard controls, and batch behavior. Paths containing spaces can be quoted, for example `load "path with spaces/program.elf"`.

### Interactive CLI

Tab completion is available for commands, filenames, and loaded symbols. Up/Down recalls command history, while Ctrl-R searches it. Ctrl-C cancels the current edit or inspection, and Ctrl-D exits at an empty prompt.

Long disassembly output and help pages open in `less`; press **q** to return to the CLI.

The last 100 interactive commands persist across sessions in `$XDG_STATE_HOME/briareos/history`, falling back to `$HOME/.local/state/briareos/history` when `XDG_STATE_HOME` is unset, empty, or relative.

## Batch and Scripts

Piped input automatically selects batch mode, without a banner or interactive prompts:

```sh
printf 'load examples/example3/example3\ndisassemble main\nexit\n' | ./briareos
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

The loader supports little-endian AArch64 ELF64 binaries of types `ET_EXEC` and `ET_DYN`, including executables, PIE binaries, and shared objects. It maps loadable segments and reads optional section and symbol tables.

Instruction coverage is partial. Supported instructions include integer arithmetic, logical and bitfield operations, branches, address construction, loads/stores, and selected scalar floating-point and SIMD operations. The complete list of supported encodings is available in [isa/a64/encodings.json](isa/a64/encodings.json).

Disassembly proceeds linearly through branches and returns. Unsupported or invalid instruction words are displayed as annotated `.inst` directives, while unreadable memory terminates the scan. The formatter uses base instruction mnemonics rather than general aliases.

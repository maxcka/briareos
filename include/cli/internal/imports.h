/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CLI_INTERNAL_IMPORTS_H
#define CLI_INTERNAL_IMPORTS_H

#include "a64/a64.h"
#include "loader/loader.h"

/**
 * Identify an imported function from an exact standard AArch64 PLT stub.
 * @param ldr Borrowed image, or NULL to disable annotations.
 * @param address Virtual address of the possible stub.
 * @return Borrowed dynamic symbol name, or NULL when no association is proven.
 */
const char *cli_import_at_stub(loader_t *ldr, uint64_t address);

/**
 * Print a bounded ASCII preview of an untrusted import name.
 * @param out Borrowed destination stream.
 * @param name Borrowed NUL-terminated symbol name.
 * @param err Optional write diagnostic.
 * @return SUCCESS or FAILURE; writes may leave partial output.
 */
int cli_fprint_import_name(FILE *out, const char *name, err_t *err);

/**
 * Print an instruction with an import annotation when its target is proven.
 * @param out Borrowed destination stream.
 * @param ldr Borrowed image with executable bytes and relocations.
 * @param insn Borrowed decoded instruction.
 * @param err Optional print diagnostic.
 * @return SUCCESS or FAILURE; writes may leave partial output.
 */
int cli_fprint_insn_with_import(FILE *out, loader_t *ldr, const a64_insn_t *insn, err_t *err);

#endif

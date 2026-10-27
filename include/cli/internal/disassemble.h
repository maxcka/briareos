/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CLI_INTERNAL_DISASSEMBLE_H
#define CLI_INTERNAL_DISASSEMBLE_H

#include <stddef.h>
#include <stdio.h>

#include "loader/loader.h"

#define CLI_DISASSEMBLE_DEFAULT_COUNT 16
#define CLI_DISASSEMBLE_MAX_COUNT 256

/**
 * Print consecutive AArch64 instructions from a mapped ELF virtual address.
 *
 * Rows contain address, optional function/object name and offset, raw word,
 * and assembly. Symbol labels are padded to the widest readable row in this
 * request so raw words and assembly start in shared columns. Names are retained
 * in full; padding measures label bytes. Unsupported, unallocated, and
 * unpredictable words produce annotated .inst rows and do not stop the scan. Each word must fit one mapped
 * segment; consecutive words may occupy adjacent segments. Symbols do not
 * bound the scan, and branch/return instructions do not change its direction.
 *
 * @param out Caller-owned stream; not flushed or closed here.
 * @param ldr Loader supplying mapped bytes and optional symbol metadata.
 * @param address Four-byte-aligned starting virtual address in bytes.
 * @param count Number of instructions, from 1 through CLI_DISASSEMBLE_MAX_COUNT.
 * @param err Optional error object populated on failure.
 * @return SUCCESS after printing all requested rows, or FAILURE for bad
 *         arguments/range overflow, a fetch error, an internal decode error,
 *         an output error, or ERR_INTERRUPTED at a row boundary. Argument/range
 *         failures print nothing; later failures preserve preceding rows and may
 *         leave a partial output row.
 */
int cli_fprint_disassembly(FILE *out, loader_t *ldr, Elf64_Addr address,
                            size_t count, err_t *err);

/**
 * Print an exact function's recorded extent in bounded instruction chunks.
 *
 * One measured label width applies across every chunk in the function.
 *
 * @param out Caller-owned stream, neither flushed nor closed.
 * @param ldr Borrowed image with optional symbol metadata.
 * @param name Exact ordinary STT_FUNC name, without address expressions.
 * @param err Optional error output. Invalid extents fail before output; later
 *            failures retain earlier rows and may leave a partial current row.
 * @return SUCCESS or FAILURE. No boundaries are inferred for missing, zero,
 *         overflowing, unaligned, or partial-word extents.
 */
int cli_disassemble_function(FILE *out, loader_t *ldr, const char *name, err_t *err);

#endif

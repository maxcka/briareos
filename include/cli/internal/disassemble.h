/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CLI_INTERNAL_DISASSEMBLE_H
#define CLI_INTERNAL_DISASSEMBLE_H

#include <stddef.h>
#include <stdio.h>

#include "loader/loader.h"

#define CLI_DISASSEMBLE_MAX_COUNT 256

/**
 * Print consecutive AArch64 instructions from a mapped ELF virtual address.
 *
 * Rows contain a compact hexadecimal address, optional function/object name
 * and offset, eight-digit raw word, and assembly. Space after the address and
 * full label aligns the raw-word and assembly columns. Unsupported,
 * unallocated, and unpredictable words produce annotated .inst rows.
 * Each word must fit within one mapped segment. The scan can continue across
 * adjacent segments and symbol boundaries, advancing through branches and returns.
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
 * One measured address-column width applies across every chunk in the function.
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

/**
 * Stream disassembly beginning at a specified mapped address.
 *
 * An executable ELF address selects complete file-backed instruction words
 * at or above that address, using the same ranges and order as --all. Raw
 * images and other mapped addresses use the remainder of the containing
 * segment, including mapped zero-fill bytes. Trailing partial words are skipped.
 *
 * @param out Caller-owned stream, never flushed or closed here.
 * @param ldr Borrowed loaded image and its metadata.
 * @param address Four-byte-aligned starting virtual address in bytes.
 * @param err Optional diagnostic populated on failure.
 * @return SUCCESS or FAILURE for an invalid starting word or range,
 *         cancellation, internal decode error, or output error. Earlier
 *         rows remain visible on failure.
 */
int cli_disassemble_from_address(FILE *out, loader_t *ldr, Elf64_Addr address, err_t *err);

/**
 * Stream aligned words from ELF executable sections in section-header order.
 *
 * A sectionless image uses the file-backed ranges of executable load segments
 * in program-header order. Each range contributes only its complete aligned
 * words. Streaming rows use a single space after the address and label.
 *
 * @param out Caller-owned stream, never flushed or closed here.
 * @param ldr Borrowed loaded ELF image and its metadata.
 * @param err Optional diagnostic populated on failure.
 * @return SUCCESS after all eligible words, or FAILURE for an invalid range,
 *         cancellation, internal decode error, or output error. Earlier rows
 *         remain visible on failure.
 */
int cli_disassemble_elf(FILE *out, loader_t *ldr, err_t *err);

#endif

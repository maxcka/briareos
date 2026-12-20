/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CLI_INTERNAL_READ_H
#define CLI_INTERNAL_READ_H

#include "loader/loader.h"

#define CLI_READ_MAX_BYTES 256

/**
 * Read a bounded byte range, then print addressed hexadecimal and ASCII rows.
 *
 * Addresses are compact hexadecimal. Rows align to the widest address and
 * fit up to 16 bytes per line. A short read sizes its columns to the byte count.
 *
 * @param out Caller-owned output stream; neither flushed nor closed here.
 * @param ldr Borrowed image, not modified.
 * @param address ELF virtual byte address; must be mapped even for zero length.
 * @param size Byte count in 0..CLI_READ_MAX_BYTES, within one mapped segment.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE. Validation/read failures print nothing; output
 *         errors or interruption may leave partial output. Zero length prints
 *         only the count/address header. ASCII is fixed to bytes 0x20..0x7e.
 */
int cli_fprint_memory(FILE *out, loader_t *ldr, Elf64_Addr address,
                       size_t size, err_t *err);

/**
 * Print consecutive little-endian unsigned values at their fixed widths.
 *
 * Multiple values include compact addresses and aligned columns.
 * A single value prints as hexadecimal on its own.
 * @param out Caller-owned output stream, neither flushed nor closed here.
 * @param ldr Borrowed mapped image.
 * @param address Virtual byte address in one mapped segment. Unaligned reads are allowed.
 * @param size Integer width in bytes (2, 4, or 8).
 * @param count Positive number of values, at most CLI_READ_MAX_BYTES / size.
 * @param err Optional diagnostic for an invalid size, read failure, or output error.
 * @return SUCCESS or FAILURE. Invalid arguments and failed reads produce no output.
 */
int cli_fprint_memory_unsigned(FILE *out, loader_t *ldr, Elf64_Addr address,
                               size_t size, size_t count, err_t *err);

#endif

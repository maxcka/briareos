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

#endif

/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <inttypes.h>

#include "cli/internal/interrupt.h"
#include "cli/internal/read.h"

/**
 * Render raw bytes without host-endian casts or locale-dependent classification.
 *
 * @param out Caller-owned destination, not flushed/closed.
 * @param ldr Borrowed mapped image.
 * @param address Starting ELF virtual byte address.
 * @param size Bounded byte count, checked before reading or printing.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE with no output for invalid/unreadable input and
 *         possibly partial output for interruption or stream errors.
 */
int cli_fprint_memory(FILE *out, loader_t *ldr, Elf64_Addr address,
                       size_t size, err_t *err) {
    uint8_t bytes[CLI_READ_MAX_BYTES];
    if (out == NULL || ldr == NULL || size > sizeof(bytes) ||
        (size != 0 && address > UINT64_MAX - (size - 1))) {
        err_set(err, ERR_BAD_INPUT, "invalid memory display stream, image, or range");
        return FAILURE;
    }
    if (loader_read(ldr, address, bytes, size, err) != SUCCESS)
        return FAILURE;
    fprintf(out, "Read %zu byte%s at 0x%016" PRIx64 ":\n", size,
            size == 1 ? "" : "s", (uint64_t)address);
    for (size_t offset = 0; offset < size; offset += 16) {
        if (cli_interrupt_requested()) {
            err_set(err, ERR_INTERRUPTED, "memory display cancelled");
            return FAILURE;
        }
        size_t count = size - offset;
        if (count > 16)
            count = 16;
        fprintf(out, "0x%016" PRIx64 ": ", (uint64_t)address + offset);
        for (size_t i = 0; i < 16; i++) {
            if (i < count)
                fprintf(out, "%02x ", bytes[offset + i]);
            else
                fputs("   ", out);
        }
        fputs(" |", out);
        for (size_t i = 0; i < 16; i++) {
            if (i >= count) {
                fputc(' ', out);
            } else {
                uint8_t byte = bytes[offset + i];
                fputc(byte >= 0x20 && byte <= 0x7e ? byte : '.', out);
            }
        }
        fputs("|\n", out);
        if (ferror(out))
            break;
    }
    if (ferror(out)) {
        errno_set(err, ERR_IO, "failed to print memory bytes");
        return FAILURE;
    }
    return SUCCESS;
}

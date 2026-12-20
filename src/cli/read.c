/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <inttypes.h>

#include "base/internal/bytes.h"
#include "cli/internal/interrupt.h"
#include "cli/internal/read.h"

/**
 * Print a compact hexadecimal address with spaces before the row's data.
 * @param out Borrowed output stream.
 * @param address Row's virtual byte address.
 * @param width Widest rendered address in the request, including its colon.
 * @return SUCCESS or FAILURE on a write error.
 */
static int fprint_address_prefix(FILE *out, uint64_t address, int width) {
    int printed = fprintf(out, "0x%" PRIx64 ":", address);
    if (printed < 0 || fprintf(out, "%*s", width - printed + 1, "") < 0)
        return FAILURE;
    return SUCCESS;
}

/**
 * Render raw bytes with compact addresses and aligned hex and ASCII columns.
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
    const size_t row_capacity = 16;
    if (out == NULL || ldr == NULL || size > sizeof(bytes) ||
        (size != 0 && address > UINT64_MAX - (size - 1))) {
        err_set(err, ERR_BAD_INPUT, "invalid memory display stream, image, or range");
        return FAILURE;
    }
    if (loader_read(ldr, address, bytes, size, err) != SUCCESS)
        return FAILURE;
    fprintf(out, "Read %zu byte%s at 0x%" PRIx64 ":\n", size,
            size == 1 ? "" : "s", (uint64_t)address);

    size_t row_width = size < row_capacity ? size : row_capacity;
    int address_width = 0;
    if (size != 0) {
        // Row addresses increase, so the last one sets the padding width.
        uint64_t last_row = address + ((size - 1) / row_capacity) * row_capacity;
        address_width = snprintf(NULL, 0, "0x%" PRIx64 ":", last_row);
    }
    for (size_t offset = 0; offset < size; offset += row_capacity) {
        if (cli_interrupt_requested()) {
            err_set(err, ERR_INTERRUPTED, "memory display cancelled");
            return FAILURE;
        }
        size_t count = size - offset;
        if (count > row_width)
            count = row_width;
        if (fprint_address_prefix(out, (uint64_t)address + offset, address_width) != SUCCESS)
            break;
        for (size_t i = 0; i < row_width; i++) {
            if (i < count)
                fprintf(out, "%02x ", bytes[offset + i]);
            else
                fputs("   ", out);
        }
        fputs(" |", out);
        for (size_t i = 0; i < row_width; i++) {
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

/**
 * Read a complete sequence of unsigned values before formatting its rows.
 *
 * @param out Borrowed output stream, neither flushed nor closed here.
 * @param ldr Borrowed mapped image.
 * @param address Starting virtual byte address.
 * @param size Width of each value in bytes (2, 4, or 8).
 * @param count Positive number of values within the 256-byte read limit.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE. Invalid reads produce no output. Interruption
 *         or a stream error may leave earlier rows visible.
 */
int cli_fprint_memory_unsigned(FILE *out, loader_t *ldr, Elf64_Addr address,
                               size_t size, size_t count, err_t *err) {
    uint8_t bytes[CLI_READ_MAX_BYTES];
    if (out == NULL || ldr == NULL ||
        (size != 2 && size != 4 && size != 8) || count == 0 || count > sizeof(bytes) / size) {
        err_set(err, ERR_BAD_INPUT, "invalid unsigned memory display stream, image, width, or count");
        return FAILURE;
    }

    // Read the entire range before printing any values. The loader requires
    // all bytes to reside in one segment and checks address overflow.
    if (loader_read(ldr, address, bytes, count * size, err) != SUCCESS)
        return FAILURE;

    uint64_t last_address = address + (count - 1) * size;
    int address_width = snprintf(NULL, 0, "0x%" PRIx64 ":", last_address);
    for (size_t i = 0; i < count; i++) {
        if (cli_interrupt_requested()) {
            err_set(err, ERR_INTERRUPTED, "memory display cancelled");
            return FAILURE;
        }
        size_t offset = i * size;
        uint64_t value = read_le_unsigned(bytes + offset, size);
        if (count > 1 && fprint_address_prefix(out, address + offset, address_width) != SUCCESS)
            goto io_error;
        if (fprintf(out, "0x%0*" PRIx64 "\n", (int)(size * 2), value) < 0 || ferror(out))
            goto io_error;
    }
    return SUCCESS;

io_error:
    errno_set(err, ERR_IO, "failed to print unsigned memory values");
    return FAILURE;
}

/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

/* Loader-backed linear inspection; the decoder remains independent of ELF. */
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/a64.h"
#include "cli/internal/interrupt.h"
#include "cli/internal/address.h"
#include "cli/internal/disassemble.h"

/**
 * Measure the optional symbol label, including its leading space and brackets.
 *
 * @param symbol Borrowed containing symbol, or NULL for an unlabelled address.
 * @param offset Byte displacement from the symbol start; ignored for NULL.
 * @return Label width in bytes, excluding the address and following colon.
 */
static size_t symbol_label_width(const loader_symbol_t *symbol, uint64_t offset) {
    if (symbol == NULL)
        return 0;
    size_t width = strlen(symbol->name) + 3; // Leading space and angle brackets.
    if (offset != 0) {
        width += 3; // The "+0x" prefix precedes one digit per four-bit group.
        while (offset != 0) {
            width++;
            offset >>= 4;
        }
    }
    return width;
}

/**
 * Find a shared label width across the readable portion of a validated scan.
 *
 * Stop at the first unreadable word so malformed extents cannot cause an
 * unbounded metadata walk beyond mapped memory. Rendering performs its own
 * fetches and reports failures after printing earlier rows, as before. This
 * pass does not decode instructions or report a premature fetch diagnostic.
 *
 * @param ldr Borrowed image, unchanged between measurement and rendering.
 * @param address Aligned starting ELF virtual byte address.
 * @param count Positive word count with a previously validated byte span.
 * @return Maximum label width in bytes; cancellation stops measurement early
 *         and is reported by the rendering pass before its first row.
 */
static size_t measure_label_width(loader_t *ldr, Elf64_Addr address, uint64_t count) {
    size_t width = 0;
    for (uint64_t i = 0; i < count; i++) {
        if (cli_interrupt_requested())
            break;
        uint32_t word;
        if (loader_fetch_instruction(ldr, address, &word, NULL) != SUCCESS)
            break;
        uint64_t offset = 0;
        const loader_symbol_t *symbol = loader_symbol_at(ldr, address, &offset);
        size_t current = symbol_label_width(symbol, offset);
        if (current > width)
            width = current;
        if (i + 1 < count)
            address += 4;
    }
    return width;
}

/**
 * Print a row's address, optional symbol/offset, and raw instruction word.
 *
 * @param out Caller-owned destination stream.
 * @param ldr Image providing borrowed symbol records; never modified.
 * @param address Instruction virtual address in bytes.
 * @param word Raw instruction word, displayed as eight hexadecimal digits.
 * @param label_width Shared byte width of the optional labels for this request.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE with ERR_IO, possibly after partial output.
 */
static int fprint_row_prefix(FILE *out, const loader_t *ldr, Elf64_Addr address,
                             uint32_t word, size_t label_width, err_t *err) {
    uint64_t offset = 0;
    const loader_symbol_t *symbol = loader_symbol_at(ldr, address, &offset);

    if (fprintf(out, "0x%016" PRIx64, (uint64_t)address) < 0)
        goto io_error;
    if (symbol != NULL) {
        if (fprintf(out, " <%s", symbol->name) < 0)
            goto io_error;
        if (offset != 0 && fprintf(out, "+0x%" PRIx64, offset) < 0)
            goto io_error;
        if (fputc('>', out) == EOF)
            goto io_error;
    }
    if (fputc(':', out) == EOF)
        goto io_error;
    size_t current = symbol_label_width(symbol, offset);
    // Pad after the colon: keep labels intact and reserve one field separator.
    for (size_t i = current; i < label_width; i++) {
        if (fputc(' ', out) == EOF)
            goto io_error;
    }
    if (fprintf(out, " %08" PRIx32 "  ", word) < 0)
        goto io_error;
    return SUCCESS;

io_error:
    errno_set(err, ERR_IO, "failed to print disassembly row prefix");
    return FAILURE;
}

/**
 * Render a validated scan using a label width shared by the complete request.
 *
 * Keep a local decode error even if the caller omits err: unsupported/invalid
 * words are printable results, while internal decoding failures stop the scan.
 *
 * @param out Borrowed output stream, neither flushed nor closed.
 * @param ldr Borrowed image supplying bytes and stable symbol metadata.
 * @param address Aligned starting ELF virtual byte address.
 * @param count Instruction count in 1..CLI_DISASSEMBLE_MAX_COUNT; span validated.
 * @param label_width Maximum optional label width in bytes, measured beforehand.
 * @param err Optional error output, including row-boundary cancellation.
 * @return SUCCESS or FAILURE; later failures retain earlier rows and may leave
 *         a partial current row. This function performs no layout prepass.
 */
static int fprint_rows(FILE *out, loader_t *ldr, Elf64_Addr address, size_t count,
                       size_t label_width, err_t *err) {
    for (size_t i = 0; i < count; i++) {
        if (cli_interrupt_requested()) {
            err_set(err, ERR_INTERRUPTED, "disassembly cancelled");
            return FAILURE;
        }
        uint32_t word;
        a64_insn_t insn;
        err_t decode_err;
        const char *annotation = NULL;

        if (loader_fetch_instruction(ldr, address, &word, err) != SUCCESS) {
            err_ctx(err, "fetching instruction at 0x%016" PRIx64, (uint64_t)address);
            return FAILURE;
        }
        err_clear(&decode_err);
        if (a64_decode(word, address, &insn, &decode_err) != SUCCESS) {
            switch (decode_err.code) {
                case ERR_UNSUPP:
                    annotation = "unsupported";
                    break;
                case ERR_A64_UNALLOCATED:
                    annotation = "unallocated";
                    break;
                case ERR_A64_UNPREDICTABLE:
                    annotation = "unpredictable";
                    break;
                default:
                    if (err != NULL)
                        *err = decode_err;
                    err_ctx(err, "decoding instruction at 0x%016" PRIx64,
                            (uint64_t)address);
                    return FAILURE;
            }
        }
        if (fprint_row_prefix(out, ldr, address, word, label_width, err) != SUCCESS)
            return FAILURE;
        if (annotation != NULL) {
            if (fprintf(out, ".inst 0x%08" PRIx32 " // %s\n", word, annotation) < 0) {
                errno_set(err, ERR_IO, "failed to print undecoded instruction");
                return FAILURE;
            }
        } else if (a64_fprint_insn(out, &insn, err) != SUCCESS) {
            return FAILURE;
        }
        /* The final word may end at UINT64_MAX; do not advance after it. */
        if (i + 1 < count)
            address += 4;
    }
    return SUCCESS;
}

/**
 * Print a bounded linear scan, keeping fetch failures distinct from bad words.
 *
 * Validate the complete byte span before measuring labels or printing rows,
 * so advancing by four never wraps to an unrelated low address. The readable
 * prefix determines a shared label width before rendering begins.
 *
 * @param out Caller-owned destination stream; never flushed or closed.
 * @param ldr Image providing mapped instruction bytes and optional symbols.
 * @param address Four-byte-aligned starting virtual address in bytes.
 * @param count Instruction count in 1..CLI_DISASSEMBLE_MAX_COUNT.
 * @param err Optional error object populated on failure.
 * @return SUCCESS after count rows, or FAILURE for invalid input, unreadable
 *         memory, cancellation, internal decoding errors, or I/O errors. Earlier rows remain
 *         on failure; I/O errors may leave the current row partially written.
 */
int cli_fprint_disassembly(FILE *out, loader_t *ldr, Elf64_Addr address,
                            size_t count, err_t *err) {
    if (out == NULL || ldr == NULL || count == 0 ||
        count > CLI_DISASSEMBLE_MAX_COUNT) {
        err_set(err, ERR_BAD_INPUT, "invalid disassembly stream, image, or count");
        return FAILURE;
    }
    if ((address & 3U) != 0) {
        err_set(err, ERR_BAD_INPUT,
                "A64 instruction address %#" PRIx64 " is not four-byte aligned",
                (uint64_t)address);
        return FAILURE;
    }
    /* Count is bounded before multiplication; include the last word's bytes. */
    uint64_t last_byte_offset = (uint64_t)count * 4 - 1;
    if (address > UINT64_MAX - last_byte_offset) {
        err_set(err, ERR_BAD_INPUT, "disassembly virtual-address range overflows");
        return FAILURE;
    }

    size_t label_width = measure_label_width(ldr, address, count);
    return fprint_rows(out, ldr, address, count, label_width, err);
}

/**
 * Select an exact ordinary function and validate its complete recorded extent.
 *
 * @param out Borrowed output stream, neither flushed nor closed.
 * @param ldr Borrowed current image with optional symbols.
 * @param name Exact selected symbol, without expression evaluation.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE without inventing boundaries or crossing the extent.
 *         Later fetch/output/cancellation failures preserve earlier output rows.
 */
int cli_disassemble_function(FILE *out, loader_t *ldr, const char *name, err_t *err) {
    if (out == NULL || ldr == NULL) {
        err_set(err, ERR_BAD_INPUT, "invalid function disassembly stream or image");
        return FAILURE;
    }
    const loader_symbol_t *symbol = loader_find_symbol(ldr, name);
    if (symbol == NULL || ELF64_ST_TYPE(symbol->elf.st_info) != STT_FUNC) {
        err_set(err, ERR_BAD_INPUT, "function '%s' not found", name);
        return FAILURE;
    }
    Elf64_Addr address;
    if (cli_resolve_symbol(ldr, symbol, &address, err) != SUCCESS)
        return FAILURE;
    uint64_t size = symbol->elf.st_size;
    if (size == 0) {
        err_set(err, ERR_BAD_INPUT, "function '%s' has no recorded extent", name);
        return FAILURE;
    }
    if ((address & 3U) != 0 || (size & 3U) != 0 || size > UINT64_MAX - address) {
        err_set(err, ERR_BAD_INPUT, "function '%s' has an unaligned, partial-word, or overflowing extent", name);
        return FAILURE;
    }
    uint64_t words = size / 4;
    size_t label_width = measure_label_width(ldr, address, words);

    // Keep each scan bounded while fulfilling the whole-function request.
    while (words != 0) {
        size_t chunk = words > CLI_DISASSEMBLE_MAX_COUNT ?
            CLI_DISASSEMBLE_MAX_COUNT : (size_t)words;
        if (fprint_rows(out, ldr, address, chunk, label_width, err) != SUCCESS)
            return FAILURE;
        address += (uint64_t)chunk * 4;
        words -= chunk;
    }
    return SUCCESS;
}

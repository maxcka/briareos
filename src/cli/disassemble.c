/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

/* Loader-backed linear inspection; the decoder remains independent of ELF. */
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>

#include "a64/a64.h"
#include "base/internal/bytes.h"
#include "base/internal/text.h"
#include "cli/internal/interrupt.h"
#include "cli/internal/address.h"
#include "cli/internal/disassemble.h"
#include "cli/internal/imports.h"

/**
 * Count the hexadecimal digits used to print an unsigned value.
 *
 * @param value Address or symbol offset, excluding the 0x prefix.
 * @return Number of digits, including one for zero.
 */
static size_t hex_digits(uint64_t value) {
    size_t digits = 1;
    while (value >= 0x10) {
        digits++;
        value >>= 4;
    }
    return digits;
}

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
    size_t width = text_escaped_width(symbol->name) + 3; // Leading space and angle brackets.
    if (offset != 0)
        width += 3 + hex_digits(offset); // Include the "+0x" prefix.
    return width;
}

/**
 * Find the widest address and label across the readable portion of a scan.
 *
 * Stop at the first unreadable word so malformed extents cannot cause an
 * unbounded metadata walk beyond mapped memory. Rendering performs its own
 * fetches and reports failures after printing earlier rows, as before. This
 * pass does not decode instructions or report a premature fetch diagnostic.
 *
 * @param ldr Borrowed image, unchanged between measurement and rendering.
 * @param address Aligned starting ELF virtual byte address.
 * @param count Positive word count with a previously validated byte span.
 * @return Maximum combined address and label width in bytes, excluding the
 *         colon. Cancellation stops measurement early and is reported by
 *         the rendering pass before its first row.
 */
static size_t measure_address_width(loader_t *ldr, Elf64_Addr address, uint64_t count) {
    size_t width = 0;
    for (uint64_t i = 0; i < count; i++) {
        if (cli_interrupt_requested())
            break;
        uint32_t word;
        if (loader_fetch_instruction(ldr, address, &word, NULL) != SUCCESS)
            break;
        uint64_t offset = 0;
        const loader_symbol_t *symbol = loader_symbol_at(ldr, address, &offset);
        size_t current = 2 + hex_digits(address) + symbol_label_width(symbol, offset);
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
 * @param address_width Shared byte width of address and label, or zero for streaming.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE with ERR_IO, possibly after partial output.
 */
static int fprint_row_prefix(FILE *out, const loader_t *ldr, Elf64_Addr address,
                             uint32_t word, size_t address_width, err_t *err) {
    uint64_t offset = 0;
    const loader_symbol_t *symbol = loader_symbol_at(ldr, address, &offset);

    int address_length = fprintf(out, "0x%" PRIx64, (uint64_t)address);
    if (address_length < 0)
        goto io_error;
    if (symbol != NULL) {
        if (fputs(" <", out) == EOF || text_fprint_escaped(out, symbol->name, err) != SUCCESS)
            goto io_error;
        if (offset != 0 && fprintf(out, "+0x%" PRIx64, offset) < 0)
            goto io_error;
        if (fputc('>', out) == EOF)
            goto io_error;
    }
    if (fputc(':', out) == EOF)
        goto io_error;
    if (address_width != 0) {
        size_t current = (size_t)address_length + symbol_label_width(symbol, offset);
        // Pad after the colon, leaving the address and label together.
        for (size_t i = current; i < address_width; i++) {
            if (fputc(' ', out) == EOF)
                goto io_error;
        }
    }
    if (fprintf(out, " %08" PRIx32 "  ", word) < 0)
        goto io_error;
    return SUCCESS;

io_error:
    errno_set(err, ERR_IO, "failed to print disassembly row prefix");
    return FAILURE;
}

/**
 * Render a validated scan using the request's address-column width.
 *
 * Keep a local decode error even if the caller omits err: unsupported/invalid
 * words are printable results, while internal decoding failures stop the scan.
 *
 * @param out Borrowed output stream, neither flushed nor closed.
 * @param ldr Borrowed image supplying bytes and stable symbol metadata.
 * @param address Aligned starting ELF virtual byte address.
 * @param count Positive instruction count with a validated address span.
 * @param file_bytes Borrowed file payload for the span, or NULL for mapped fetches.
 * @param address_width Shared address and label width in bytes, or zero for streaming.
 * @param err Optional error output, including row-boundary cancellation.
 * @return SUCCESS or FAILURE; later failures retain earlier rows and may leave
 *         a partial current row. This function performs no layout prepass.
 */
static int fprint_rows(FILE *out, loader_t *ldr, Elf64_Addr address, size_t count,
                       const uint8_t *file_bytes, size_t address_width, err_t *err) {
    for (size_t i = 0; i < count; i++) {
        if (cli_interrupt_requested()) {
            err_set(err, ERR_INTERRUPTED, "disassembly cancelled");
            return FAILURE;
        }
        uint32_t word;
        a64_insn_t insn;
        err_t decode_err;
        const char *annotation = NULL;

        if (file_bytes != NULL) {
            word = read_le32(file_bytes + i * 4);
        } else if (loader_fetch_instruction(ldr, address, &word, err) != SUCCESS) {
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
        if (fprint_row_prefix(out, ldr, address, word, address_width, err) != SUCCESS)
            return FAILURE;
        if (annotation != NULL) {
            if (fprintf(out, ".inst 0x%08" PRIx32 " // %s\n", word, annotation) < 0) {
                errno_set(err, ERR_IO, "failed to print undecoded instruction");
                return FAILURE;
            }
        } else if (cli_fprint_insn_with_import(out, ldr, &insn, err) != SUCCESS) {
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
 * Validate the complete byte span before measuring addresses or printing rows,
 * so advancing by four never wraps to an unrelated low address. The readable
 * prefix determines the shared address-column width before rendering begins.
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

    size_t address_width = measure_address_width(ldr, address, count);
    return fprint_rows(out, ldr, address, count, NULL, address_width, err);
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
    size_t address_width = measure_address_width(ldr, address, words);

    // Keep each scan bounded while fulfilling the whole-function request.
    while (words != 0) {
        size_t chunk = words > CLI_DISASSEMBLE_MAX_COUNT ?
            CLI_DISASSEMBLE_MAX_COUNT : (size_t)words;
        if (fprint_rows(out, ldr, address, chunk, NULL, address_width, err) != SUCCESS)
            return FAILURE;
        address += (uint64_t)chunk * 4;
        words -= chunk;
    }
    return SUCCESS;
}

/**
 * Find mapped file bytes corresponding to an executable section's payload.
 *
 * Match both address and file offset so an overlapping segment or a zero-filled
 * tail cannot provide different bytes for the same virtual address.
 *
 * @param ldr Borrowed ELF image with validated load mappings.
 * @param section Borrowed nonempty section header from the image.
 * @return Borrowed payload, or NULL if it is not wholly backed by one mapping.
 */
static const uint8_t *section_file_bytes(const loader_t *ldr, const Elf64_Shdr *section) {
    for (size_t i = 0; i < ldr->segment_count; i++) {
        const segment_t *segment = &ldr->segments[i];
        if (section->sh_addr < segment->vaddr)
            continue;
        uint64_t offset = section->sh_addr - segment->vaddr;
        if (offset <= segment->filesz && section->sh_size <= segment->filesz - offset &&
            section->sh_offset == segment->file_offset + offset)
            return segment->data + (size_t)offset;
    }
    return NULL;
}

/**
 * Select the address and byte extent of an executable ELF range.
 *
 * Section headers distinguish code from other contents of load segments.
 * For sectionless images, executable segments supply the file-backed extent.
 *
 * @param ldr Borrowed ELF image.
 * @param index Section index, or segment index if no section headers exist.
 * @param address Caller-owned starting virtual byte address output.
 * @param size Caller-owned file-backed byte count output.
 * @return True for an eligible nonempty range; false leaves outputs unchanged.
 */
static bool executable_range_bounds(const loader_t *ldr, size_t index,
                                    uint64_t *address, uint64_t *size) {
    if (ldr->shdr_count == 0) {
        const segment_t *segment = &ldr->segments[index];
        if (!(segment->flags & PF_X) || segment->filesz == 0)
            return false;
        *address = segment->vaddr;
        *size = segment->filesz;
    } else {
        const Elf64_Shdr *section = &ldr->shdrs[index];
        const uint64_t code_flags = SHF_ALLOC | SHF_EXECINSTR;
        if ((section->sh_flags & code_flags) != code_flags || section->sh_size == 0 ||
            section->sh_type == SHT_NULL || section->sh_type == SHT_NOBITS)
            return false;
        *address = section->sh_addr;
        *size = section->sh_size;
    }
    return true;
}

/**
 * Print complete executable ELF words at or above a lower address bound.
 *
 * Both whole-image and address-only code scans use this traversal. Each range
 * is clipped independently so gaps, non-code data, and file padding outside
 * executable ranges are skipped.
 *
 * @param out Borrowed output stream.
 * @param ldr Borrowed loaded ELF image.
 * @param minimum_address Aligned inclusive virtual byte address bound.
 * @param err Optional diagnostic populated on failure.
 * @return SUCCESS or FAILURE, possibly after printing earlier rows.
 */
static int disassemble_executable_ranges(FILE *out, loader_t *ldr,
                                         uint64_t minimum_address, err_t *err) {
    bool sectionless = ldr->shdr_count == 0;
    size_t range_count = sectionless ? ldr->segment_count : ldr->shdr_count;
    for (size_t i = 0; i < range_count; i++) {
        if (cli_interrupt_requested()) {
            err_set(err, ERR_INTERRUPTED, "disassembly cancelled");
            return FAILURE;
        }

        uint64_t address;
        uint64_t size;
        if (!executable_range_bounds(ldr, i, &address, &size))
            continue;
        if (minimum_address >= address && minimum_address - address >= size)
            continue;

        const uint8_t *bytes;
        if (sectionless) {
            bytes = ldr->segments[i].data;
        } else {
            const Elf64_Shdr *section = &ldr->shdrs[i];
            bytes = section_file_bytes(ldr, section);
            if (bytes == NULL || (section->sh_flags & SHF_COMPRESSED)) {
                err_set(err, ERR_BAD_SHDR, "executable section %zu lacks a mapped, uncompressed file payload", i);
                return FAILURE;
            }
        }

        // Only decode aligned words wholly contained within this file range.
        uint64_t skip = (4 - (address & 3U)) & 3U;
        if (minimum_address > address)
            skip = minimum_address - address;
        if (skip > size || size - skip < 4)
            continue;
        size_t count = (size_t)((size - skip) / 4);
        if (fprint_rows(out, ldr, address + skip, count, bytes + (size_t)skip, 0, err) != SUCCESS)
            return FAILURE;
    }
    return SUCCESS;
}

/**
 * Select an open-ended scan from a mapped instruction address.
 *
 * @param out Borrowed output stream, neither flushed nor closed.
 * @param ldr Borrowed loaded image.
 * @param address Aligned starting virtual byte address.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE if the starting word or a later range is invalid,
 *         rendering fails, or cancellation is requested.
 */
int cli_disassemble_from_address(FILE *out, loader_t *ldr, Elf64_Addr address, err_t *err) {
    if (out == NULL || ldr == NULL) {
        err_set(err, ERR_BAD_INPUT, "invalid disassembly stream or image");
        return FAILURE;
    }

    // Validate the initial word using the ordinary mapped inspection contract.
    uint32_t word;
    if (loader_fetch_instruction(ldr, address, &word, err) != SUCCESS)
        return FAILURE;

    if (ldr->format == LOADER_IMAGE_ELF) {
        size_t range_count = ldr->shdr_count == 0 ? ldr->segment_count : ldr->shdr_count;
        for (size_t i = 0; i < range_count; i++) {
            uint64_t start;
            uint64_t size;
            if (!executable_range_bounds(ldr, i, &start, &size) ||
                address < start || address - start >= size)
                continue;
            if (size - (address - start) < 4) {
                err_set(err, ERR_BAD_INPUT, "starting word exceeds executable range bounds");
                return FAILURE;
            }
            return disassemble_executable_ranges(out, ldr, address, err);
        }
    }

    // Flat images and mapped data have no executable section extent to use.
    // Follow the loader's first-containing-segment rule for overlapping mappings.
    for (size_t i = 0; i < ldr->segment_count; i++) {
        const segment_t *segment = &ldr->segments[i];
        if (address < segment->vaddr || address - segment->vaddr >= segment->memsz)
            continue;
        size_t count = (size_t)((segment->memsz - (address - segment->vaddr)) / 4);
        return fprint_rows(out, ldr, address, count, NULL, 0, err);
    }
    err_set(err, ERR_BAD_INPUT, "address %#" PRIx64 " is not mapped", (uint64_t)address);
    return FAILURE;
}

int cli_disassemble_elf(FILE *out, loader_t *ldr, err_t *err) {
    if (out == NULL || ldr == NULL || ldr->format != LOADER_IMAGE_ELF) {
        err_set(err, ERR_BAD_INPUT, "disassemble --all requires a loaded ELF image");
        return FAILURE;
    }
    return disassemble_executable_ranges(out, ldr, 0, err);
}

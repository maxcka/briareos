/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "base/internal/text.h"
#include "loader/loader.h"

/**
 * Validate formatter inputs and report errors from buffered stream operations.
 *
 * @param out Caller-owned output; NULL is invalid.
 * @param ldr Borrowed image; NULL is invalid.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE/ERR_BAD_INPUT/ERR_IO. Does not flush the stream.
 */
static int check_output(FILE *out, const loader_t *ldr, err_t *err) {
    if (out == NULL || ldr == NULL) {
        err_set(err, ERR_BAD_INPUT, "image and output stream are required");
        return FAILURE;
    }
    if (ferror(out)) {
        errno_set(err, ERR_IO, "failed to print image metadata");
        return FAILURE;
    }
    return SUCCESS;
}

/**
 * Get validated section-name bytes from retained loader storage.
 *
 * @param ldr Borrowed image.
 * @param index Original section index.
 * @return Borrowed name, empty string for absent names, NULL for invalid index.
 */
const char *loader_section_name(const loader_t *ldr, size_t index) {
    if (ldr == NULL || index >= ldr->shdr_count)
        return NULL;
    if (ldr->section_names == NULL)
        return "";
    return ldr->section_names + ldr->shdrs[index].sh_name;
}

/**
 * Print source spelling, source format, and entry or mapping details.
 *
 * @param out Caller-owned output; never flushed/closed here.
 * @param ldr Borrowed image.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE; output may be partial on stream errors.
 */
int loader_fprint_image(FILE *out, const loader_t *ldr, err_t *err) {
    if (check_output(out, ldr, err) != SUCCESS)
        return FAILURE;
    fputs("File: ", out);
    if (text_fprint_escaped(out, ldr->filename != NULL ? ldr->filename : "(unknown)", err) != SUCCESS)
        return FAILURE;
    if (ldr->format == LOADER_IMAGE_RAW) {
        const segment_t *seg = &ldr->segments[0];
        fprintf(out, "\nFormat: raw AArch64\nBase: 0x%016" PRIx64
                "\nEnd (exclusive): 0x%016" PRIx64 "\nSize (bytes): %" PRIu64 "\n",
                seg->vaddr, seg->vaddr + seg->memsz, seg->filesz);
        return check_output(out, ldr, err);
    }
    const char *type = "OTHER";
    switch (ldr->ehdr.e_type) {
        case ET_EXEC: type = "EXEC"; break;
        case ET_DYN: type = "DYN"; break;
        case ET_REL: type = "REL"; break;
        case ET_CORE: type = "CORE"; break;
    }
    fprintf(out, "\nFormat: ELF\nType: %s (%u)\nELF entry: 0x%016" PRIx64 "\n", type,
            (unsigned)ldr->ehdr.e_type, (uint64_t)ldr->ehdr.e_entry);
    return check_output(out, ldr, err);
}

/**
 * Print mapped virtual ranges separately from their backing file offsets.
 *
 * @param out Caller-owned output; never flushed/closed here.
 * @param ldr Borrowed validated image; segment ends cannot overflow.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE; output may be partial on stream errors.
 */
int loader_fprint_maps(FILE *out, const loader_t *ldr, err_t *err) {
    if (check_output(out, ldr, err) != SUCCESS)
        return FAILURE;
    fputs("Mapped start       End (exclusive)    R/W/X File offset        File bytes         Zero bytes\n", out);
    for (size_t i = 0; i < ldr->segment_count; i++) {
        const segment_t *seg = &ldr->segments[i];
        const char permissions[] = {
            seg->flags & PF_R ? 'R' : '-',
            seg->flags & PF_W ? 'W' : '-',
            seg->flags & PF_X ? 'X' : '-',
            '\0'
        };
        fprintf(out, "0x%016" PRIx64 " 0x%016" PRIx64 " %s   0x%016" PRIx64
                " 0x%016" PRIx64 " 0x%016" PRIx64 "\n", seg->vaddr,
                seg->vaddr + seg->memsz,
                ldr->format == LOADER_IMAGE_RAW ? "???" : permissions,
                seg->file_offset, seg->filesz, seg->memsz - seg->filesz);
    }
    return check_output(out, ldr, err);
}

/**
 * Print raw section metadata; sections need not correspond to mapped segments.
 * Size the variable-width columns from the section headers and their labels.
 *
 * @param out Caller-owned output; never flushed/closed here.
 * @param ldr Borrowed validated image with optional section-name storage.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE; output may be partial on stream errors.
 */
int loader_fprint_sections(FILE *out, const loader_t *ldr, err_t *err) {
    if (check_output(out, ldr, err) != SUCCESS)
        return FAILURE;
    if (ldr->shdr_count == 0) {
        fputs("No section headers.\n", out);
        return check_output(out, ldr, err);
    }

    uint32_t largest_type = 0;
    uint64_t largest_flags = 0;
    for (size_t i = 0; i < ldr->shdr_count; i++) {
        const Elf64_Shdr *sh = &ldr->shdrs[i];
        if (sh->sh_type > largest_type)
            largest_type = sh->sh_type;
        if (sh->sh_flags > largest_flags)
            largest_flags = sh->sh_flags;
    }

    /* Use the heading lengths as minimum widths for the variable fields. */
    int index_width = snprintf(NULL, 0, "%5zu", ldr->shdr_count - 1);
    int type_width = snprintf(NULL, 0, "%4" PRIu32, largest_type);
    int flags_width = snprintf(NULL, 0, "0x%" PRIx64, largest_flags);
    if (flags_width < 5)
        flags_width = 5;

    /* Addresses, offsets, and sizes each occupy 18 columns including 0x. */
    fprintf(out, "%-*s %-*s %-*s %-18s %-18s %-18s Name / payload\n",
            index_width, "Index", type_width, "Type", flags_width, "Flags",
            "ELF virtual addr", "File offset", "Size (bytes)");
    for (size_t i = 0; i < ldr->shdr_count; i++) {
        const Elf64_Shdr *sh = &ldr->shdrs[i];
        const char *name = loader_section_name(ldr, i);
        char flags[sizeof("0xffffffffffffffff")];
        snprintf(flags, sizeof(flags), "0x%" PRIx64, (uint64_t)sh->sh_flags);
        fprintf(out, "%-*zu %-*" PRIu32 " %-*s 0x%016" PRIx64 " 0x%016" PRIx64
                " 0x%016" PRIx64 " ", index_width, i, type_width, sh->sh_type,
                flags_width, flags,
                (uint64_t)sh->sh_addr, (uint64_t)sh->sh_offset, (uint64_t)sh->sh_size);
        if (text_fprint_escaped(out, *name != '\0' ? name : "-", err) != SUCCESS)
            return FAILURE;
        fputs(sh->sh_type == SHT_NOBITS ? " (NOBITS: no file payload)\n" : "\n", out);
    }
    return check_output(out, ldr, err);
}

/**
 * Name common dynamic relocation types for inspection.
 * @param type The ELF64 relocation type ID.
 * @return Static label; the numeric ID is printed even for an unknown type.
 */
static const char *relocation_type_name(uint32_t type) {
    switch (type) {
        case R_AARCH64_NONE: return "R_AARCH64_NONE";
        case R_AARCH64_ABS64: return "R_AARCH64_ABS64";
        case R_AARCH64_ABS32: return "R_AARCH64_ABS32";
        case R_AARCH64_ABS16: return "R_AARCH64_ABS16";
        case R_AARCH64_COPY: return "R_AARCH64_COPY";
        case R_AARCH64_GLOB_DAT: return "R_AARCH64_GLOB_DAT";
        case R_AARCH64_JUMP_SLOT: return "R_AARCH64_JUMP_SLOT";
        case R_AARCH64_RELATIVE: return "R_AARCH64_RELATIVE";
        case R_AARCH64_IRELATIVE: return "R_AARCH64_IRELATIVE";
        case R_AARCH64_TLS_DTPMOD: return "R_AARCH64_TLS_DTPMOD";
        case R_AARCH64_TLS_DTPREL: return "R_AARCH64_TLS_DTPREL";
        case R_AARCH64_TLS_TPREL: return "R_AARCH64_TLS_TPREL";
        case R_AARCH64_TLSDESC: return "R_AARCH64_TLSDESC";
        default: return "unknown";
    }
}

/**
 * Print relocation slots, types, symbol indices, and optional addends.
 * Size columns from the current image so the listing fits ordinary values
 * compactly and keeps wide values aligned.
 *
 * @param out Borrowed byte-oriented stream.
 * @param ldr Borrowed loaded image with optional relocations.
 * @param err Optional diagnostic for input or stream failure.
 * @return SUCCESS or FAILURE; writes may leave partial output.
 */
int loader_fprint_relocations(FILE *out, const loader_t *ldr, err_t *err) {
    if (check_output(out, ldr, err) != SUCCESS)
        return FAILURE;
    if (ldr->relocation_count == 0) {
        fputs("No supported dynamic relocations.\n", out);
        return check_output(out, ldr, err);
    }

    const char implicit_addend[] = "implicit";
    int type_width = sizeof("Type") - 1;
    int addend_width = sizeof("Addend") - 1;
    uint32_t largest_id = 0;
    uint32_t largest_symbol = 0;
    int64_t smallest_addend = 0;
    int64_t largest_addend = 0;

    /* Numeric extrema bound the decimal widths, including the minus sign. */
    for (size_t i = 0; i < ldr->relocation_count; i++) {
        const loader_relocation_t *record = &ldr->relocations[i];
        uint32_t type = ELF64_R_TYPE(record->elf.r_info);
        uint32_t symbol = ELF64_R_SYM(record->elf.r_info);
        int type_length = (int)strlen(relocation_type_name(type));
        if (type_length > type_width)
            type_width = type_length;
        if (type > largest_id)
            largest_id = type;
        if (symbol > largest_symbol)
            largest_symbol = symbol;
        if (record->has_addend) {
            if (record->elf.r_addend < smallest_addend)
                smallest_addend = record->elf.r_addend;
            if (record->elf.r_addend > largest_addend)
                largest_addend = record->elf.r_addend;
        } else {
            addend_width = sizeof(implicit_addend) - 1;
        }
    }

    /* Keep ID and Symbol at least as wide as their headings. */
    int id_width = snprintf(NULL, 0, "%2" PRIu32, largest_id);
    int symbol_width = snprintf(NULL, 0, "%6" PRIu32, largest_symbol);
    addend_width = snprintf(NULL, 0, "%*" PRId64, addend_width, smallest_addend);
    addend_width = snprintf(NULL, 0, "%*" PRId64, addend_width, largest_addend);

    fprintf(out, "%-18s %-*s %*s %*s %*s Name\n", "Target address", type_width,
            "Type", id_width, "ID", symbol_width, "Symbol", addend_width, "Addend");
    for (size_t i = 0; i < ldr->relocation_count; i++) {
        const loader_relocation_t *record = &ldr->relocations[i];
        uint32_t type = ELF64_R_TYPE(record->elf.r_info);
        uint32_t symbol = ELF64_R_SYM(record->elf.r_info);
        fprintf(out, "0x%016" PRIx64 " %-*s %*" PRIu32 " %*" PRIu32 " ",
                (uint64_t)record->elf.r_offset, type_width, relocation_type_name(type),
                id_width, type, symbol_width, symbol);
        if (record->has_addend)
            fprintf(out, "%*" PRId64 " ", addend_width, (int64_t)record->elf.r_addend);
        else
            fprintf(out, "%*s ", addend_width, implicit_addend);
        if (text_fprint_escaped(out, record->name != NULL && *record->name ? record->name : "-",
                                err) != SUCCESS)
            return FAILURE;
        if (fputc('\n', out) == EOF)
            return check_output(out, ldr, err);
    }
    return check_output(out, ldr, err);
}

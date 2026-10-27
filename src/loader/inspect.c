/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <inttypes.h>
#include <stdio.h>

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
 * Print source spelling and unrelocated ELF identity.
 *
 * @param out Caller-owned output; never flushed/closed here.
 * @param ldr Borrowed image.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE; output may be partial on stream errors.
 */
int loader_fprint_image(FILE *out, const loader_t *ldr, err_t *err) {
    if (check_output(out, ldr, err) != SUCCESS)
        return FAILURE;
    const char *type = "OTHER";
    switch (ldr->ehdr.e_type) {
        case ET_EXEC: type = "EXEC"; break;
        case ET_DYN: type = "DYN"; break;
        case ET_REL: type = "REL"; break;
        case ET_CORE: type = "CORE"; break;
    }
    fprintf(out, "File: %s\nType: %s (%u)\nELF entry: 0x%016" PRIx64 "\n",
            ldr->filename != NULL ? ldr->filename : "(unknown)", type,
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
    fputs("ELF virtual start  End (exclusive)    R/W/X File offset        File bytes         Zero bytes\n", out);
    for (size_t i = 0; i < ldr->segment_count; i++) {
        const segment_t *seg = &ldr->segments[i];
        fprintf(out, "0x%016" PRIx64 " 0x%016" PRIx64 " %c%c%c   0x%016" PRIx64
                " 0x%016" PRIx64 " 0x%016" PRIx64 "\n", seg->vaddr,
                seg->vaddr + seg->memsz, seg->flags & PF_R ? 'R' : '-',
                seg->flags & PF_W ? 'W' : '-', seg->flags & PF_X ? 'X' : '-',
                seg->file_offset, seg->filesz, seg->memsz - seg->filesz);
    }
    return check_output(out, ldr, err);
}

/**
 * Print raw section metadata; sections need not correspond to mapped segments.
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
    fputs("Index Type Flags ELF virtual addr   File offset        Size (bytes)       Name / payload\n", out);
    for (size_t i = 0; i < ldr->shdr_count; i++) {
        const Elf64_Shdr *sh = &ldr->shdrs[i];
        const char *name = loader_section_name(ldr, i);
        fprintf(out, "%zu %u 0x%" PRIx64 " 0x%016" PRIx64 " 0x%016" PRIx64
                " 0x%016" PRIx64 " %s%s\n", i, sh->sh_type, (uint64_t)sh->sh_flags,
                (uint64_t)sh->sh_addr, (uint64_t)sh->sh_offset, (uint64_t)sh->sh_size,
                *name != '\0' ? name : "-", sh->sh_type == SHT_NOBITS ? " (NOBITS: no file payload)" : "");
    }
    return check_output(out, ldr, err);
}

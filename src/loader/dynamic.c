/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <inttypes.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "loader/internal/loader_internal.h"

enum {
    DYN_SYMTAB, DYN_SYMENT, DYN_STRTAB, DYN_STRSZ, DYN_HASH, DYN_GNU_HASH,
    DYN_REL, DYN_RELSZ, DYN_RELENT, DYN_RELA, DYN_RELASZ, DYN_RELAENT,
    DYN_JMPREL, DYN_PLTRELSZ, DYN_PLTREL, DYN_TAG_COUNT
};

static const Elf64_Sxword dynamic_ids[DYN_TAG_COUNT] = {
    [DYN_SYMTAB] = DT_SYMTAB, [DYN_SYMENT] = DT_SYMENT,
    [DYN_STRTAB] = DT_STRTAB, [DYN_STRSZ] = DT_STRSZ,
    [DYN_HASH] = DT_HASH, [DYN_GNU_HASH] = DT_GNU_HASH,
    [DYN_REL] = DT_REL, [DYN_RELSZ] = DT_RELSZ, [DYN_RELENT] = DT_RELENT,
    [DYN_RELA] = DT_RELA, [DYN_RELASZ] = DT_RELASZ, [DYN_RELAENT] = DT_RELAENT,
    [DYN_JMPREL] = DT_JMPREL, [DYN_PLTRELSZ] = DT_PLTRELSZ, [DYN_PLTREL] = DT_PLTREL
};

typedef struct {
    uint64_t value;
    bool present;
} dynamic_tag_t;

typedef struct {
    const uint8_t *bytes;
    uint64_t size;
    uint64_t offset;
} file_view_t;

typedef struct {
    const uint8_t *bytes;
    size_t count;
    bool with_addend;
    uint64_t offset;
    uint64_t size;
} relocation_span_t;

/**
 * Borrow the file-backed tail of the first mapping containing an address.
 *
 * Metadata cannot read through a zero-filled tail or into an adjacent segment.
 * @param ldr Temporary ELF image with validated PT_LOAD mappings.
 * @param address ELF virtual byte address.
 * @return Borrowed bytes, size, and source file offset, or an empty view.
 */
static file_view_t file_view(const loader_t *ldr, uint64_t address) {
    for (size_t i = 0; i < ldr->segment_count; i++) {
        const segment_t *segment = &ldr->segments[i];
        if (address < segment->vaddr)
            continue;
        uint64_t offset = address - segment->vaddr;
        if (offset >= segment->memsz)
            continue;
        if (offset < segment->filesz)
            return (file_view_t){segment->data + (size_t)offset,
                                 segment->filesz - offset, segment->file_offset + offset};
        break;
    }
    return (file_view_t){0};
}

/**
 * Read single-valued dynamic tags through the terminating DT_NULL entry.
 * @param ldr Temporary mapped ELF image.
 * @param tags Zero-initialized array receiving the recognized tags.
 * @param err Optional diagnostic for invalid dynamic metadata.
 * @return SUCCESS for a valid or absent PT_DYNAMIC, or FAILURE.
 */
static int read_dynamic_tags(const loader_t *ldr, dynamic_tag_t tags[DYN_TAG_COUNT], err_t *err) {
    const Elf64_Phdr *dynamic = NULL;
    for (size_t i = 0; i < ldr->phdr_count; i++) {
        if (ldr->phdrs[i].p_type != PT_DYNAMIC)
            continue;
        if (dynamic != NULL) {
            err_set(err, ERR_BAD_PHDR, "multiple PT_DYNAMIC headers");
            return FAILURE;
        }
        dynamic = &ldr->phdrs[i];
    }
    if (dynamic == NULL)
        return SUCCESS;

    file_view_t view = file_view(ldr, dynamic->p_vaddr);
    uint64_t size = dynamic->p_filesz;
    if (size == 0 || size % sizeof(Elf64_Dyn) != 0 || size > dynamic->p_memsz ||
        size > view.size || view.offset != dynamic->p_offset) {
        err_set(err, ERR_BAD_PHDR, "PT_DYNAMIC must fit in its file-backed PT_LOAD range");
        return FAILURE;
    }
    if (size > LOADER_MAX_METADATA_BYTES) {
        err_set(err, ERR_UNSUPP, "PT_DYNAMIC exceeds the metadata limit");
        return FAILURE;
    }
    for (size_t offset = 0; offset < size; offset += sizeof(Elf64_Dyn)) {
        Elf64_Dyn entry;
        memcpy(&entry, view.bytes + offset, sizeof(entry));
        if (entry.d_tag == DT_NULL)
            return SUCCESS;
        for (size_t i = 0; i < DYN_TAG_COUNT; i++) {
            if (entry.d_tag != dynamic_ids[i])
                continue;
            if (tags[i].present) {
                err_set(err, ERR_BAD_PHDR, "duplicate dynamic tag %#" PRIx64, (uint64_t)entry.d_tag);
                return FAILURE;
            }
            tags[i] = (dynamic_tag_t){entry.d_un.d_val, true};
            break;
        }
    }
    err_set(err, ERR_BAD_PHDR, "PT_DYNAMIC is missing DT_NULL");
    return FAILURE;
}

/**
 * Read a hash word from a previously bounded, potentially unaligned view.
 * @param bytes Address of four file bytes.
 * @return The native little-endian ELF32 word.
 */
static uint32_t hash_word(const uint8_t *bytes) {
    uint32_t value;
    memcpy(&value, bytes, sizeof(value));
    return value;
}

/**
 * Stop a file view before the next known metadata table, when it follows.
 * @param view Borrowed bounded file bytes.
 * @param next File view at a different advertised table.
 * @return The original view or its prefix before the next table.
 */
static file_view_t before_table(file_view_t view, file_view_t next) {
    if (next.bytes != NULL && next.offset > view.offset && next.offset - view.offset < view.size)
        view.size = next.offset - view.offset;
    return view;
}

/**
 * Validate the SysV hash arrays and obtain the exact symbol count.
 * @param view File-backed bytes starting at DT_HASH.
 * @param count Caller-owned symbol count, including entry zero.
 * @param err Optional malformed-table diagnostic.
 * @return SUCCESS or FAILURE.
 */
static int sysv_symbol_count(file_view_t view, uint64_t *count, err_t *err) {
    if (view.size >= 8) {
        uint64_t buckets = hash_word(view.bytes);
        uint64_t chains = hash_word(view.bytes + 4);
        uint64_t entries = buckets + chains;
        if (buckets != 0 && chains != 0 && entries <= (view.size - 8) / 4 &&
            entries <= (LOADER_MAX_METADATA_BYTES - 8) / 4) {
            for (size_t i = 0; i < entries; i++) {
                if (hash_word(view.bytes + 8 + i * 4) >= chains) {
                    err_set(err, ERR_BAD_PHDR, "DT_HASH contains an invalid symbol index");
                    return FAILURE;
                }
            }
            *count = chains;
            return SUCCESS;
        }
    }
    err_set(err, ERR_BAD_PHDR, "invalid or truncated DT_HASH table");
    return FAILURE;
}

/**
 * Find the end of the last GNU hash bucket chain.
 *
 * The lowest bit terminates a chain. An empty bucket array only proves the
 * un-hashed prefix, so relocation references can extend that result.
 * @param view File-backed bytes starting at DT_GNU_HASH.
 * @param symbol_limit Maximum symbols that fit the mapped table and budget.
 * @param count Caller-owned symbol count or empty-hash lower bound.
 * @param empty Caller-owned flag indicating that no bucket has a symbol.
 * @param err Optional malformed-table diagnostic.
 * @return SUCCESS or FAILURE.
 */
static int gnu_symbol_count(file_view_t view, uint64_t symbol_limit,
                            uint64_t *count, bool *empty, err_t *err) {
    if (view.size < 16)
        goto invalid;
    uint64_t buckets = hash_word(view.bytes);
    uint64_t first = hash_word(view.bytes + 4);
    uint64_t bloom_words = hash_word(view.bytes + 8);
    uint64_t bucket_offset = 16 + bloom_words * 8;
    uint64_t chain_offset = bucket_offset + buckets * 4;
    if (buckets == 0 || bloom_words == 0 || (bloom_words & (bloom_words - 1)) != 0 ||
        first == 0 || first > symbol_limit || chain_offset > view.size ||
        chain_offset > LOADER_MAX_METADATA_BYTES)
        goto invalid;

    uint64_t last = 0;
    for (size_t i = 0; i < buckets; i++) {
        uint64_t index = hash_word(view.bytes + bucket_offset + i * 4);
        if (index != 0 && (index < first || index >= symbol_limit))
            goto invalid;
        if (index > last)
            last = index;
    }
    *empty = last == 0;
    if (*empty) {
        *count = first;
        return SUCCESS;
    }

    uint64_t chain_words = (view.size - chain_offset) / 4;
    for (uint64_t index = last; index < symbol_limit && index - first < chain_words; index++) {
        if (hash_word(view.bytes + chain_offset + (index - first) * 4) & 1) {
            *count = index + 1;
            return SUCCESS;
        }
    }

invalid:
    err_set(err, ERR_BAD_PHDR, "invalid or truncated DT_GNU_HASH table");
    return FAILURE;
}

/**
 * Bound a dynamic relocation array to file bytes and validate its entry size.
 * @param ldr Temporary mapped ELF image.
 * @param address Dynamic address tag.
 * @param size Dynamic byte-size tag.
 * @param with_addend True for Rela, false for Rel.
 * @param span Zero-initialized destination view, including for an absent table.
 * @param err Optional diagnostic for malformed relocation metadata.
 * @return SUCCESS or FAILURE.
 */
static int read_relocation_span(const loader_t *ldr, dynamic_tag_t address, dynamic_tag_t size,
                                bool with_addend, relocation_span_t *span, err_t *err) {
    if (!address.present && !size.present)
        return SUCCESS;
    if (size.present && size.value == 0)
        return SUCCESS;
    size_t entry_size = with_addend ? sizeof(Elf64_Rela) : sizeof(Elf64_Rel);
    file_view_t view = file_view(ldr, address.value);
    if (!address.present || !size.present || size.value % entry_size != 0 ||
        size.value > view.size || size.value > LOADER_MAX_METADATA_BYTES) {
        err_set(err, ERR_BAD_PHDR, "invalid or truncated dynamic relocation array");
        return FAILURE;
    }
    *span = (relocation_span_t){view.bytes, (size_t)(size.value / entry_size), with_addend,
                                 view.offset, size.value};
    return SUCCESS;
}

/**
 * Skip a PLT table already included in its regular relocation array.
 * @param spans Writable validated Rel, Rela, and PLT table views.
 * @param err Optional diagnostic for inconsistent overlaps.
 * @return SUCCESS or FAILURE.
 */
static int check_span_overlap(relocation_span_t spans[3], err_t *err) {
    for (size_t i = 0; i < 3; i++) {
        for (size_t j = i + 1; j < 3; j++) {
            relocation_span_t *a = &spans[i];
            relocation_span_t *b = &spans[j];
            if (a->size == 0 || b->size == 0 || a->offset + a->size <= b->offset ||
                b->offset + b->size <= a->offset)
                continue;
            size_t entry_size = a->with_addend ? sizeof(Elf64_Rela) : sizeof(Elf64_Rel);
            if (j == 2 && a->with_addend == b->with_addend && b->offset >= a->offset &&
                b->offset + b->size <= a->offset + a->size &&
                (b->offset - a->offset) % entry_size == 0) {
                *b = (relocation_span_t){0};
                continue;
            }
            err_set(err, ERR_BAD_PHDR, "overlapping dynamic relocation arrays");
            return FAILURE;
        }
    }
    return SUCCESS;
}

/**
 * Recover the regular Rel, regular Rela, and PLT relocation arrays.
 * @param ldr Temporary mapped ELF image.
 * @param tags Validated dynamic tags.
 * @param spans Zero-initialized outputs in Rel, Rela, and PLT order.
 * @param err Optional diagnostic for invalid sizes or PLT format.
 * @return SUCCESS or FAILURE.
 */
static int relocation_spans(const loader_t *ldr, const dynamic_tag_t tags[DYN_TAG_COUNT],
                            relocation_span_t spans[3], err_t *err) {
    if ((tags[DYN_RELSZ].value != 0 &&
         (!tags[DYN_RELENT].present || tags[DYN_RELENT].value != sizeof(Elf64_Rel))) ||
        (tags[DYN_RELASZ].value != 0 &&
         (!tags[DYN_RELAENT].present || tags[DYN_RELAENT].value != sizeof(Elf64_Rela)))) {
        err_set(err, ERR_BAD_PHDR, "invalid dynamic relocation entry size");
        return FAILURE;
    }
    if (read_relocation_span(ldr, tags[DYN_REL], tags[DYN_RELSZ], false, &spans[0], err) != SUCCESS ||
        read_relocation_span(ldr, tags[DYN_RELA], tags[DYN_RELASZ], true, &spans[1], err) != SUCCESS)
        return FAILURE;
    if (tags[DYN_JMPREL].present || tags[DYN_PLTRELSZ].value != 0) {
        uint64_t format = tags[DYN_PLTREL].value;
        if (format != DT_REL && format != DT_RELA) {
            err_set(err, ERR_BAD_PHDR, "invalid DT_PLTREL format");
            return FAILURE;
        }
        if (read_relocation_span(ldr, tags[DYN_JMPREL], tags[DYN_PLTRELSZ],
                                 format == DT_RELA, &spans[2], err) != SUCCESS)
            return FAILURE;
    }
    return check_span_overlap(spans, err);
}

/**
 * Count through the greatest symbol index referenced by dynamic relocations.
 *
 * Rel and Rela have the same r_info prefix in ELF64.
 * @param spans Borrowed validated relocation arrays.
 * @return Minimum number of symbols needed by these references.
 */
static uint64_t relocation_symbol_bound(const relocation_span_t spans[3]) {
    uint64_t count = 0;
    for (size_t i = 0; i < 3; i++) {
        const relocation_span_t *span = &spans[i];
        size_t entry_size = span->with_addend ? sizeof(Elf64_Rela) : sizeof(Elf64_Rel);
        for (size_t j = 0; j < span->count; j++) {
            Elf64_Rel prefix;
            memcpy(&prefix, span->bytes + j * entry_size, sizeof(prefix));
            uint64_t index = ELF64_R_SYM(prefix.r_info);
            if (index != 0 && index >= count)
                count = index + 1;
        }
    }
    return count;
}

/**
 * Recover the symbol count from dynamic metadata without section sizes.
 * @param ldr Temporary mapped image.
 * @param tags Validated dynamic tags and pointers.
 * @param limit Maximum count fitting the file-backed table and budget.
 * @param count Caller-owned output symbol count.
 * @param err Optional invalid-metadata diagnostic.
 * @return SUCCESS or FAILURE.
 */
static int dynamic_symbol_count(const loader_t *ldr, const dynamic_tag_t tags[DYN_TAG_COUNT],
                                uint64_t limit, uint64_t *count, err_t *err) {
    size_t hash = tags[DYN_HASH].present ? DYN_HASH : DYN_GNU_HASH;
    if (!tags[hash].present) {
        err_set(err, ERR_UNSUPP, "sectionless dynamic symbols require DT_HASH or DT_GNU_HASH");
        return FAILURE;
    }
    file_view_t view = file_view(ldr, tags[hash].value);
    view = before_table(view, file_view(ldr, tags[DYN_SYMTAB].value));
    view = before_table(view, file_view(ldr, tags[DYN_STRTAB].value));
    if (hash == DYN_HASH) {
        if (tags[DYN_GNU_HASH].present)
            view = before_table(view, file_view(ldr, tags[DYN_GNU_HASH].value));
        return sysv_symbol_count(view, count, err);
    }
    bool empty;
    if (gnu_symbol_count(view, limit, count, &empty, err) != SUCCESS)
        return FAILURE;
    if (empty) {
        relocation_span_t spans[3] = {0};
        if (relocation_spans(ldr, tags, spans, err) != SUCCESS)
            return FAILURE;
        uint64_t referenced = relocation_symbol_bound(spans);
        if (referenced > *count)
            *count = referenced;
    }
    return SUCCESS;
}

/**
 * Copy a sectionless dynamic table into the regular owned symbol representation.
 * @param ldr Temporary image receiving the table.
 * @param tags Dynamic tags identifying the table and its strings.
 * @param used Running metadata reservation in bytes.
 * @param err Optional diagnostic for malformed or unsupported metadata.
 * @return SUCCESS, including absent symbol metadata, or FAILURE.
 */
static int copy_dynamic_symbols(loader_t *ldr, const dynamic_tag_t tags[DYN_TAG_COUNT],
                                size_t *used, err_t *err) {
    if (!tags[DYN_SYMTAB].present && !tags[DYN_SYMENT].present && !tags[DYN_HASH].present &&
        !tags[DYN_GNU_HASH].present)
        return SUCCESS;

    file_view_t symbols = file_view(ldr, tags[DYN_SYMTAB].value);
    file_view_t strings = file_view(ldr, tags[DYN_STRTAB].value);
    uint64_t strings_size = tags[DYN_STRSZ].value;
    if (!tags[DYN_SYMTAB].present || tags[DYN_SYMENT].value != sizeof(Elf64_Sym) ||
        !tags[DYN_STRTAB].present || strings_size == 0 || strings_size > strings.size) {
        err_set(err, ERR_BAD_PHDR, "invalid PT_DYNAMIC symbol or string table");
        return FAILURE;
    }
    // A following string table limits the symbol span, even if both are in
    // the same PT_LOAD. The byte distance is an upper bound, never a count.
    if (strings.offset <= symbols.offset && strings_size > symbols.offset - strings.offset) {
        err_set(err, ERR_BAD_PHDR, "dynamic symbol and string tables overlap");
        return FAILURE;
    }
    uint64_t symbol_bytes = before_table(symbols, strings).size;
    if (symbol_bytes > LOADER_MAX_METADATA_BYTES)
        symbol_bytes = LOADER_MAX_METADATA_BYTES;
    uint64_t limit = symbol_bytes / sizeof(Elf64_Sym);
    uint64_t count;
    if (dynamic_symbol_count(ldr, tags, limit, &count, err) != SUCCESS)
        return FAILURE;
    if (count == 0 || count > limit) {
        err_set(err, ERR_BAD_PHDR, "dynamic symbol count exceeds the file-backed table");
        return FAILURE;
    }

    size_t symbol_size = (size_t)count * sizeof(Elf64_Sym);
    if (loader_reserve_metadata(used, sizeof(*ldr->symbol_tables), err) != SUCCESS ||
        loader_reserve_metadata(used, symbol_size, err) != SUCCESS ||
        loader_reserve_metadata(used, strings_size, err) != SUCCESS)
        return FAILURE;
    ldr->symbol_tables = calloc(1, sizeof(*ldr->symbol_tables));
    if (ldr->symbol_tables == NULL) {
        errno_set(err, ERR_HEAP, "allocating dynamic symbol table");
        return FAILURE;
    }
    ldr->symbol_table_count = 1;
    loader_symbol_table_t *table = ldr->symbol_tables;
    table->section_index = SIZE_MAX;
    table->symbol_count = (size_t)count;
    table->strings_size = (size_t)strings_size;
    table->symbols = malloc(symbol_size);
    table->strings = malloc(table->strings_size);
    if (table->symbols == NULL || table->strings == NULL) {
        errno_set(err, ERR_HEAP, "copying dynamic symbols and strings");
        return FAILURE;
    }
    memcpy(table->symbols, symbols.bytes, symbol_size);
    memcpy(table->strings, strings.bytes, table->strings_size);
    return loader_validate_symbol_table(ldr, table, err);
}

/**
 * Locate the table whose symbol indices dynamic relocations reference.
 * @param ldr Temporary mapped image with copied symbol tables.
 * @param tags Validated dynamic tags.
 * @return Borrowed unique dynamic symbol table, or NULL if not established.
 */
static const loader_symbol_table_t *relocation_symbols(const loader_t *ldr,
                                                        const dynamic_tag_t tags[DYN_TAG_COUNT]) {
    if (!tags[DYN_SYMTAB].present || !tags[DYN_STRTAB].present ||
        tags[DYN_SYMENT].value != sizeof(Elf64_Sym))
        return NULL;
    if (ldr->shdr_count == 0)
        return ldr->symbol_table_count == 1 ? &ldr->symbol_tables[0] : NULL;

    file_view_t symbols = file_view(ldr, tags[DYN_SYMTAB].value);
    file_view_t strings = file_view(ldr, tags[DYN_STRTAB].value);
    const loader_symbol_table_t *matched = NULL;
    for (size_t i = 0; i < ldr->symbol_table_count; i++) {
        const loader_symbol_table_t *table = &ldr->symbol_tables[i];
        const Elf64_Shdr *section = &ldr->shdrs[table->section_index];
        if (section->sh_type != SHT_DYNSYM || section->sh_addr != tags[DYN_SYMTAB].value ||
            section->sh_offset != symbols.offset || section->sh_size > symbols.size)
            continue;
        const Elf64_Shdr *names = &ldr->shdrs[section->sh_link];
        if (names->sh_addr != tags[DYN_STRTAB].value || names->sh_offset != strings.offset ||
            names->sh_size != tags[DYN_STRSZ].value || names->sh_size > strings.size ||
            matched != NULL)
            return NULL;
        // Section reads and mapping reads occur separately. The retained
        // symbol source must match the bytes advertised by PT_DYNAMIC.
        if (memcmp(table->symbols, symbols.bytes, (size_t)section->sh_size) != 0 ||
            memcmp(table->strings, strings.bytes, table->strings_size) != 0)
            return NULL;
        matched = table;
    }
    return matched;
}

/**
 * Validate the mapped extent of a relocation using widths known for AArch64.
 * @param ldr Temporary ELF image.
 * @param relocation Borrowed decoded record and referenced symbol, if any.
 * @param err Optional diagnostic for invalid destinations.
 * @return SUCCESS or FAILURE.
 */
static int validate_relocation_target(loader_t *ldr, const loader_relocation_t *relocation,
                                      err_t *err) {
    uint32_t type = ELF64_R_TYPE(relocation->elf.r_info);
    uint64_t address = relocation->elf.r_offset;
    uint64_t width = 1;
    switch (type) {
        case R_AARCH64_NONE: return SUCCESS;
        case R_AARCH64_JUMP_SLOT:
        case R_AARCH64_GLOB_DAT:
            if ((address & 7U) != 0) {
                err_set(err, ERR_BAD_PHDR, "unaligned dynamic relocation slot");
                return FAILURE;
            }
            width = 8;
            break;
        case R_AARCH64_RELATIVE:
        case R_AARCH64_IRELATIVE:
        case R_AARCH64_ABS64:
        case R_AARCH64_TLS_DTPMOD:
        case R_AARCH64_TLS_DTPREL:
        case R_AARCH64_TLS_TPREL:
            width = 8;
            break;
        case R_AARCH64_TLSDESC:
            width = 16;
            break;
        case R_AARCH64_ABS32:
            width = 4;
            break;
        case R_AARCH64_ABS16:
            width = 2;
            break;
        case R_AARCH64_COPY:
            if (relocation->symbol != NULL)
                width = relocation->symbol->st_size;
            break;
    }
    const segment_t *segment = find_segment(ldr, address);
    if (segment == NULL || width > segment->memsz - (address - segment->vaddr)) {
        err_set(err, ERR_BAD_PHDR, "dynamic relocation target %#" PRIx64 " exceeds mapped bounds",
                address);
        return FAILURE;
    }
    return SUCCESS;
}

/**
 * Order relocation records by slot and use raw entry fields to break ties.
 * @param left First borrowed record.
 * @param right Second borrowed record.
 * @return Negative, zero, or positive for qsort.
 */
static int compare_relocation(const void *left, const void *right) {
    const loader_relocation_t *a = left;
    const loader_relocation_t *b = right;
    if (a->elf.r_offset != b->elf.r_offset)
        return a->elf.r_offset < b->elf.r_offset ? -1 : 1;
    if (a->elf.r_info != b->elf.r_info)
        return a->elf.r_info < b->elf.r_info ? -1 : 1;
    if (a->has_addend != b->has_addend)
        return a->has_addend ? 1 : -1;
    if (a->elf.r_addend != b->elf.r_addend)
        return a->elf.r_addend < b->elf.r_addend ? -1 : 1;
    return 0;
}

/**
 * Copy validated relocation arrays and attach their raw dynamic symbol entries.
 * @param ldr Temporary image owning the result.
 * @param tags Validated dynamic tags.
 * @param used Running retained metadata reservation in bytes.
 * @param err Optional diagnostic for invalid records or allocations.
 * @return SUCCESS or FAILURE; candidate cleanup handles partial allocations.
 */
static int retain_relocations(loader_t *ldr, const dynamic_tag_t tags[DYN_TAG_COUNT],
                               size_t *used, err_t *err) {
    relocation_span_t spans[3] = {0};
    if (relocation_spans(ldr, tags, spans, err) != SUCCESS)
        return FAILURE;
    size_t count = spans[0].count + spans[1].count + spans[2].count;
    if (count == 0)
        return SUCCESS;
    if (loader_reserve_metadata(used, (uint64_t)count * sizeof(*ldr->relocations), err) != SUCCESS)
        return FAILURE;

    const loader_symbol_table_t *table = relocation_symbols(ldr, tags);
    ldr->relocations = calloc(count, sizeof(*ldr->relocations));
    if (ldr->relocations == NULL) {
        errno_set(err, ERR_HEAP, "allocating dynamic relocation records");
        return FAILURE;
    }
    size_t index = 0;
    for (size_t i = 0; i < 3; i++) {
        const relocation_span_t *span = &spans[i];
        size_t entry_size = span->with_addend ? sizeof(Elf64_Rela) : sizeof(Elf64_Rel);
        for (size_t j = 0; j < span->count; j++) {
            loader_relocation_t *record = &ldr->relocations[index++];
            // Rel's two fields are the prefix of Rela. calloc leaves its addend zero.
            memcpy(&record->elf, span->bytes + j * entry_size, entry_size);
            record->has_addend = span->with_addend;
            uint32_t symbol = ELF64_R_SYM(record->elf.r_info);
            if (symbol != STN_UNDEF) {
                if (table == NULL || symbol >= table->symbol_count) {
                    err_set(err, ERR_BAD_PHDR, "invalid dynamic relocation symbol index %u", symbol);
                    return FAILURE;
                }
                record->symbol = &table->symbols[symbol];
                record->name = table->strings + record->symbol->st_name;
            }
            if (validate_relocation_target(ldr, record, err) != SUCCESS)
                return FAILURE;
        }
    }
    qsort(ldr->relocations, count, sizeof(*ldr->relocations), compare_relocation);
    ldr->relocation_count = count;
    return SUCCESS;
}

/**
 * Read dynamic metadata for sectioned and sectionless ELF images.
 * @param ldr Temporary ELF image owning any allocations.
 * @param used Running metadata reservation in bytes.
 * @param err Optional diagnostic for rejected dynamic metadata.
 * @return SUCCESS or FAILURE with the candidate still owned by the caller.
 */
int loader_read_dynamic_metadata(loader_t *ldr, size_t *used, err_t *err) {
    dynamic_tag_t tags[DYN_TAG_COUNT] = {0};
    if (read_dynamic_tags(ldr, tags, err) != SUCCESS)
        return FAILURE;
    if (ldr->shdr_count == 0 && copy_dynamic_symbols(ldr, tags, used, err) != SUCCESS)
        return FAILURE;
    return retain_relocations(ldr, tags, used, err);
}

/**
 * Look up a unique undefined dynamic function at a validated PLT slot.
 * @param ldr Borrowed image, or NULL to disable annotation.
 * @param address Virtual byte address of the slot used by the stub.
 * @return Borrowed import name, or NULL when no unique association exists.
 */
const char *loader_import_at_slot(const loader_t *ldr, uint64_t address) {
    if (ldr == NULL)
        return NULL;
    size_t lo = 0;
    size_t hi = ldr->relocation_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (ldr->relocations[mid].elf.r_offset < address)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo == ldr->relocation_count || ldr->relocations[lo].elf.r_offset != address ||
        (lo + 1 < ldr->relocation_count && ldr->relocations[lo + 1].elf.r_offset == address))
        return NULL;
    const loader_relocation_t *record = &ldr->relocations[lo];
    if (ELF64_R_TYPE(record->elf.r_info) != R_AARCH64_JUMP_SLOT || record->symbol == NULL ||
        record->symbol->st_shndx != SHN_UNDEF || record->name[0] == '\0')
        return NULL;
    unsigned int type = ELF64_ST_TYPE(record->symbol->st_info);
    return type == STT_FUNC || type == STT_NOTYPE ? record->name : NULL;
}

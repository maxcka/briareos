/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Read section-based symbol metadata and provide single-image symbol lookup.
 *
 * Program headers describe the mapped image; section headers locate the raw
 * symbol entries and their names in the file. This module uses file offsets
 * because that metadata need not belong to any PT_LOAD segment.
 *
 * Every allocation is attached to the temporary loader as soon as it is made.
 * On failure, loader_load_elf() calls the common unloader to release partial
 * state; helpers here must not free allocations still recorded in the loader.
 * Lookup uses immutable records over those tables and never patches the image.
 */
#include <stdlib.h>
#include <string.h>
#include "loader/internal/loader_internal.h"

/**
 * Bound cumulative retained section/symbol storage before each allocation.
 *
 * @param used Caller-owned running allocation total in bytes, initially zero.
 * @param bytes Additional bytes, including duplicated strings and flat records.
 * @param err Optional error output.
 * @return SUCCESS after reservation, or FAILURE/ERR_UNSUPP with used unchanged.
 */
int loader_reserve_metadata(size_t *used, uint64_t bytes, err_t *err) {
    if (*used > LOADER_MAX_METADATA_BYTES || bytes > SIZE_MAX ||
        bytes > LOADER_MAX_METADATA_BYTES - *used) {
        err_set(err, ERR_UNSUPP, "section/symbol metadata exceeds 128 MiB inspection limit");
        return FAILURE;
    }
    *used += (size_t)bytes;
    return SUCCESS;
}

/** Validate a metadata range before allocation or conversion to off_t. */
static int check_file_range(uint64_t offset, uint64_t size,
                           uint64_t file_size, err_t *err) {
    // Check each lower bound before subtracting. Testing offset + size directly
    // would let unsigned wraparound hide an invalid range. SIZE_MAX bounds the
    // allocation, while INT64_MAX matches the loader's signed file-offset limit.
    if (size > SIZE_MAX || offset > INT64_MAX ||
        size > (uint64_t)INT64_MAX - offset ||
        offset > file_size || size > file_size - offset) {
        err_set(err, ERR_BAD_SHDR, "section metadata exceeds file bounds");
        return FAILURE;
    }
    return SUCCESS;
}

/**
 * Read ordinary section headers; absent tables are valid.
 *
 * @param fd Borrowed source descriptor.
 * @param ldr Temporary loader owning partial allocations on failure.
 * @param file_size Source size in bytes.
 * @param metadata_bytes Caller-owned running storage reservation in bytes.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE for malformed/unsupported metadata or I/O/allocation.
 */
static int read_shdrs(int fd, loader_t *ldr, uint64_t file_size,
                      size_t *metadata_bytes, err_t *err) {
    const Elf64_Ehdr *ehdr = &ldr->ehdr;
    // A missing section table is valid: PT_LOAD already supplies the image.
    // Nonzero counts/name indices would contradict the absent table offset.
    if (ehdr->e_shoff == 0) {
        if (ehdr->e_shnum != 0 || ehdr->e_shstrndx != SHN_UNDEF) {
            err_set(err, ERR_BAD_SHDR, "section indices without a section table");
            return FAILURE;
        }
        return SUCCESS;
    }
    // With a table present, these sentinel values move the real count/index
    // into section zero. Reject that encoding until we implement its decoding.
    if (ehdr->e_shnum == 0 || ehdr->e_shstrndx == SHN_XINDEX) {
        err_set(err, ERR_UNSUPP, "extended section numbering is unsupported");
        return FAILURE;
    }
    if (ehdr->e_shnum >= SHN_LORESERVE ||
        ehdr->e_shentsize != sizeof(Elf64_Shdr) ||
        ehdr->e_shstrndx >= ehdr->e_shnum) {
        err_set(err, ERR_BAD_SHDR, "invalid section header count, size, or name index");
        return FAILURE;
    }

    // The ordinary section count is bounded above; widen before multiplying
    // and validate the complete range before allocating or reading the array.
    uint64_t size = (uint64_t)ehdr->e_shnum * sizeof(Elf64_Shdr);
    if (check_file_range(ehdr->e_shoff, size, file_size, err) != SUCCESS)
        return FAILURE;
    if (loader_reserve_metadata(metadata_bytes, size, err) != SUCCESS)
        return FAILURE;
    ldr->shdrs = malloc((size_t)size);
    if (!ldr->shdrs) {
        errno_set(err, ERR_HEAP, "allocating section headers");
        return FAILURE;
    }
    ldr->shdr_count = ehdr->e_shnum;
    if (loader_read_exact(fd, ldr->shdrs, (size_t)size,
                          (off_t)ehdr->e_shoff, err) != SUCCESS)
        return FAILURE;
    // Section zero is reserved. A section-name table, if advertised, must be
    // a string table. Name bytes are validated separately before retaining them.
    if (ldr->shdrs[0].sh_type != SHT_NULL ||
        (ehdr->e_shstrndx != SHN_UNDEF &&
         ldr->shdrs[ehdr->e_shstrndx].sh_type != SHT_STRTAB)) {
        err_set(err, ERR_BAD_SHDR, "invalid null section or section-name table type");
        return FAILURE;
    }
    return SUCCESS;
}

/**
 * Retain the advertised section-name string table, validating every name offset.
 *
 * @param fd Open ELF descriptor, borrowed for exact reads.
 * @param ldr Temporary image owning all partial allocations on failure.
 * @param file_size Source size in bytes, from fstat on fd.
 * @param metadata_bytes Caller-owned running storage reservation in bytes.
 * @param err Optional error output.
 * @return SUCCESS for absent/valid names, or FAILURE for malformed/unsupported
 *         names or I/O/allocation errors. No mapped section payload is required.
 */
static int read_section_names(int fd, loader_t *ldr, uint64_t file_size,
                              size_t *metadata_bytes, err_t *err) {
    if (ldr->ehdr.e_shstrndx == SHN_UNDEF)
        return SUCCESS;
    const Elf64_Shdr *names = &ldr->shdrs[ldr->ehdr.e_shstrndx];
    if (names->sh_flags & SHF_COMPRESSED) {
        err_set(err, ERR_UNSUPP, "compressed section names are unsupported");
        return FAILURE;
    }
    if (names->sh_size == 0 ||
        check_file_range(names->sh_offset, names->sh_size, file_size, err) != SUCCESS) {
        err_set(err, ERR_BAD_SHDR, "invalid section-name table range");
        return FAILURE;
    }
    if (loader_reserve_metadata(metadata_bytes, names->sh_size, err) != SUCCESS)
        return FAILURE;
    ldr->section_names_size = (size_t)names->sh_size;
    ldr->section_names = malloc(ldr->section_names_size);
    if (ldr->section_names == NULL) {
        errno_set(err, ERR_HEAP, "allocating section names");
        return FAILURE;
    }
    if (loader_read_exact(fd, ldr->section_names, ldr->section_names_size,
                          (off_t)names->sh_offset, err) != SUCCESS)
        return FAILURE;
    if (ldr->section_names[0] != '\0' ||
        ldr->section_names[ldr->section_names_size - 1] != '\0') {
        err_set(err, ERR_BAD_SHDR, "section names must start and end with NUL");
        return FAILURE;
    }
    for (size_t i = 0; i < ldr->shdr_count; i++) {
        if (ldr->shdrs[i].sh_name >= ldr->section_names_size) {
            err_set(err, ERR_BAD_SHDR, "section %zu has an invalid name offset", i);
            return FAILURE;
        }
    }
    return SUCCESS;
}

/**
 * Retain one symbol table and its strings in their original order.
 *
 * @param fd Borrowed source descriptor.
 * @param ldr Temporary image supplying already validated section headers.
 * @param table Caller-owned descriptor attached to ldr; owns partial allocations.
 * @param file_size Source size in bytes.
 * @param metadata_bytes Caller-owned running storage reservation in bytes.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE; caller releases partial state with the loader.
 */
static int read_symbol_table(int fd, loader_t *ldr,
                             loader_symbol_table_t *table,
                             uint64_t file_size, size_t *metadata_bytes, err_t *err) {
    const Elf64_Shdr *shdr = &ldr->shdrs[table->section_index];
    // Entries are read directly as Elf64_Sym objects. Require complete entries
    // including entry zero, and bound sh_info (the first non-local index).
    // Validate sh_link before using it to index the section-header array.
    if (shdr->sh_entsize != sizeof(Elf64_Sym) ||
        shdr->sh_size < sizeof(Elf64_Sym) ||
        shdr->sh_size % sizeof(Elf64_Sym) != 0 ||
        shdr->sh_info > shdr->sh_size / sizeof(Elf64_Sym) ||
        shdr->sh_link >= ldr->shdr_count) {
        err_set(err, ERR_BAD_SHDR, "invalid symbol table size, local boundary, or string link");
        return FAILURE;
    }
    // sh_link, rather than a conventional name such as .strtab, chooses this
    // table's strings. Static and dynamic tables can use different offsets for
    // the same name, so each descriptor retains its own linked string bytes.
    const Elf64_Shdr *strings = &ldr->shdrs[shdr->sh_link];
    if (strings->sh_type != SHT_STRTAB || strings->sh_size == 0) {
        err_set(err, ERR_BAD_SHDR, "symbol table must link to a non-empty string table");
        return FAILURE;
    }
    // Compressed sections contain an extra header and encoded payload, which
    // cannot be interpreted directly as symbols or NUL-terminated strings.
    if ((shdr->sh_flags | strings->sh_flags) & SHF_COMPRESSED) {
        err_set(err, ERR_UNSUPP, "compressed symbol metadata is unsupported");
        return FAILURE;
    }
    if (check_file_range(shdr->sh_offset, shdr->sh_size, file_size, err) != SUCCESS ||
        check_file_range(strings->sh_offset, strings->sh_size, file_size, err) != SUCCESS)
        return FAILURE;
    if (loader_reserve_metadata(metadata_bytes, shdr->sh_size, err) != SUCCESS ||
        loader_reserve_metadata(metadata_bytes, strings->sh_size, err) != SUCCESS)
        return FAILURE;

    // The range checks above also establish that these sizes fit in size_t.
    table->symbol_count = shdr->sh_size / sizeof(Elf64_Sym);
    table->strings_size = (size_t)strings->sh_size;
    table->symbols = malloc((size_t)shdr->sh_size);
    if (!table->symbols) {
        errno_set(err, ERR_HEAP, "allocating symbol table");
        return FAILURE;
    }
    table->strings = malloc(table->strings_size);
    if (!table->strings) {
        errno_set(err, ERR_HEAP, "allocating symbol strings");
        return FAILURE;
    }
    // Keep raw entry order, including undefined entries, so future relocation
    // handling can still refer to symbols by their original table indices.
    if (loader_read_exact(fd, table->symbols, (size_t)shdr->sh_size,
                          (off_t)shdr->sh_offset, err) != SUCCESS ||
        loader_read_exact(fd, table->strings, table->strings_size,
                          (off_t)strings->sh_offset, err) != SUCCESS)
        return FAILURE;

    return loader_validate_symbol_table(ldr, table, err);
}

int loader_validate_symbol_table(const loader_t *ldr, const loader_symbol_table_t *table,
                                 err_t *err) {
    // A final NUL bounds every in-range name, including substring references.
    if (table->strings[0] != '\0' ||
        table->strings[table->strings_size - 1] != '\0') {
        err_set(err, ERR_BAD_SHDR, "symbol strings must start and end with NUL");
        return FAILURE;
    }
    for (size_t i = 0; i < table->symbol_count; i++) {
        const Elf64_Sym *sym = &table->symbols[i];
        // st_name is a byte offset, while an ordinary st_shndx indexes shdrs.
        // Reserved indices such as SHN_ABS and SHN_COMMON describe special
        // values and must not be mistaken for out-of-range array indices.
        if (sym->st_name >= table->strings_size ||
            (table->section_index != SIZE_MAX && sym->st_shndx < SHN_LORESERVE &&
             sym->st_shndx >= ldr->shdr_count)) {
            err_set(err, ERR_BAD_SHDR, "symbol %zu has an invalid name or section index", i);
            return FAILURE;
        }
        // Unlike other special indices, SHN_XINDEX needs a companion
        // SHT_SYMTAB_SHNDX section to recover the actual section index.
        if (sym->st_shndx == SHN_XINDEX) {
            err_set(err, ERR_UNSUPP, "extended symbol section indices are unsupported");
            return FAILURE;
        }
    }
    return SUCCESS;
}

/**
 * Build one stable record per raw entry after validating all symbol tables.
 *
 * @param ldr Temporary image owning raw tables and the resulting records.
 * @param metadata_bytes Caller-owned running storage reservation in bytes.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE; ldr owns any partial state for rollback.
 */
static int build_symbol_records(loader_t *ldr, size_t *metadata_bytes, err_t *err) {
    size_t count = 0;
    for (size_t i = 0; i < ldr->symbol_table_count; i++) {
        size_t table_count = ldr->symbol_tables[i].symbol_count;
        // Bound the aggregate allocation as well as each individual table.
        if (table_count > SIZE_MAX / sizeof(*ldr->symbols) - count) {
            err_set(err, ERR_HEAP, "symbol record array is too large");
            return FAILURE;
        }
        count += table_count;
    }
    if (count == 0)
        return SUCCESS;
    if (loader_reserve_metadata(metadata_bytes, count * sizeof(*ldr->symbols), err) != SUCCESS)
        return FAILURE;
    ldr->symbols = calloc(count, sizeof(*ldr->symbols));
    if (!ldr->symbols) {
        errno_set(err, ERR_HEAP, "allocating symbol records");
        return FAILURE;
    }
    ldr->symbol_count = count;

    // Flatten table order without filtering duplicates, unnamed entries, or
    // imports. Keeping the source indices lets callers recover every raw entry.
    size_t index = 0;
    for (size_t i = 0; i < ldr->symbol_table_count; i++) {
        const loader_symbol_table_t *table = &ldr->symbol_tables[i];
        for (size_t j = 0; j < table->symbol_count; j++) {
            loader_symbol_t *symbol = &ldr->symbols[index++];
            symbol->elf = table->symbols[j];
            symbol->name = table->strings + symbol->elf.st_name;
            symbol->table_index = i;
            symbol->symbol_index = j;
        }
    }
    return SUCCESS;
}

/**
 * Retain section-backed symbol tables in their original section order.
 *
 * @param fd Borrowed source descriptor.
 * @param ldr Temporary loader with validated section headers.
 * @param file_size Source size in bytes.
 * @param metadata_bytes Running retained metadata reservation in bytes.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE; partial allocations remain owned for rollback.
 */
static int read_section_symbol_tables(int fd, loader_t *ldr, uint64_t file_size,
                                       size_t *metadata_bytes, err_t *err) {
    // Count first to allocate the descriptor list once. Discovery uses section
    // types, so it also works without names or with only a dynamic symbol table.
    size_t count = 0;
    for (size_t i = 0; i < ldr->shdr_count; i++) {
        uint32_t type = ldr->shdrs[i].sh_type;
        if (type == SHT_SYMTAB || type == SHT_DYNSYM)
            count++;
    }
    if (count == 0)
        return SUCCESS;
    if (loader_reserve_metadata(metadata_bytes,
                                count * sizeof(*ldr->symbol_tables), err) != SUCCESS)
        return FAILURE;
    ldr->symbol_tables = calloc(count, sizeof(*ldr->symbol_tables));
    if (!ldr->symbol_tables) {
        errno_set(err, ERR_HEAP, "allocating symbol table list");
        return FAILURE;
    }
    // All entries are zeroed so unload can clean up any partial failure.
    ldr->symbol_table_count = count;
    // The compact descriptor index differs from the source section index.
    // Retain both relationships by recording i in each descriptor.
    size_t table_index = 0;
    for (size_t i = 0; i < ldr->shdr_count; i++) {
        uint32_t type = ldr->shdrs[i].sh_type;
        if (type != SHT_SYMTAB && type != SHT_DYNSYM)
            continue;
        loader_symbol_table_t *table = &ldr->symbol_tables[table_index++];
        table->section_index = i;
        if (read_symbol_table(fd, ldr, table, file_size, metadata_bytes, err) != SUCCESS) {
            err_ctx(err, "reading symbol table section %zu", i);
            return FAILURE;
        }
    }
    return SUCCESS;
}

/**
 * Populate optional metadata while the source file is open.
 * @param fd Borrowed source descriptor.
 * @param ldr Temporary loader owning any partial allocations.
 * @param file_size Source size in bytes, captured by the load transaction.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE; the caller releases partial state.
 */
int loader_read_symbols(int fd, loader_t *ldr, uint64_t file_size, err_t *err) {
    size_t metadata_bytes = 0;
    if (read_shdrs(fd, ldr, file_size, &metadata_bytes, err) != SUCCESS) {
        err_ctx(err, "reading section headers");
        return FAILURE;
    }
    if (read_section_names(fd, ldr, file_size, &metadata_bytes, err) != SUCCESS) {
        err_ctx(err, "reading section names");
        return FAILURE;
    }
    if (read_section_symbol_tables(fd, ldr, file_size, &metadata_bytes, err) != SUCCESS ||
        loader_read_dynamic_metadata(ldr, &metadata_bytes, err) != SUCCESS)
        return FAILURE;
    return build_symbol_records(ldr, &metadata_bytes, err);
}

/** Rank definition status without treating a common symbol as allocated. */
static int definition_rank(const loader_symbol_t *symbol) {
    uint16_t index = symbol->elf.st_shndx;
    if ((index > SHN_UNDEF && index < SHN_LORESERVE) || index == SHN_ABS)
        return 2;
    if (index == SHN_COMMON)
        return 1;
    return 0;
}

/** A deterministic inspection preference, not a shared-library search rule. */
static int binding_rank(const loader_symbol_t *symbol) {
    switch (ELF64_ST_BIND(symbol->elf.st_info)) {
    case STB_GLOBAL: return 3;
    case STB_WEAK: return 2;
    case STB_LOCAL: return 1;
    default: return 0;
    }
}

/** Resolve aliases after the caller's definition or containment comparison. */
static int prefer_symbol(const loader_t *ldr, const loader_symbol_t *candidate,
                         const loader_symbol_t *current) {
    int candidate_binding = binding_rank(candidate);
    int current_binding = binding_rank(current);
    if (candidate_binding != current_binding)
        return candidate_binding > current_binding;

    size_t candidate_section = ldr->symbol_tables[candidate->table_index].section_index;
    size_t current_section = ldr->symbol_tables[current->table_index].section_index;
    int candidate_static = candidate_section < ldr->shdr_count &&
                           ldr->shdrs[candidate_section].sh_type == SHT_SYMTAB;
    int current_static = current_section < ldr->shdr_count &&
                         ldr->shdrs[current_section].sh_type == SHT_SYMTAB;
    if (candidate_static != current_static)
        return candidate_static > current_static;

    // Callers scan original table/entry order. Retaining current on a tie
    // makes duplicate local names and same-address aliases predictable.
    return 0;
}

const loader_symbol_t *loader_find_symbol(const loader_t *ldr, const char *name) {
    if (!ldr || !name || !*name)
        return NULL;

    const loader_symbol_t *best = NULL;
    for (size_t i = 0; i < ldr->symbol_count; i++) {
        const loader_symbol_t *symbol = &ldr->symbols[i];
        if (strcmp(symbol->name, name) != 0)
            continue;
        if (!best || definition_rank(symbol) > definition_rank(best) ||
            (definition_rank(symbol) == definition_rank(best) &&
             prefer_symbol(ldr, symbol, best)))
            best = symbol;
    }
    return best;
}

/** Test membership without requiring mutable access or reading segment bytes. */
static int address_is_mapped(const loader_t *ldr, Elf64_Addr vaddr) {
    for (size_t i = 0; i < ldr->segment_count; i++) {
        const segment_t *segment = &ldr->segments[i];
        if (vaddr >= segment->vaddr && vaddr - segment->vaddr < segment->memsz)
            return 1;
    }
    return 0;
}

/**
 * Restrict ordinary address lookup while leaving every record inspectable.
 * @param ldr Borrowed image with mappings and optional sections.
 * @param symbol Borrowed record from the image.
 * @return Nonzero for a usable ordinary definition.
 */
int loader_symbol_has_image_definition(const loader_t *ldr, const loader_symbol_t *symbol) {
    if (ldr == NULL || symbol == NULL)
        return 0;
    const Elf64_Sym *elf = &symbol->elf;
    unsigned int type = ELF64_ST_TYPE(elf->st_info);
    if ((ldr->ehdr.e_type != ET_EXEC && ldr->ehdr.e_type != ET_DYN) ||
        (type != STT_FUNC && type != STT_OBJECT && type != STT_NOTYPE) ||
        elf->st_shndx == SHN_UNDEF || elf->st_shndx >= SHN_LORESERVE)
        return 0;
    if (ldr->shdr_count == 0)
        return type != STT_NOTYPE && symbol->table_index < ldr->symbol_table_count &&
               ldr->symbol_tables[symbol->table_index].section_index == SIZE_MAX &&
               address_is_mapped(ldr, elf->st_value);
    if (elf->st_shndx >= ldr->shdr_count)
        return 0;
    const Elf64_Shdr *section = &ldr->shdrs[elf->st_shndx];
    return (section->sh_flags & SHF_ALLOC) && !(section->sh_flags & SHF_TLS);
}

const loader_symbol_t *loader_symbol_at(const loader_t *ldr, Elf64_Addr vaddr,
                                        uint64_t *offset) {
    // ET_REL values are section offsets, not image addresses. The loader's
    // existing ELF checks do not restrict e_type, so lookup checks it here.
    if (!ldr || (ldr->ehdr.e_type != ET_EXEC && ldr->ehdr.e_type != ET_DYN) ||
        !address_is_mapped(ldr, vaddr))
        return NULL;

    const loader_symbol_t *best = NULL;
    for (size_t i = 0; i < ldr->symbol_count; i++) {
        const loader_symbol_t *symbol = &ldr->symbols[i];
        const Elf64_Sym *elf = &symbol->elf;
        if (!*symbol->name || ELF64_ST_TYPE(elf->st_info) == STT_NOTYPE ||
            !loader_symbol_has_image_definition(ldr, symbol) ||
            !address_is_mapped(ldr, elf->st_value) || vaddr < elf->st_value ||
            elf->st_size > UINT64_MAX - elf->st_value)
            continue;
        uint64_t delta = vaddr - elf->st_value;
        // Unknown size does not authorize extending a label to the next symbol.
        if (elf->st_size == 0 ? delta != 0 : delta >= elf->st_size)
            continue;
        if (!best || elf->st_value > best->elf.st_value ||
            (elf->st_value == best->elf.st_value &&
             (elf->st_size < best->elf.st_size ||
              (elf->st_size == best->elf.st_size && prefer_symbol(ldr, symbol, best)))))
            best = symbol;
    }
    // Leave the caller's offset untouched on a miss, including invalid input.
    if (best && offset)
        *offset = vaddr - best->elf.st_value;
    return best;
}

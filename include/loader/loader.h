/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * loader components:
 * - The mapped memory image
 * - ELF metadata
 * - virtual memory access abstraction (read x bytes at address y)
 *      - think about linear sweep disasm and CFG-based disassembly
 * - address translation / mapping queries
 * - relocations/imports/symbols
 */


#ifndef LOADER_H
#define LOADER_H
#include <elf.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "base/error.h"

/* Eager inspection limits per image. Metadata counts retained section/symbol
 * arrays and strings, including duplicated strings and flattened records.
 * Small program-header/segment descriptor arrays and the filename are separate. */
#define LOADER_MAX_IMAGE_BYTES (UINT64_C(512) * 1024 * 1024)
#define LOADER_MAX_METADATA_BYTES (UINT64_C(128) * 1024 * 1024)

typedef struct {
    uint64_t vaddr;
    uint64_t memsz; // size in virtual memory
    uint64_t filesz; // size in the binary file
    uint64_t file_offset; // Payload position in the source file
    uint32_t flags;
    uint8_t *data;
} segment_t;

/** Raw symbol table and its linked string table, owned by the loader. */
typedef struct {
    size_t section_index;   // Index into loader_t.shdrs, or SIZE_MAX for PT_DYNAMIC.
    Elf64_Sym *symbols;     // Original order, including the null/undefined entries.
    size_t symbol_count;
    char *strings;          // Names are strings + symbols[i].st_name.
    size_t strings_size;
} loader_symbol_table_t;

/** Symbol record for inspection and lookup; owned by its loader. */
typedef struct {
    Elf64_Sym elf;          // Unmodified ELF fields, including special values.
    const char *name;       // Borrows the source table's validated string storage.
    size_t table_index;     // Index into loader_t.symbol_tables.
    size_t symbol_index;    // Original index within that table's raw symbols.
} loader_symbol_t;

/** Dynamic relocation and its optional borrowed dynamic symbol. */
typedef struct {
    Elf64_Rela elf;             // Original offset, info, and explicit addend when present.
    const Elf64_Sym *symbol;    // NULL for STN_UNDEF (symbol index zero).
    const char *name;           // Borrows the selected dynamic string table.
    bool has_addend;            // Rel entries carry an implicit addend.
} loader_relocation_t;

typedef enum {
    LOADER_IMAGE_NONE = 0,
    LOADER_IMAGE_ELF,
    LOADER_IMAGE_RAW
} loader_image_format_t;

/** A loaded image, including format-specific metadata when available. */
typedef struct {
    char *filename;         // Owned source spelling; no canonicalization.
    /* Original ELF headers. Empty and raw images have no header metadata. */
    Elf64_Ehdr ehdr;
    Elf64_Phdr *phdrs;
    size_t phdr_count;

    /* Common mapped bytes. Addresses come from the source or supplied base. */
    segment_t *segments;
    size_t segment_count;

    /* Optional ELF section and symbol metadata. */
    Elf64_Shdr *shdrs;
    size_t shdr_count;
    char *section_names;   // Owned validated e_shstrndx string table, if present.
    size_t section_names_size;
    loader_symbol_table_t *symbol_tables;
    size_t symbol_table_count;
    loader_symbol_t *symbols;
    size_t symbol_count;
    loader_image_format_t format;
    loader_relocation_t *relocations; // Owned, ordered by target address.
    size_t relocation_count;
} loader_t;



/**
 * Load and map an AArch64 ELF file.
 *
 * On success, any image already owned by ldr is released and replaced. On
 * failure, the existing image is left unchanged. The loader must be
 * zero-initialized or have previously been initialized by this API.
 * Optional section headers, SHT_SYMTAB/SHT_DYNSYM entries, and their linked
 * strings and optional section-name strings are retained. Missing tables are allowed; malformed tables fail
 * the load. Extended section numbering and compressed symbol metadata are
 * currently unsupported. Symbol records are prepared for lookup; no
 * relocation or load bias is applied. Treat retained metadata as read-only.
 * Native ELF metadata parsing requires a little-endian host; other hosts fail
 * with ERR_UNSUPP before opening the file. Internal file offsets must be 64-bit.
 * Only regular ET_EXEC/ET_DYN files are supported. PT_LOAD alignment is checked;
 * overlapping mappings retain program-header order and reads choose the first
 * containing segment. Resource caps above apply to each replacement image.
 *
 * @param ldr Loader object to populate.
 * @param filename Path to the ELF file.
 * @param err Error object populated on failure.
 * @return SUCCESS on success or FAILURE on error.
 */
int loader_load_elf(loader_t *ldr, const char *filename, err_t *err);

/**
 * Load a regular flat binary as one file-backed mapping.
 *
 * The mapping covers [base, base + file size). The file must be nonempty,
 * fit the image budget, and have a representable exclusive end. A raw image
 * carries no ELF metadata. Aligned instruction fetches interpret its bytes
 * as little-endian AArch64 words through the shared fetch API.
 *
 * @param ldr Caller-owned zero-initialized or loaded object.
 * @param filename Borrowed path, copied into the image on success.
 * @param base Virtual byte address assigned to the first byte of the file.
 * @param err Optional diagnostic for invalid ranges, allocation, or I/O.
 * @return SUCCESS after replacement, or FAILURE with the current image intact.
 */
int loader_load_raw(loader_t *ldr, const char *filename, uint64_t base, err_t *err);

/**
 * Release all resources owned by a mapped image.
 *
 * The loader is reset to LOADER_IMAGE_NONE and may be safely unloaded again.
 *
 * @param ldr Loader object to unload; may be NULL.
 */
void loader_unload(loader_t *ldr);

/**
 * Release a loaded image through the original ELF loader API.
 *
 * @param ldr Loader object to unload; may be NULL.
 */
void loader_unload_elf(loader_t *ldr);

/**
 * Find a named symbol in this image, including unresolved/special metadata.
 *
 * Matching is exact and case-sensitive. Prefer ordinary/absolute definitions,
 * then common symbols, then undefined/other reserved indices. Within each
 * category prefer GLOBAL, WEAK, LOCAL, then other bindings; next prefer
 * SHT_SYMTAB over SHT_DYNSYM, then original table/entry order. This is an
 * inspection policy, not dynamic-linker resolution or a guarantee of an address.
 *
 * @param ldr Zero-initialized or loaded loader; NULL returns NULL.
 * @param name Symbol name; NULL or empty returns NULL.
 * @return Borrowed record, or NULL if absent. Valid until successful reload
 *         or unload; failed reload leaves the record valid.
 */
const loader_symbol_t *loader_find_symbol(const loader_t *ldr, const char *name);

/**
 * Check whether a symbol represents an ordinary image address.
 *
 * Section-based records require an allocated non-TLS section. Sectionless
 * dynamic functions and objects require a mapped start. Explicit ELF
 * assembly labels are supported when their section is available.
 *
 * @param ldr Borrowed image owning the symbol.
 * @param symbol Borrowed symbol record.
 * @return Nonzero for an ordinary address, zero otherwise.
 */
int loader_symbol_has_image_definition(const loader_t *ldr, const loader_symbol_t *symbol);

/**
 * Identify an imported function associated with one PLT relocation slot.
 * @param ldr Borrowed image with validated dynamic relocations.
 * @param address Virtual address of the slot, in bytes.
 * @return Borrowed name until replacement/unload, or NULL for absent or
 *         ambiguous information.
 */
const char *loader_import_at_slot(const loader_t *ldr, uint64_t address);

/**
 * Find a named function/object containing an ELF virtual address.
 *
 * Only ET_EXEC/ET_DYN images and ordinary functions or objects are eligible.
 * Both the symbol start and query must be mapped.
 * Nonzero sizes use [st_value, st_value + st_size); zero sizes match only
 * st_value. Overflowing symbol ranges are ignored. This does not establish
 * that the entire symbol range is readable in a single loader_read() call.
 *
 * Prefer the greatest containing start address, then the smallest size, then
 * the binding/table/order rules from loader_find_symbol(). Other symbol types
 * (including NOTYPE, TLS, and IFUNC) and special section indices are excluded.
 *
 * @param ldr Zero-initialized or loaded loader; NULL returns NULL.
 * @param vaddr Query in the same ELF address space used by loader_read().
 * @param offset Optional destination for vaddr - st_value; unchanged on miss.
 * @return Borrowed record with the same lifetime as loader_find_symbol(),
 *         or NULL if no eligible symbol contains the address.
 */
const loader_symbol_t *loader_symbol_at(const loader_t *ldr, Elf64_Addr vaddr,
                                        uint64_t *offset);

/**
 * Print an ELF file header.
 *
 * @param out Stream that receives the formatted header.
 * @param ehdr ELF header to print.
 * @param err Error object populated on failure.
 * @return SUCCESS on success or FAILURE on error.
 */
int loader_fprint_ehdr(FILE *out, const Elf64_Ehdr *ehdr, err_t *err);

/**
 * Print an array of ELF program headers.
 *
 * @param out Stream that receives the formatted headers.
 * @param phdrs Program-header array to print.
 * @param phdr_count Number of entries in phdrs.
 * @param err Error object populated on failure.
 * @return SUCCESS on success or FAILURE on error.
 */
int loader_fprint_phdrs(FILE *out, const Elf64_Phdr *phdrs,
                        size_t phdr_count, err_t *err);

/**
 * Return a retained section name without reading the source file.
 *
 * @param ldr Loaded image; NULL returns NULL.
 * @param index Original section index; an out-of-range index returns NULL.
 * @return Borrowed validated name, or an empty string if names are absent.
 *         Valid until successful reload/unload; failed reload preserves it.
 */
const char *loader_section_name(const loader_t *ldr, size_t index);

/**
 * Print the current image's source path, format, and entry or mapping range.
 * Control bytes and malformed UTF-8 in the displayed path are escaped.
 *
 * @param out Caller-owned stream, neither flushed nor closed.
 * @param ldr Borrowed image; metadata is never modified.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE/ERR_BAD_INPUT/ERR_IO; output may be partial.
 */
int loader_fprint_image(FILE *out, const loader_t *ldr, err_t *err);

/**
 * Print mapped ranges, known permissions, and file/zero-fill extents.
 *
 * @param out Caller-owned stream, neither flushed nor closed.
 * @param ldr Borrowed image; ranges use exclusive ends, without runtime load bias.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE/ERR_BAD_INPUT/ERR_IO; output may be partial.
 */
int loader_fprint_maps(FILE *out, const loader_t *ldr, err_t *err);

/**
 * Print original section indices, names, types, flags, addresses, and file offsets.
 * Control bytes and malformed UTF-8 in the displayed names are escaped.
 *
 * @param out Caller-owned stream, neither flushed nor closed.
 * @param ldr Borrowed image; NOBITS has memory size but no section file payload.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE/ERR_BAD_INPUT/ERR_IO; output may be partial.
 */
int loader_fprint_sections(FILE *out, const loader_t *ldr, err_t *err);

/**
 * Print validated dynamic relocations with their referenced symbols.
 * @param out Borrowed output stream, neither flushed nor closed.
 * @param ldr Borrowed loaded image.
 * @param err Optional error output for invalid arguments or writes.
 * @return SUCCESS or FAILURE; a stream error may leave partial output.
 */
int loader_fprint_relocations(FILE *out, const loader_t *ldr, err_t *err);

/**
 * Copy raw bytes from one mapped segment without alignment or endian conversion.
 *
 * @param ldr Borrowed zero-initialized or loaded image; never modified.
 * @param vaddr Mapped virtual byte address, without runtime load bias.
 * @param buf Caller-owned buffer of at least size bytes, disjoint from mapped
 *            storage. May be NULL only when size is zero; unchanged on failure.
 * @param size Byte count. The whole range must fit in the first containing
 *             segment, even if another segment is adjacent. Zero still requires
 *             a mapped starting address but performs no memory access.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE/ERR_BAD_INPUT for invalid arguments or ranges.
 *         No PF_R/PF_X permission is required for image inspection.
 */
int loader_read(loader_t *ldr, uint64_t vaddr, void *buf, size_t size, err_t *err);

/**
 * Fetch one aligned little-endian AArch64 instruction word for inspection.
 *
 * All four bytes must lie within one mapped segment. This does not decode the
 * word or require PF_X: mapped data and zero-filled memory can be inspected too.
 * General byte reads retain their existing alignment and byte-order behavior.
 *
 * @param ldr Loader containing the mapped image.
 * @param vaddr Four-byte-aligned instruction virtual address, in bytes.
 * @param out Caller-owned word output; unchanged on failure.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE for a missing argument, misalignment, or an
 *         unmapped/incomplete instruction. No decoding errors originate here.
 */
int loader_fetch_instruction(loader_t *ldr, uint64_t vaddr, uint32_t *out,
                              err_t *err);

/**
 * Read an unsigned 8-bit numeric value from mapped bytes.
 *
 * @param ldr Borrowed mapped image.
 * @param vaddr Mapped virtual byte address; no alignment restriction.
 * @param out Caller-owned value output, unchanged on failure; must not be NULL.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE/ERR_BAD_INPUT with the loader_read() range policy.
 */
int loader_read_u8(loader_t *ldr, uint64_t vaddr, uint8_t *out, err_t *err);

/**
 * Read an unsigned 16-bit little-endian value, independent of host byte order.
 *
 * @param ldr Borrowed mapped image.
 * @param vaddr Mapped virtual byte address; unaligned reads are allowed.
 * @param out Caller-owned value output, unchanged on failure; must not be NULL.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE/ERR_BAD_INPUT with the loader_read() range policy.
 */
int loader_read_u16(loader_t *ldr, uint64_t vaddr, uint16_t *out, err_t *err);

/**
 * Read an unsigned 32-bit little-endian value, independent of host byte order.
 *
 * @param ldr Borrowed mapped image.
 * @param vaddr Mapped virtual byte address; unaligned reads are allowed.
 * @param out Caller-owned value output, unchanged on failure; must not be NULL.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE/ERR_BAD_INPUT with the loader_read() range policy.
 */
int loader_read_u32(loader_t *ldr, uint64_t vaddr, uint32_t *out, err_t *err);

/**
 * Read an unsigned 64-bit little-endian value, independent of host byte order.
 *
 * @param ldr Borrowed mapped image.
 * @param vaddr Mapped virtual byte address; unaligned reads are allowed.
 * @param out Caller-owned value output, unchanged on failure; must not be NULL.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE/ERR_BAD_INPUT with the loader_read() range policy.
 */
int loader_read_u64(loader_t *ldr, uint64_t vaddr, uint64_t *out, err_t *err);


#endif

/* Section/symbol parsing, metadata ownership, and transactional failures. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "loader/loader.h"

#define VALID "../../data/valid/"
#define INVALID "../../data/invalid/"

/** Both tables retain their own strings and the original symbol indices. */
static void test_tables(void) {
    loader_t ldr = {0};
    err_t err = {0};
    assert(loader_load_elf(&ldr, VALID "symbols_both.elf", &err) == SUCCESS);
    assert(ldr.shdr_count == 6);
    assert(ldr.symbol_table_count == 2);
    assert(ldr.symbol_count == 6);
    // The lookup records must borrow the correct table's strings and retain
    // both source indices, including each table's unnamed null entry.
    for (size_t i = 0; i < ldr.symbol_count; i++) {
        const loader_symbol_t *symbol = &ldr.symbols[i];
        assert(symbol->table_index == i / 3);
        assert(symbol->symbol_index == i % 3);
        const loader_symbol_table_t *table = &ldr.symbol_tables[symbol->table_index];
        assert(memcmp(&symbol->elf, &table->symbols[symbol->symbol_index],
                      sizeof(symbol->elf)) == 0);
        assert(symbol->name == table->strings + symbol->elf.st_name);
    }
    const loader_symbol_t *main_symbol = loader_find_symbol(&ldr, "main");
    assert(main_symbol == &ldr.symbols[1]);
    assert(loader_find_symbol(&ldr, "puts") == &ldr.symbols[2]);
    uint64_t offset = UINT64_MAX;
    assert(loader_symbol_at(&ldr, 0x10003, &offset) == main_symbol);
    assert(offset == 3);
    // Both tables describe the same symbols, but their linked strings put
    // main and puts at different offsets. This catches reuse of the wrong
    // string table as well as accidental reordering/filtering of raw entries.
    for (size_t i = 0; i < ldr.symbol_table_count; i++) {
        const loader_symbol_table_t *table = &ldr.symbol_tables[i];
        assert(table->section_index == (i == 0 ? 2 : 4));
        assert(ldr.shdrs[table->section_index].sh_type == (i == 0 ? SHT_SYMTAB : SHT_DYNSYM));
        assert(table->symbol_count == 3);
        assert(table->strings_size == 11);
        assert(table->symbols[0].st_name == 0);
        assert(table->symbols[0].st_shndx == SHN_UNDEF);
        const Elf64_Sym *main_sym = &table->symbols[1];
        assert(strcmp(table->strings + main_sym->st_name, "main") == 0);
        assert(main_sym->st_value == 0x10000);
        assert(main_sym->st_size == 4);
        assert(main_sym->st_shndx == 1);
        assert(ELF64_ST_TYPE(main_sym->st_info) == STT_FUNC);
        assert(ELF64_ST_BIND(main_sym->st_info) == STB_GLOBAL);
        const Elf64_Sym *undefined = &table->symbols[2];
        assert(strcmp(table->strings + undefined->st_name, "puts") == 0);
        assert(undefined->st_shndx == SHN_UNDEF);
    }
    // Metadata is outside PT_LOAD in this fixture; the independent mapped
    // instruction must still be readable at its ELF virtual address.
    uint32_t word;
    assert(loader_read_u32(&ldr, 0x10000, &word, &err) == SUCCESS);
    assert(word == UINT32_C(0xD65F03C0));

    // Replacement must release all old symbol allocations even with no new ones.
    assert(loader_load_elf(&ldr, VALID "symbols_none.elf", &err) == SUCCESS);
    assert(ldr.shdr_count == 6);
    assert(ldr.symbol_tables == NULL && ldr.symbol_table_count == 0);
    assert(ldr.symbols == NULL && ldr.symbol_count == 0);
    assert(loader_find_symbol(&ldr, "main") == NULL);
    assert(loader_symbol_at(&ldr, 0x10000, NULL) == NULL);
    // Losing all sections must clear headers as well as symbol descriptors.
    assert(loader_load_elf(&ldr, VALID "symbols_no_sections.elf", &err) == SUCCESS);
    assert(ldr.shdrs == NULL && ldr.shdr_count == 0);
    assert(ldr.symbols == NULL && ldr.symbol_count == 0);
    assert(ldr.symbol_tables == NULL && ldr.symbol_table_count == 0);
    // Dynamic symbol parsing must not depend on an ordinary symbol table.
    assert(loader_load_elf(&ldr, VALID "symbols_dynamic.elf", &err) == SUCCESS);
    assert(ldr.symbol_table_count == 1);
    assert(ldr.shdrs[ldr.symbol_tables[0].section_index].sh_type == SHT_DYNSYM);
    assert(loader_find_symbol(&ldr, "main") == &ldr.symbols[1]);
    assert(loader_symbol_at(&ldr, 0x10000, NULL) == &ldr.symbols[1]);
    // NOBITS has no file payload; special symbol values are retained without
    // attempting to read memory at those values or resolve their meanings.
    assert(loader_load_elf(&ldr, VALID "symbols_nobits.elf", &err) == SUCCESS);
    assert(ldr.symbol_table_count == 2);
    assert(loader_load_elf(&ldr, VALID "symbols_special.elf", &err) == SUCCESS);
    assert(ldr.symbol_tables[0].symbols[1].st_shndx == SHN_ABS);
    assert(ldr.symbol_tables[0].symbols[2].st_shndx == SHN_COMMON);
    assert(ELF64_ST_TYPE(ldr.symbol_tables[1].symbols[1].st_info) == STT_TLS);
    assert(loader_find_symbol(&ldr, "main")->elf.st_shndx == SHN_ABS);
    assert(loader_symbol_at(&ldr, 0x10000, NULL) == NULL);
    loader_unload_elf(&ldr);
    assert(ldr.symbols == NULL && ldr.symbol_count == 0);
    assert(loader_find_symbol(&ldr, "main") == NULL);
    assert(ldr.shdrs == NULL && ldr.shdr_count == 0);
    assert(ldr.symbol_tables == NULL && ldr.symbol_table_count == 0);
    loader_unload_elf(&ldr);
}

/** Malformed and unsupported metadata must never replace the current image. */
static void test_bad_tables(void) {
    // Names match the generator's output suffixes. Unsupported encodings are
    // distinguished from malformed ordinary metadata by their error category.
    static const struct {
        const char *name;
        err_code_t code;
    } cases[] = {
        {"missing_shoff", ERR_BAD_SHDR}, {"shentsize", ERR_BAD_SHDR},
        {"shoff_overflow", ERR_BAD_SHDR}, {"shstrndx", ERR_BAD_SHDR},
        {"shstr_type", ERR_BAD_SHDR}, {"null_section", ERR_BAD_SHDR},
        {"reserved_count", ERR_BAD_SHDR}, {"extended_count", ERR_UNSUPP},
        {"extended_names", ERR_UNSUPP}, {"sym_entsize", ERR_BAD_SHDR},
        {"sym_size", ERR_BAD_SHDR}, {"empty_symtab", ERR_BAD_SHDR},
        {"sym_range", ERR_BAD_SHDR}, {"sym_overflow", ERR_BAD_SHDR},
        {"sym_info", ERR_BAD_SHDR}, {"link_range", ERR_BAD_SHDR},
        {"link_type", ERR_BAD_SHDR}, {"empty_strings", ERR_BAD_SHDR},
        {"strings_range", ERR_BAD_SHDR}, {"strings_overflow", ERR_BAD_SHDR},
        {"strings_start", ERR_BAD_SHDR}, {"strings_end", ERR_BAD_SHDR},
        {"name_range", ERR_BAD_SHDR}, {"symbol_section", ERR_BAD_SHDR},
        {"extended_symbol", ERR_UNSUPP}, {"compressed_symbols", ERR_UNSUPP},
        {"compressed_strings", ERR_UNSUPP}, {"second_table", ERR_BAD_SHDR},
        {"truncated_sections", ERR_BAD_SHDR},
    };
    loader_t ldr = {0};
    err_t err = {0};
    assert(loader_load_elf(&ldr, VALID "symbols_both.elf", &err) == SUCCESS);
    // Pointer identity checks ensure rollback preserves the original image,
    // rather than constructing an equivalent replacement after an error.
    Elf64_Shdr *shdrs = ldr.shdrs;
    loader_symbol_table_t *tables = ldr.symbol_tables;
    const loader_symbol_t *main_symbol = loader_find_symbol(&ldr, "main");
    assert(main_symbol != NULL);
    segment_t *segments = ldr.segments;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        char path[256];
        snprintf(path, sizeof(path), INVALID "symbols_%s.elf", cases[i].name);
        err_clear(&err);
        assert(loader_load_elf(&ldr, path, &err) == FAILURE);
        assert(err.code == cases[i].code);
        assert(strstr(err.msg, path) != NULL);
        assert(ldr.shdrs == shdrs && ldr.shdr_count == 6);
        assert(ldr.symbol_tables == tables && ldr.symbol_table_count == 2);
        assert(ldr.segments == segments);
        assert(ldr.symbol_count == 6);
        assert(loader_find_symbol(&ldr, "main") == main_symbol);
        assert(loader_symbol_at(&ldr, 0x10000, NULL) == main_symbol);
        assert(strcmp(main_symbol->name, "main") == 0);
        // Also dereference retained data: unchanged pointers alone do not show
        // that cleanup left their allocations and contents intact.
        assert(strcmp(tables[0].strings + tables[0].symbols[1].st_name, "main") == 0);
        uint32_t word;
        assert(loader_read_u32(&ldr, 0x10000, &word, NULL) == SUCCESS);
        assert(word == UINT32_C(0xD65F03C0));

        // Repeat without an existing image or error object. Partial parse
        // failures must leave a zero-initialized caller safe to unload too.
        loader_t empty = {0};
        assert(loader_load_elf(&empty, path, NULL) == FAILURE);
        assert(empty.shdrs == NULL && empty.symbol_tables == NULL);
        assert(empty.segments == NULL);
        assert(empty.symbols == NULL && empty.symbol_count == 0);
        loader_unload_elf(&empty);
    }
    loader_unload_elf(&ldr);
}

/** Cross-compiler output exercises real ELF tables in addition to fixtures. */
static void test_compiler_symbols(void) {
    loader_t ldr = {0};
    err_t err = {0};
    int found_main = 0;
    int found_symtab = 0;
    int found_dynsym = 0;
    assert(loader_load_elf(&ldr, VALID "sample1.elf", &err) == SUCCESS);
    // Compiler/linker versions may reorder tables and entries. Search by
    // metadata instead of baking synthetic fixture indices into this check.
    for (size_t i = 0; i < ldr.symbol_table_count; i++) {
        const loader_symbol_table_t *table = &ldr.symbol_tables[i];
        uint32_t type = ldr.shdrs[table->section_index].sh_type;
        found_symtab |= type == SHT_SYMTAB;
        found_dynsym |= type == SHT_DYNSYM;
        for (size_t j = 0; j < table->symbol_count; j++) {
            const Elf64_Sym *sym = &table->symbols[j];
            if (strcmp(table->strings + sym->st_name, "main") == 0) {
                // A real function's value should address bytes in the same
                // virtual image used by the CLI's instruction fetch.
                uint32_t word;
                assert(sym->st_shndx != SHN_UNDEF);
                assert(loader_read_u32(&ldr, sym->st_value, &word, &err) == SUCCESS);
                found_main = 1;
            }
        }
    }
    assert(found_main && found_symtab && found_dynsym);
    // Confirm the public API agrees with the independently traversed table,
    // then use its returned ELF address in the normal instruction-read API.
    const loader_symbol_t *main_symbol = loader_find_symbol(&ldr, "main");
    assert(main_symbol != NULL);
    assert(ELF64_ST_TYPE(main_symbol->elf.st_info) == STT_FUNC);
    uint32_t word;
    assert(loader_read_u32(&ldr, main_symbol->elf.st_value, &word, &err) == SUCCESS);
    uint64_t offset = UINT64_MAX;
    assert(loader_symbol_at(&ldr, main_symbol->elf.st_value, &offset) == main_symbol);
    assert(offset == 0);
    loader_unload_elf(&ldr);
}

int main(void) {
    test_tables();
    test_bad_tables();
    test_compiler_symbols();
    puts("Section and symbol-table tests: PASSED");
    return 0;
}

/*
 * Query policy tests use small in-memory records to isolate ambiguity and
 * address arithmetic from file parsing. test_symbols.c covers the complete
 * ELF-to-record pipeline and owns/unloads real images.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "loader/loader.h"

typedef struct {
    loader_t ldr;
    loader_symbol_t symbols[32];
    loader_symbol_table_t tables[2];
    Elf64_Shdr sections[4];
    segment_t segment;
} lookup_fixture_t;

/** Set up an image whose dynamic table deliberately precedes its static one. */
static void init_fixture(lookup_fixture_t *fixture) {
    memset(fixture, 0, sizeof(*fixture));
    fixture->ldr.ehdr.e_type = ET_EXEC;
    fixture->ldr.symbols = fixture->symbols;
    fixture->ldr.symbol_tables = fixture->tables;
    fixture->ldr.symbol_table_count = 2;
    fixture->ldr.shdrs = fixture->sections;
    fixture->ldr.shdr_count = 4;
    fixture->sections[1].sh_flags = SHF_ALLOC;
    fixture->sections[2].sh_type = SHT_DYNSYM;
    fixture->sections[3].sh_type = SHT_SYMTAB;
    fixture->tables[0].section_index = 2;
    fixture->tables[1].section_index = 3;
    fixture->segment.vaddr = 0x1000;
    fixture->segment.memsz = 0x100;
    fixture->ldr.segments = &fixture->segment;
    fixture->ldr.segment_count = 1;
    // These fields borrow stack/literal storage and query no segment bytes.
    // This fixture must never be passed to loader_unload_elf().
}

/** Append a query record; callers retain its pointer to check selection. */
static loader_symbol_t *add_symbol(lookup_fixture_t *fixture, const char *name,
                                   unsigned int binding, unsigned int type,
                                   uint16_t section, uint64_t value,
                                   uint64_t size, size_t table) {
    assert(fixture->ldr.symbol_count < 32 && table < 2);
    loader_symbol_t *symbol = &fixture->symbols[fixture->ldr.symbol_count++];
    symbol->name = name;
    symbol->elf.st_info = ELF64_ST_INFO(binding, type);
    symbol->elf.st_shndx = section;
    symbol->elf.st_value = value;
    symbol->elf.st_size = size;
    symbol->table_index = table;
    symbol->symbol_index = fixture->tables[table].symbol_count++;
    return symbol;
}

/** Definition status outranks binding, which outranks table source and order. */
static void test_name_precedence(void) {
    lookup_fixture_t fixture;
    init_fixture(&fixture);
    loader_t *ldr = &fixture.ldr;
    loader_symbol_t *undefined = add_symbol(&fixture, "target", STB_GLOBAL,
                                             STT_FUNC, SHN_UNDEF, 0, 0, 0);
    assert(loader_find_symbol(ldr, "target") == undefined);
    loader_symbol_t *common = add_symbol(&fixture, "target", STB_GLOBAL,
                                          STT_OBJECT, SHN_COMMON, 8, 8, 0);
    assert(loader_find_symbol(ldr, "target") == common);
    loader_symbol_t *local = add_symbol(&fixture, "target", STB_LOCAL,
                                         STT_FUNC, 1, 0x1000, 16, 0);
    assert(loader_find_symbol(ldr, "target") == local);
    loader_symbol_t *weak = add_symbol(&fixture, "target", STB_WEAK,
                                        STT_FUNC, 1, 0x1010, 16, 0);
    assert(loader_find_symbol(ldr, "target") == weak);
    loader_symbol_t *global = add_symbol(&fixture, "target", STB_GLOBAL,
                                          STT_FUNC, 1, 0x1020, 16, 0);
    assert(loader_find_symbol(ldr, "target") == global);
    // A static weak definition must not beat a dynamic global definition.
    add_symbol(&fixture, "target", STB_WEAK, STT_FUNC, 1, 0x1030, 16, 1);
    assert(loader_find_symbol(ldr, "target") == global);
    loader_symbol_t *static_global = add_symbol(&fixture, "target", STB_GLOBAL,
                                                 STT_FUNC, 1, 0x1040, 16, 1);
    assert(loader_find_symbol(ldr, "target") == static_global);
    add_symbol(&fixture, "target", STB_GLOBAL, STT_FUNC, 1, 0x1050, 16, 1);
    assert(loader_find_symbol(ldr, "target") == static_global);

    // Local duplicates remain inspectable; their first original entry wins.
    loader_symbol_t *first = add_symbol(&fixture, "local", STB_LOCAL,
                                         STT_FUNC, 1, 0x1060, 16, 1);
    first->elf.st_other = STV_HIDDEN;
    add_symbol(&fixture, "local", STB_LOCAL, STT_FUNC, 1, 0x1070, 16, 1);
    assert(loader_find_symbol(ldr, "local") == first);
    assert(loader_find_symbol(ldr, "Target") == NULL);
    assert(loader_find_symbol(ldr, "targ") == NULL);
    assert(loader_find_symbol(ldr, "missing") == NULL);
}

/** Containment is half-open; nested starts and smaller spans beat aliases. */
static void test_address_precedence(void) {
    lookup_fixture_t fixture;
    init_fixture(&fixture);
    loader_t *ldr = &fixture.ldr;
    loader_symbol_t *outer = add_symbol(&fixture, "outer", STB_GLOBAL,
                                         STT_FUNC, 1, 0x1000, 64, 0);
    loader_symbol_t *inner = add_symbol(&fixture, "inner", STB_LOCAL,
                                         STT_OBJECT, 1, 0x1010, 16, 0);
    loader_symbol_t *narrow = add_symbol(&fixture, "narrow", STB_WEAK,
                                          STT_FUNC, 1, 0x1010, 8, 0);
    uint64_t offset = UINT64_MAX;
    assert(loader_symbol_at(ldr, 0x1000, &offset) == outer && offset == 0);
    assert(loader_symbol_at(ldr, 0x1017, &offset) == narrow && offset == 7);
    assert(loader_symbol_at(ldr, 0x1018, &offset) == inner && offset == 8);
    assert(loader_symbol_at(ldr, 0x1020, &offset) == outer && offset == 32);
    assert(loader_symbol_at(ldr, 0x103F, &offset) == outer && offset == 63);
    assert(loader_symbol_at(ldr, 0x1040, &offset) == NULL && offset == 63);
    assert(loader_symbol_at(ldr, 0x0FFF, &offset) == NULL && offset == 63);

    // With identical bounds, binding and static-table preference break ties.
    loader_symbol_t *alias = add_symbol(&fixture, "alias", STB_GLOBAL,
                                         STT_FUNC, 1, 0x1010, 8, 0);
    assert(loader_symbol_at(ldr, 0x1011, NULL) == alias);
    loader_symbol_t *static_alias = add_symbol(&fixture, "static_alias", STB_GLOBAL,
                                                STT_FUNC, 1, 0x1010, 8, 1);
    add_symbol(&fixture, "later_alias", STB_GLOBAL, STT_FUNC, 1, 0x1010, 8, 1);
    assert(loader_symbol_at(ldr, 0x1011, NULL) == static_alias);

    // Unknown size permits only an exact address, even inside another symbol.
    loader_symbol_t *zero = add_symbol(&fixture, "zero", STB_LOCAL,
                                        STT_OBJECT, 1, 0x1014, 0, 1);
    assert(loader_symbol_at(ldr, 0x1014, &offset) == zero && offset == 0);
    assert(loader_symbol_at(ldr, 0x1015, &offset) == static_alias && offset == 5);
    ldr->ehdr.e_type = ET_DYN;
    assert(loader_symbol_at(ldr, 0x1015, &offset) == static_alias && offset == 5);
}

/** Named special values are useful metadata but cannot label image addresses. */
static void test_address_exclusions(void) {
    static const unsigned int excluded_types[] = {
        STT_NOTYPE, STT_TLS, STT_FILE, STT_SECTION, STT_COMMON, STT_GNU_IFUNC
    };
    static const uint16_t excluded_sections[] = {
        SHN_UNDEF, SHN_ABS, SHN_COMMON, SHN_LORESERVE
    };
    lookup_fixture_t fixture;
    init_fixture(&fixture);
    loader_t *ldr = &fixture.ldr;
    loader_symbol_t *symbol = add_symbol(&fixture, "metadata", STB_GLOBAL,
                                          STT_FUNC, 1, 0x1000, 16, 0);
    // Mutations here construct individual query cases, not loaded ELF images.
    for (size_t i = 0; i < sizeof(excluded_types) / sizeof(excluded_types[0]); i++) {
        symbol->elf.st_info = ELF64_ST_INFO(STB_GLOBAL, excluded_types[i]);
        assert(loader_find_symbol(ldr, "metadata") == symbol);
        assert(loader_symbol_at(ldr, 0x1000, NULL) == NULL);
    }
    symbol->elf.st_info = ELF64_ST_INFO(STB_GLOBAL, STT_FUNC);
    for (size_t i = 0; i < sizeof(excluded_sections) / sizeof(excluded_sections[0]); i++) {
        symbol->elf.st_shndx = excluded_sections[i];
        assert(loader_find_symbol(ldr, "metadata") == symbol);
        assert(loader_symbol_at(ldr, 0x1000, NULL) == NULL);
    }
    symbol->elf.st_shndx = 1;
    fixture.sections[1].sh_flags = 0;
    assert(loader_symbol_at(ldr, 0x1000, NULL) == NULL);
    fixture.sections[1].sh_flags = SHF_ALLOC | SHF_TLS;
    assert(loader_symbol_at(ldr, 0x1000, NULL) == NULL);
    fixture.sections[1].sh_flags = SHF_ALLOC;
    symbol->name = "";
    assert(loader_symbol_at(ldr, 0x1000, NULL) == NULL);
    symbol->name = "metadata";

    ldr->ehdr.e_type = ET_REL;
    assert(loader_find_symbol(ldr, "metadata") == symbol);
    assert(loader_symbol_at(ldr, 0x1000, NULL) == NULL);
    ldr->ehdr.e_type = ET_CORE;
    assert(loader_symbol_at(ldr, 0x1000, NULL) == NULL);
    ldr->ehdr.e_type = ET_EXEC;

    // A nominal symbol range cannot authorize a start/query outside PT_LOAD.
    symbol->elf.st_value = 0x0F00;
    symbol->elf.st_size = 0x200;
    assert(loader_symbol_at(ldr, 0x1000, NULL) == NULL);
    symbol->elf.st_value = 0x1000;
    assert(loader_symbol_at(ldr, 0x1100, NULL) == NULL);
    assert(loader_symbol_at(ldr, 0x1000, NULL) == symbol);
}

/** Address zero is valid; overflowing ranges must not wrap into a match. */
static void test_boundaries_and_empty_input(void) {
    lookup_fixture_t fixture;
    init_fixture(&fixture);
    loader_t *ldr = &fixture.ldr;
    uint64_t offset = 123;
    assert(loader_find_symbol(NULL, "name") == NULL);
    assert(loader_find_symbol(ldr, NULL) == NULL);
    assert(loader_find_symbol(ldr, "") == NULL);
    assert(loader_find_symbol(ldr, "name") == NULL);
    assert(loader_symbol_at(NULL, 0, &offset) == NULL && offset == 123);
    assert(loader_symbol_at(ldr, 0x1000, &offset) == NULL && offset == 123);
    loader_t empty = {0};
    assert(loader_find_symbol(&empty, "name") == NULL);
    assert(loader_symbol_at(&empty, 0, &offset) == NULL && offset == 123);

    fixture.segment.vaddr = 0;
    loader_symbol_t *zero = add_symbol(&fixture, "at_zero", STB_GLOBAL,
                                        STT_FUNC, 1, 0, 0, 0);
    assert(loader_symbol_at(ldr, 0, &offset) == zero && offset == 0);
    assert(loader_symbol_at(ldr, 1, &offset) == NULL && offset == 0);

    fixture.segment.vaddr = UINT64_MAX - 0xFF;
    fixture.segment.memsz = 0xFF;
    loader_symbol_t *high = add_symbol(&fixture, "high", STB_GLOBAL,
                                        STT_FUNC, 1, UINT64_MAX - 16, 32, 0);
    assert(loader_find_symbol(ldr, "high") == high);
    assert(loader_symbol_at(ldr, UINT64_MAX - 2, &offset) == NULL && offset == 0);
    high->elf.st_size = 16;
    assert(loader_symbol_at(ldr, UINT64_MAX - 1, &offset) == high && offset == 15);
    assert(loader_symbol_at(ldr, UINT64_MAX, &offset) == NULL && offset == 15);
}

int main(void) {
    test_name_precedence();
    test_address_precedence();
    test_address_exclusions();
    test_boundaries_and_empty_input();
    puts("Symbol lookup tests: PASSED");
    return 0;
}

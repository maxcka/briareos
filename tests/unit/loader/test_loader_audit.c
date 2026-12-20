#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "loader/internal/loader_internal.h"

/**
 * Verify rejected inputs leave both empty and populated callers untouched.
 */
static void test_malformed_inputs(void) {
    static const struct {
        const char *name;
        err_code_t code;
    } cases[] = {
        {"magic", ERR_UNSUPP}, {"class", ERR_UNSUPP}, {"endian", ERR_UNSUPP},
        {"ident_version", ERR_UNSUPP}, {"header_version", ERR_UNSUPP},
        {"header_size", ERR_UNSUPP}, {"machine", ERR_UNSUPP},
        {"none_type", ERR_UNSUPP}, {"rel_type", ERR_UNSUPP},
        {"core_type", ERR_UNSUPP}, {"unknown_type", ERR_UNSUPP},
        {"phnum_zero", ERR_BAD_PHDR}, {"phnum_extended", ERR_UNSUPP},
        {"phentsize", ERR_BAD_PHDR}, {"phoff_zero", ERR_BAD_PHDR},
        {"no_load", ERR_BAD_PHDR}, {"file_larger", ERR_BAD_PHDR},
        {"virtual_overflow", ERR_BAD_PHDR}, {"file_overflow", ERR_BAD_PHDR},
        {"file_outside", ERR_BAD_PHDR}, {"alignment", ERR_BAD_PHDR},
        {"congruence", ERR_BAD_PHDR}, {"image_limit", ERR_UNSUPP},
        {"aggregate_limit", ERR_UNSUPP}, {"all_empty", ERR_BAD_PHDR},
        {"truncated_header", ERR_IO}, {"truncated_phdrs", ERR_BAD_PHDR},
        {"truncated_payload", ERR_BAD_PHDR}, {"truncated_sections", ERR_BAD_SHDR}
    };
    loader_t ldr = {0};
    assert(ldr.format == LOADER_IMAGE_NONE);
    assert(loader_load_elf(&ldr, "../../data/valid/symbols_named_sections.elf", NULL) == SUCCESS);
    assert(ldr.format == LOADER_IMAGE_ELF);
    const loader_symbol_t *borrowed = loader_find_symbol(&ldr, "main");
    assert(borrowed != NULL);
    unsigned char saved[sizeof(ldr)];
    memcpy(saved, &ldr, sizeof(ldr));
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        char path[128];
        snprintf(path, sizeof(path), "../../data/invalid/loader_%s.elf", cases[i].name);
        for (int existing = 0; existing <= 1; existing++) {
            loader_t empty = {0};
            loader_t *target = existing ? &ldr : &empty;
            err_t err = {0};
            assert(loader_load_elf(target, path, &err) == FAILURE);
            assert(err.code == cases[i].code);
            if (existing) {
                assert(memcmp(saved, &ldr, sizeof(ldr)) == 0);
                assert(loader_find_symbol(&ldr, "main") == borrowed);
                assert(strcmp(borrowed->name, "main") == 0);
                uint32_t word;
                assert(loader_fetch_instruction(&ldr, 0x10000, &word, NULL) == SUCCESS);
                assert(word == UINT32_C(0xd65f03c0));
            } else {
                assert(empty.format == LOADER_IMAGE_NONE);
                assert(empty.filename == NULL && empty.segments == NULL);
                assert(empty.phdrs == NULL && empty.shdrs == NULL && empty.symbols == NULL);
                assert(empty.symbol_tables == NULL && empty.section_names == NULL);
                assert(empty.segment_count == 0 && empty.symbol_table_count == 0);
                loader_unload_elf(&empty);
                loader_unload_elf(&empty);
            }
        }
    }
    assert(loader_load_elf(&ldr, "/dev/null", NULL) == FAILURE);
    assert(loader_load_elf(&ldr, ".", NULL) == FAILURE);
    assert(memcmp(saved, &ldr, sizeof(ldr)) == 0);
    // Successful replacement ends the previous borrowed pointers' lifetime.
    assert(loader_load_elf(&ldr, "../../data/valid/loader_dyn.elf", NULL) == SUCCESS);
    assert(ldr.format == LOADER_IMAGE_ELF && ldr.ehdr.e_type == ET_DYN && ldr.symbol_count == 0);
    assert(loader_find_symbol(&ldr, "main") == NULL);
    loader_unload(&ldr);
    loader_unload_elf(&ldr);
    loader_unload_elf(NULL);
    assert(ldr.format == LOADER_IMAGE_NONE);
    assert(ldr.filename == NULL && ldr.segments == NULL && ldr.phdrs == NULL);
}

/** Exercise deliberate overlap precedence, adjacency, alignment, and zero fill. */
static void test_mapping_policies(void) {
    loader_t ldr = {0};
    uint8_t bytes[8] = {0};
    assert(loader_load_elf(&ldr, "../../data/valid/loader_overlap.elf", NULL) == SUCCESS);
    assert(ldr.segment_count == 2 && ldr.segments[0].vaddr == 0x2000);
    assert(loader_read(&ldr, 0x2002, bytes, 2, NULL) == SUCCESS);
    assert(bytes[0] == 3 && bytes[1] == 4); // First header wins the overlap.
    assert(loader_read(&ldr, 0x2004, bytes, 2, NULL) == SUCCESS);
    assert(bytes[0] == 0xcc && bytes[1] == 0xdd);
    memset(bytes, 0xa5, sizeof(bytes));
    assert(loader_read(&ldr, 0x2002, bytes, 4, NULL) == FAILURE);
    assert(bytes[0] == 0xa5 && bytes[3] == 0xa5); // No retry using the second header.
    assert(loader_load_elf(&ldr, "../../data/valid/loader_adjacent.elf", NULL) == SUCCESS);
    assert(loader_read(&ldr, 0x2002, bytes, 4, NULL) == FAILURE);
    assert(loader_read(&ldr, 0x2004, bytes, 4, NULL) == SUCCESS && bytes[0] == 0xaa);
    assert(loader_load_elf(&ldr, "../../data/valid/loader_exec.elf", NULL) == SUCCESS);
    assert(loader_read(&ldr, 0x2004, bytes, sizeof(bytes), NULL) == SUCCESS);
    for (size_t i = 0; i < sizeof(bytes); i++)
        assert(bytes[i] == 0);
    assert(loader_load_elf(&ldr, "../../data/valid/loader_bss.elf", NULL) == SUCCESS);
    uint64_t wide = UINT64_MAX;
    assert(loader_read_u64(&ldr, 0x2000, &wide, NULL) == SUCCESS && wide == 0);
    assert(loader_load_elf(&ldr, "../../data/valid/loader_empty_entry.elf", NULL) == SUCCESS);
    assert(ldr.segment_count == 1 && ldr.segments[0].vaddr == 0x2000);
    assert(loader_load_elf(&ldr, "../../data/valid/loader_align_one.elf", NULL) == SUCCESS);
    assert(loader_read(&ldr, 0x2001, bytes, 1, NULL) == SUCCESS && bytes[0] == 0x42);
    loader_unload_elf(&ldr);
}

/** Prove inclusive metadata-budget boundaries without allocating large buffers. */
static void test_metadata_budget(void) {
    size_t used = LOADER_MAX_METADATA_BYTES - 1;
    err_t err = {0};
    assert(loader_reserve_metadata(&used, 1, &err) == SUCCESS);
    assert(used == LOADER_MAX_METADATA_BYTES);
    assert(loader_reserve_metadata(&used, 0, &err) == SUCCESS);
    assert(loader_reserve_metadata(&used, 1, &err) == FAILURE);
    assert(err.code == ERR_UNSUPP && used == LOADER_MAX_METADATA_BYTES);
    used = 0;
    assert(loader_reserve_metadata(&used, UINT64_MAX, NULL) == FAILURE && used == 0);
}

/** Check flat mapping bounds and replacement between raw and ELF images. */
static void test_raw_image(void) {
    const char *elf = "../../data/valid/symbols_named_sections.elf";
    const uint8_t bytes[] = {0xc0, 0x03, 0x5f, 0xd6, 0x42};
    char path[] = "/tmp/briareos-raw-XXXXXX";
    int fd = mkstemp(path);
    assert(fd >= 0);

    loader_t ldr = {0};
    err_t err = {0};
    assert(loader_load_elf(&ldr, elf, NULL) == SUCCESS);
    assert(loader_find_symbol(&ldr, "main") != NULL);
    assert(loader_load_raw(&ldr, path, 0, &err) == FAILURE && err.code == ERR_BAD_INPUT);
    assert(ldr.format == LOADER_IMAGE_ELF && loader_find_symbol(&ldr, "main") != NULL);
    assert(write(fd, bytes, sizeof(bytes)) == sizeof(bytes));
    assert(loader_load_raw(&ldr, path, UINT64_MAX - sizeof(bytes) + 1, &err) == FAILURE);
    assert(err.code == ERR_BAD_INPUT && ldr.format == LOADER_IMAGE_ELF);

    uint64_t base = 0x12340000;
    assert(loader_load_raw(&ldr, path, base, NULL) == SUCCESS);
    assert(ldr.format == LOADER_IMAGE_RAW && ldr.segment_count == 1);
    const segment_t *segment = &ldr.segments[0];
    assert(segment->vaddr == base && segment->filesz == sizeof(bytes));
    assert(segment->memsz == sizeof(bytes) && segment->file_offset == 0);
    assert(ldr.ehdr.e_ident[EI_MAG0] == 0 && ldr.phdrs == NULL && ldr.phdr_count == 0);
    assert(ldr.shdrs == NULL && ldr.shdr_count == 0 && ldr.section_names == NULL);
    assert(ldr.symbols == NULL && ldr.symbol_tables == NULL && ldr.symbol_table_count == 0);
    assert(loader_find_symbol(&ldr, "main") == NULL);
    uint32_t word = 0;
    assert(loader_fetch_instruction(&ldr, base, &word, NULL) == SUCCESS);
    assert(word == UINT32_C(0xd65f03c0));
    assert(loader_fetch_instruction(&ldr, base + 4, &word, NULL) == FAILURE);
    assert(word == UINT32_C(0xd65f03c0));
    uint8_t last = 0;
    assert(loader_read_u8(&ldr, base + 4, &last, NULL) == SUCCESS && last == 0x42);
    assert(loader_read_u8(&ldr, base + 5, &last, NULL) == FAILURE);
    assert(loader_load_elf(&ldr, path, NULL) == FAILURE);
    assert(loader_load_raw(&ldr, "/dev/null", base, &err) == FAILURE && err.code == ERR_UNSUPP);
    assert(ftruncate(fd, (off_t)LOADER_MAX_IMAGE_BYTES + 1) == 0);
    assert(loader_load_raw(&ldr, path, base, &err) == FAILURE && err.code == ERR_UNSUPP);
    assert(ldr.format == LOADER_IMAGE_RAW && ldr.segments == segment);
    assert(loader_read_u8(&ldr, base + 4, &last, NULL) == SUCCESS && last == 0x42);

    assert(ftruncate(fd, sizeof(bytes)) == 0);
    assert(close(fd) == 0);
    assert(loader_load_raw(&ldr, ldr.filename, UINT64_MAX - sizeof(bytes), NULL) == SUCCESS);
    assert(loader_read_u8(&ldr, UINT64_MAX - 1, &last, NULL) == SUCCESS && last == 0x42);
    assert(loader_read_u8(&ldr, UINT64_MAX, &last, NULL) == FAILURE);
    assert(unlink(path) == 0);
    assert(loader_load_elf(&ldr, elf, NULL) == SUCCESS);
    assert(ldr.format == LOADER_IMAGE_ELF && loader_find_symbol(&ldr, "main") != NULL);
    loader_unload(&ldr);
    assert(ldr.format == LOADER_IMAGE_NONE);
}

/** @return Zero when malformed inputs and accepted mapping policies pass. */
int main(void) {
    test_malformed_inputs();
    test_mapping_policies();
    test_metadata_budget();
    test_raw_image();
    puts("Loader validation/lifecycle audit: PASSED");
    return 0;
}

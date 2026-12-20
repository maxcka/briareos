#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "loader/loader.h"

/** Check that section headings line up with short and wide numeric fields. */
static void check_section_columns(void) {
    char names[] = "\0.text\0.bss\0.wide";
    Elf64_Shdr sections[] = {
        {0},
        {.sh_name = 1, .sh_type = SHT_PROGBITS, .sh_flags = SHF_ALLOC | SHF_EXECINSTR,
         .sh_addr = 0x10000, .sh_offset = 0x100, .sh_size = 4},
        {.sh_name = 7, .sh_type = SHT_NOBITS, .sh_flags = SHF_WRITE | SHF_ALLOC,
         .sh_addr = 0x11000, .sh_offset = 0x104, .sh_size = 0x10},
        {.sh_name = 12, .sh_type = UINT32_MAX, .sh_flags = UINT64_MAX},
    };
    loader_t image = {
        .format = LOADER_IMAGE_ELF,
        .shdrs = sections,
        .shdr_count = sizeof(sections) / sizeof(sections[0]),
        .section_names = names,
        .section_names_size = sizeof(names),
    };
    const char expected[] =
        "Index Type       Flags              ELF virtual addr   File offset        Size (bytes)       Name / payload\n"
        "0     0          0x0                0x0000000000000000 0x0000000000000000 0x0000000000000000 -\n"
        "1     1          0x6                0x0000000000010000 0x0000000000000100 0x0000000000000004 .text\n"
        "2     8          0x3                0x0000000000011000 0x0000000000000104 0x0000000000000010 "
        ".bss (NOBITS: no file payload)\n"
        "3     4294967295 0xffffffffffffffff 0x0000000000000000 0x0000000000000000 0x0000000000000000 .wide\n";
    char output[sizeof(expected)] = {0};
    FILE *out = tmpfile();
    assert(out != NULL);
    assert(loader_fprint_sections(out, &image, NULL) == SUCCESS);
    rewind(out);
    assert(fread(output, 1, sizeof(output) - 1, out) == sizeof(expected) - 1);
    assert(strcmp(output, expected) == 0);
    assert(fgetc(out) == EOF && !ferror(out));
    assert(fclose(out) == 0);
}

/** Check column alignment for short fields, full-width numbers, and Rel addends. */
static void check_relocation_columns(void) {
    loader_relocation_t records[] = {
        {.elf = {0x1000, ELF64_R_INFO(0, R_AARCH64_RELATIVE), INT64_MIN},
         .has_addend = true},
        {.elf = {0x1008, ELF64_R_INFO(12, R_AARCH64_JUMP_SLOT), 0}, .name = "puts"},
        {.elf = {0x1010, ELF64_R_INFO(UINT32_MAX, UINT32_MAX), INT64_MAX},
         .name = "wide", .has_addend = true},
    };
    loader_t image = {
        .format = LOADER_IMAGE_ELF,
        .relocations = records,
        .relocation_count = sizeof(records) / sizeof(records[0]),
    };
    const char expected[] =
        "Target address     Type                        ID     Symbol               Addend Name\n"
        "0x0000000000001000 R_AARCH64_RELATIVE        1027          0 -9223372036854775808 -\n"
        "0x0000000000001008 R_AARCH64_JUMP_SLOT       1026         12             implicit puts\n"
        "0x0000000000001010 unknown             4294967295 4294967295  9223372036854775807 wide\n";
    char output[sizeof(expected)] = {0};
    FILE *out = tmpfile();
    assert(out != NULL);
    assert(loader_fprint_relocations(out, &image, NULL) == SUCCESS);
    rewind(out);
    assert(fread(output, 1, sizeof(output) - 1, out) == sizeof(expected) - 1);
    assert(strcmp(output, expected) == 0);
    assert(fgetc(out) == EOF && !ferror(out));
    assert(fclose(out) == 0);
}

/** @return Zero after retained metadata, formatting, rollback, and stream checks. */
int main(void) {
    check_section_columns();
    check_relocation_columns();
    loader_t ldr = {0};
    err_t err;
    char path[] = "../../data/valid/symbols_named_sections.elf";
    assert(loader_load_elf(&ldr, path, &err) == SUCCESS);
    assert(ldr.filename != path && strcmp(ldr.filename, path) == 0);
    assert(ldr.segment_count == 1 && ldr.segments[0].file_offset == 0x100);
    assert(strcmp(loader_section_name(&ldr, 1), ".text") == 0);
    assert(strcmp(loader_section_name(&ldr, 6), ".shstrtab") == 0);
    assert(loader_section_name(&ldr, 7) == NULL);
    const char *saved_name = loader_section_name(&ldr, 1);
    const char *saved_file = ldr.filename;
    const char *bad[] = {"name_offset", "names_start", "names_end", "names_range",
                         "names_empty", "names_compressed"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        char invalid[128];
        snprintf(invalid, sizeof(invalid), "../../data/invalid/symbols_%s.elf", bad[i]);
        assert(loader_load_elf(&ldr, invalid, &err) == FAILURE);
        assert(ldr.filename == saved_file && loader_section_name(&ldr, 1) == saved_name);
        assert(strcmp(saved_name, ".text") == 0);
    }
    FILE *out = tmpfile();
    assert(out != NULL);
    assert(loader_fprint_image(out, &ldr, &err) == SUCCESS);
    assert(loader_fprint_maps(out, &ldr, &err) == SUCCESS);
    assert(loader_fprint_sections(out, &ldr, &err) == SUCCESS);
    rewind(out);
    char text[4096] = {0};
    assert(fread(text, 1, sizeof(text) - 1, out) > 0);
    assert(strstr(text, "Type: EXEC (2)\nELF entry: 0x0000000000010000\n") != NULL);
    assert(strstr(text, "0x0000000000010000 0x0000000000010004 R-X") != NULL);
    assert(strstr(text, ".shstrtab") != NULL);
    assert(fclose(out) == 0);
    // Display escaping must leave the retained filename and section names raw.
    char *filename = ldr.filename;
    ldr.filename = "image\033[2J";
    char *section_name = ldr.section_names + ldr.shdrs[1].sh_name;
    memcpy(section_name, "\033[31m", 5);
    out = tmpfile();
    assert(out != NULL);
    assert(loader_fprint_image(out, &ldr, &err) == SUCCESS);
    assert(loader_fprint_sections(out, &ldr, &err) == SUCCESS);
    rewind(out);
    size_t length = fread(text, 1, sizeof(text) - 1, out);
    text[length] = '\0';
    assert(strchr(text, '\033') == NULL);
    assert(strstr(text, "File: image\\x1b[2J\n") != NULL);
    assert(strstr(text, "\\x1b[31m") != NULL);
    assert(strcmp(loader_section_name(&ldr, 1), "\033[31m") == 0);
    assert(fclose(out) == 0);
    ldr.filename = filename;
    out = fopen("/dev/null", "r");
    assert(out != NULL);
    assert(loader_fprint_image(out, &ldr, &err) == FAILURE && err.code == ERR_IO);
    clearerr(out);
    assert(loader_fprint_maps(out, &ldr, &err) == FAILURE && err.code == ERR_IO);
    clearerr(out);
    assert(loader_fprint_sections(out, &ldr, &err) == FAILURE && err.code == ERR_IO);
    assert(fclose(out) == 0);
    assert(loader_fprint_maps(NULL, &ldr, &err) == FAILURE);
    assert(loader_load_elf(&ldr, "../../data/valid/symbols_no_sections.elf", &err) == SUCCESS);
    assert(ldr.section_names == NULL && ldr.section_names_size == 0);
    assert(loader_section_name(&ldr, 0) == NULL);
    loader_unload_elf(&ldr);
    assert(ldr.filename == NULL && ldr.section_names == NULL);
    loader_unload_elf(&ldr);
    puts("Loader inspection tests: PASSED");
    return 0;
}

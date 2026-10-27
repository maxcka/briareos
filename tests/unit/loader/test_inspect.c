#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "loader/loader.h"

/** @return Zero after retained metadata, formatting, rollback, and stream checks. */
int main(void) {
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

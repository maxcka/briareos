#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cli/internal/address.h"

/**
 * Check a resolved address against an independently specified numeric result.
 *
 * @param ldr Borrowed synthetic image.
 * @param text Address token to resolve.
 * @param expected Expected virtual byte address.
 */
static void resolves(loader_t *ldr, const char *text, uint64_t expected) {
    Elf64_Addr address = 123;
    err_t err;
    assert(cli_resolve_address(ldr, text, &address, &err) == SUCCESS);
    assert(address == expected);
}

/** @return Zero after expression precedence, arithmetic, and failure contracts pass. */
int main(void) {
    Elf64_Shdr sections[2] = {{0}, {.sh_flags = SHF_ALLOC}};
    loader_symbol_t symbols[] = {
        {.name = "main", .elf = {.st_shndx = 1, .st_value = 0x1000}},
        {.name = "literal", .elf = {.st_shndx = 1, .st_value = 0x2000}},
        {.name = "literal+4", .elf = {.st_shndx = 1, .st_value = 0x3000}},
        {.name = "minus-name", .elf = {.st_shndx = 1, .st_value = 0x4000}},
        {.name = "top", .elf = {.st_shndx = 1, .st_value = UINT64_MAX}},
        {.name = "zero", .elf = {.st_shndx = 1, .st_value = 0}},
        {.name = "import", .elf = {.st_shndx = SHN_UNDEF}},
        {.name = "tls", .elf = {.st_shndx = 1, .st_info = ELF64_ST_INFO(STB_GLOBAL, STT_TLS)}}
    };
    loader_t ldr = {.ehdr = {.e_type = ET_EXEC}, .shdrs = sections,
        .shdr_count = 2, .symbols = symbols, .symbol_count = 8};
    resolves(&ldr, "main+4", 0x1004);
    resolves(&ldr, "main-0x10", 0xff0);
    resolves(&ldr, "main+010", 0x1008);
    resolves(&ldr, "main+0", 0x1000);
    resolves(&ldr, "literal+4", 0x3000);
    resolves(&ldr, "literal+4+4", 0x3004);
    resolves(&ldr, "minus-name-4", 0x3ffc);
    resolves(&ldr, "zero+0xffffffffffffffff", UINT64_MAX);
    resolves(&ldr, "top-18446744073709551615", 0);
    const char *bad[] = {"main+", "main-", "main+08", "main+0x", "main+word",
        "main+1+4", "main--4", "main+-4", "main+ 4", "missing+4", "import+4",
        "tls+4", "top+1", "zero-1", "main+18446744073709551616", "0x1000+4"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        Elf64_Addr address = 123;
        err_t err;
        assert(cli_resolve_address(&ldr, bad[i], &address, &err) == FAILURE);
        assert(address == 123 && err.code == ERR_BAD_INPUT);
    }
    puts("CLI symbol-relative address tests: PASSED");
    return 0;
}

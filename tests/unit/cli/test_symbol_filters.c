#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "cli/internal/symbols.h"

/** @return Zero after filter parsing contracts and immediate stream failures pass. */
int main(void) {
    err_t err;
    cli_symbol_options_t options = {.prefix = "saved", .type = STT_FUNC, .limit = 7};
    char *bad[] = {"symbols", "--limit", "0"};
    assert(cli_parse_symbol_options(3, bad, &options, &err) == FAILURE);
    assert(strcmp(options.prefix, "saved") == 0 && options.limit == 7 && options.type == STT_FUNC);
    char *good[] = {"symbols", "--prefix", "main", "--type", "function", "--limit", "1"};
    assert(cli_parse_symbol_options(7, good, &options, &err) == SUCCESS);
    assert(options.prefix == good[2] && options.type == STT_FUNC && options.limit == 1);
    loader_t ldr = {0};
    assert(loader_load_elf(&ldr, "../../data/valid/symbols_both.elf", &err) == SUCCESS);
    FILE *out = tmpfile();
    assert(out != NULL);
    assert(cli_fprint_symbols(out, &ldr, &options, &err) == SUCCESS);
    rewind(out);
    char row[256];
    assert(fgets(row, sizeof(row), out) && strstr(row, "Address"));
    assert(fgets(row, sizeof(row), out) && strstr(row, "main"));
    assert(fgets(row, sizeof(row), out) == NULL);
    assert(fclose(out) == 0);
    out = fopen("/dev/null", "r");
    assert(out != NULL);
    assert(cli_fprint_symbols(out, &ldr, &options, &err) == FAILURE && err.code == ERR_IO);
    assert(fclose(out) == 0);
    loader_unload_elf(&ldr);
    puts("CLI symbol filter tests: PASSED");
    return 0;
}

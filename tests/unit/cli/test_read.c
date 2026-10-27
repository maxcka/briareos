#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "cli/internal/read.h"

/**
 * Compare complete display text with a fixed expectation, including padding.
 *
 * @param out Caller-owned temporary output, repositioned for reading.
 * @param expected Authored display text including newlines.
 */
static void check_text(FILE *out, const char *expected) {
    char text[4096] = {0};
    rewind(out);
    assert(fread(text, 1, sizeof(text) - 1, out) < sizeof(text) - 1);
    assert(strcmp(text, expected) == 0);
}

/** @return Zero after byte-oriented formatting, bounds, and stream checks pass. */
int main(void) {
    uint8_t bytes[] = {0, 0x1f, 0x20, 0x41, 0x7e, 0x7f, 0x80, 0xff,
                      0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x61};
    segment_t segment = {.vaddr = 0x2000, .memsz = sizeof(bytes), .data = bytes};
    loader_t ldr = {.segments = &segment, .segment_count = 1};
    err_t err;
    FILE *out = tmpfile();
    assert(out != NULL);
    assert(cli_fprint_memory(out, &ldr, 0x2000, 17, &err) == SUCCESS);
    check_text(out, "Read 17 bytes at 0x0000000000002000:\n"
        "0x0000000000002000: 00 1f 20 41 7e 7f 80 ff 30 31 32 33 34 35 36 37  |.. A~...01234567|\n"
        "0x0000000000002010: 61                                              "
        " |a               |\n");
    assert(fclose(out) == 0);
    out = tmpfile();
    assert(out != NULL);
    assert(cli_fprint_memory(out, &ldr, 0x2000, 0, &err) == SUCCESS);
    check_text(out, "Read 0 bytes at 0x0000000000002000:\n");
    assert(fclose(out) == 0);
    out = tmpfile();
    assert(out != NULL);
    assert(cli_fprint_memory(out, &ldr, 0x2010, 2, &err) == FAILURE);
    assert(cli_fprint_memory(out, &ldr, 0x2011, 0, &err) == FAILURE);
    assert(cli_fprint_memory(out, &ldr, 0x2000, CLI_READ_MAX_BYTES + 1, &err) == FAILURE);
    assert(cli_fprint_memory(out, &ldr, UINT64_MAX, 2, &err) == FAILURE);
    check_text(out, "");
    assert(fclose(out) == 0);
    segment.vaddr = UINT64_MAX - 1;
    segment.memsz = 1;
    out = tmpfile();
    assert(out != NULL);
    assert(cli_fprint_memory(out, &ldr, UINT64_MAX - 1, 1, &err) == SUCCESS);
    check_text(out, "Read 1 byte at 0xfffffffffffffffe:\n"
        "0xfffffffffffffffe: 00                                              "
        " |.               |\n");
    assert(fclose(out) == 0);
    out = fopen("/dev/null", "r");
    assert(out != NULL);
    assert(cli_fprint_memory(out, &ldr, UINT64_MAX - 1, 1, &err) == FAILURE);
    assert(err.code == ERR_IO);
    assert(fclose(out) == 0);
    puts("CLI memory display tests: PASSED");
    return 0;
}

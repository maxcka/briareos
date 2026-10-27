#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>

#include "cli/internal/interrupt.h"
#include "cli/internal/disassemble.h"

typedef struct {
    bool completed_row;
    bool interrupt;
} failing_output_t;

/**
 * Interrupt after the first row or fail writes beginning with the next row.
 *
 * @param cookie Caller-owned failure mode and observed completion state.
 * @param bytes Borrowed bytes passed by unbuffered stdio.
 * @param size Byte count requested by stdio.
 * @return Full count for accepted writes, or -1/EIO after the first complete row.
 */
static ssize_t after_first_row(void *cookie, const char *bytes, size_t size) {
    failing_output_t *state = cookie;
    if (state->completed_row && !state->interrupt) {
        errno = EIO;
        return -1;
    }
    if (memchr(bytes, '\n', size) != NULL) {
        state->completed_row = true;
        if (state->interrupt)
            assert(raise(SIGINT) == 0);
    }
    return (ssize_t)size;
}

/**
 * Require complete sequential instruction rows, including across scan chunks.
 *
 * @param out Borrowed capture, rewound and consumed through EOF.
 * @param first ELF virtual byte address of the first expected instruction.
 * @param count Expected number of complete rows.
 */
static void assert_rows(FILE *out, Elf64_Addr first, size_t count) {
    rewind(out);
    char row[256];
    size_t rows = 0;
    size_t raw_column = 0;
    while (fgets(row, sizeof(row), out) != NULL) {
        unsigned long long address;
        assert(sscanf(row, "0x%llx", &address) == 1);
        assert(address == first + rows * 4);
        assert(strchr(row, '\n') != NULL);
        const char *raw = strstr(row, "d65f03c0  ret");
        assert(raw != NULL);
        if (rows == 0)
            raw_column = (size_t)(raw - row);
        assert((size_t)(raw - row) == raw_column);
        rows++;
    }
    assert(!ferror(out) && rows == count);
}

/** @return Zero after whole-function extent and partial-output checks pass. */
int main(void) {
    uint8_t bytes[1025 * 4];
    for (size_t i = 0; i < sizeof(bytes); i += 4) {
        bytes[i] = 0xc0;
        bytes[i + 1] = 0x03;
        bytes[i + 2] = 0x5f;
        bytes[i + 3] = 0xd6;
    }
    segment_t segment = {.vaddr = 0x2000, .memsz = sizeof(bytes), .data = bytes};
    Elf64_Shdr sections[2] = {{0}, {.sh_flags = SHF_ALLOC}};
    loader_symbol_t symbol = {.name = "1234", .elf = {.st_shndx = 1,
        .st_value = 0x2000, .st_size = sizeof(bytes), .st_info = STT_FUNC}};
    loader_t ldr = {.ehdr = {.e_type = ET_EXEC}, .segments = &segment,
        .segment_count = 1, .shdrs = sections, .shdr_count = 2,
        .symbols = &symbol, .symbol_count = 1};
    err_t err;
    FILE *out = tmpfile();
    assert(out != NULL);
    // The internal exact-name helper accepts names that resemble numbers.
    assert(cli_disassemble_function(out, &ldr, "1234", &err) == SUCCESS);
    assert_rows(out, 0x2000, 1025);
    assert(fclose(out) == 0);

    // A failure in the second chunk preserves all earlier output rows.
    segment.memsz = 256 * 4;
    out = tmpfile();
    assert(out != NULL);
    assert(cli_disassemble_function(out, &ldr, "1234", &err) == FAILURE);
    assert(err.code == ERR_BAD_INPUT);
    assert(strstr(err.msg, "fetching instruction at 0x0000000000002400") != NULL);
    assert_rows(out, 0x2000, 256);
    assert(fclose(out) == 0);

    segment.memsz = 6;
    symbol.elf.st_size = 8;
    out = tmpfile();
    assert(out != NULL);
    assert(cli_disassemble_function(out, &ldr, "1234", &err) == FAILURE);
    assert_rows(out, 0x2000, 1);
    assert(fclose(out) == 0);

    // An independent request can succeed after the image is made readable.
    segment.memsz = 8;
    out = tmpfile();
    assert(out != NULL);
    assert(cli_disassemble_function(out, &ldr, "1234", &err) == SUCCESS);
    assert_rows(out, 0x2000, 2);
    assert(fclose(out) == 0);

    for (unsigned int i = 0; i < 2; i++) {
        failing_output_t state = {.interrupt = i == 1};
        cookie_io_functions_t callbacks = {.write = after_first_row};
        if (state.interrupt)
            assert(cli_interrupt_init(&err) == SUCCESS);
        out = fopencookie(&state, "w", callbacks);
        assert(out != NULL && setvbuf(out, NULL, _IONBF, 0) == 0);
        assert(cli_disassemble_function(out, &ldr, "1234", &err) == FAILURE);
        assert(err.code == (state.interrupt ? ERR_INTERRUPTED : ERR_IO));
        assert(state.completed_row);
        assert(fclose(out) == 0);
        if (state.interrupt)
            assert(cli_interrupt_shutdown(&err) == SUCCESS);
    }
    puts("CLI whole-function disassembly tests: PASSED");
    return 0;
}

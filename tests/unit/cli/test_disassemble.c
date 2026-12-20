#define _GNU_SOURCE
#include <assert.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cli/internal/disassemble.h"
#include "cli/internal/interrupt.h"

/**
 * Compare complete stream contents with an independently authored expectation.
 *
 * @param out Read/write test stream, repositioned for reading by this helper.
 * @param expected Exact expected text, including row addresses and newlines.
 */
static void assert_output(FILE *out, const char *expected) {
    char actual[4096];
    size_t length;

    rewind(out);
    length = fread(actual, 1, sizeof(actual) - 1, out);
    actual[length] = '\0';
    assert(strcmp(actual, expected) == 0);
    assert(feof(out));
}

/**
 * Check supported and rejected words in one scan, including PC-relative output.
 */
static void test_rows_and_annotations(void) {
    uint8_t bytes[] = {
        0x00, 0x04, 0x00, 0x91, 0xc0, 0x03, 0x5f, 0xd6,
        0x01, 0x00, 0x00, 0xd4, 0x00, 0x00, 0xc0, 0x52,
        0x00, 0x00, 0x40, 0xa9, 0xfc, 0xff, 0xff, 0x97
    };
    segment_t segment = {.vaddr = 0, .memsz = sizeof(bytes), .data = bytes};
    loader_t ldr = {.segments = &segment, .segment_count = 1};
    const char *expected =
        "0x0:  91000400  add x0, x0, #0x1\n"
        "0x4:  d65f03c0  ret\n"
        "0x8:  d4000001  .inst 0xd4000001 // unsupported\n"
        "0xc:  52c00000  .inst 0x52c00000 // unallocated\n"
        "0x10: a9400000  .inst 0xa9400000 // unpredictable\n"
        "0x14: 97fffffc  bl 0x4\n";
    err_t err;
    FILE *out = tmpfile();

    assert(out != NULL);
    err_clear(&err);
    assert(cli_fprint_disassembly(out, &ldr, 0, 6, &err) == SUCCESS);
    assert(err.code == ERR_SUCCESS);
    assert_output(out, expected);
    assert(fclose(out) == 0);
    out = tmpfile();
    assert(out != NULL);
    assert(cli_fprint_disassembly(out, &ldr, 0, 6, NULL) == SUCCESS);
    assert_output(out, expected);
    assert(fclose(out) == 0);
}

/**
 * Align raw words and assembly across address and offset widths and long names.
 */
static void test_symbol_columns(void) {
    uint8_t bytes[8 * 4];
    for (size_t i = 0; i < sizeof(bytes); i += 4) {
        bytes[i] = 0xc0;
        bytes[i + 1] = 0x03;
        bytes[i + 2] = 0x5f;
        bytes[i + 3] = 0xd6;
    }
    // An unsupported word must share the supported instructions' assembly column.
    bytes[12] = 0x01;
    bytes[13] = 0x00;
    bytes[14] = 0x00;
    bytes[15] = 0xd4;
    char long_name[200];
    memset(long_name, 'x', sizeof(long_name) - 1);
    long_name[sizeof(long_name) - 1] = '\0';
    segment_t segment = {.vaddr = 0xff0, .memsz = sizeof(bytes), .data = bytes};
    Elf64_Shdr sections[2] = {{0}, {.sh_flags = SHF_ALLOC}};
    loader_symbol_t symbols[] = {
        {.name = "main", .elf = {.st_shndx = 1, .st_value = 0xff0,
            .st_size = 24, .st_info = STT_FUNC}},
        {.name = long_name, .elf = {.st_shndx = 1, .st_value = 0x1008,
            .st_size = 4, .st_info = STT_OBJECT}}
    };
    loader_t ldr = {.ehdr = {.e_type = ET_EXEC}, .segments = &segment,
        .segment_count = 1, .shdrs = sections, .shdr_count = 2,
        .symbols = symbols, .symbol_count = 2};
    FILE *out = tmpfile();
    assert(out != NULL);
    assert(cli_fprint_disassembly(out, &ldr, 0xff0, 8, NULL) == SUCCESS);
    rewind(out);
    size_t raw_column = 0;
    char row[512];
    for (size_t i = 0; i < 8; i++) {
        assert(fgets(row, sizeof(row), out) != NULL);
        const char *raw = strstr(row, i == 3 ? "d4000001  .inst" : "d65f03c0  ret");
        assert(raw != NULL && strchr(row, '\n') != NULL);
        if (i == 0)
            raw_column = (size_t)(raw - row);
        assert((size_t)(raw - row) == raw_column);
        if (i == 0)
            assert(strstr(row, "0xff0 <main>:") == row);
        if (i == 3)
            assert(strstr(row, "<main+0xc>:") != NULL);
        if (i == 4)
            assert(strstr(row, "0x1000 <main+0x10>:") == row);
        if (i == 6)
            assert(strstr(row, long_name) != NULL); // Full name, never truncated.
        if (i == 7)
            assert(strchr(row, '<') == NULL);
    }
    assert(fgets(row, sizeof(row), out) == NULL && !ferror(out));
    assert(fclose(out) == 0);

    // Escaped labels can become wider than an originally longer safe name.
    // Both the prepass and renderer must use the displayed byte width.
    char control_name[80];
    memset(control_name, '\033', sizeof(control_name) - 1);
    control_name[sizeof(control_name) - 1] = '\0';
    symbols[0].name = control_name;
    out = tmpfile();
    assert(out != NULL);
    assert(cli_fprint_disassembly(out, &ldr, 0xff0, 8, NULL) == SUCCESS);
    rewind(out);
    for (size_t i = 0; i < 8; i++) {
        assert(fgets(row, sizeof(row), out) != NULL);
        const char *raw = strstr(row, i == 3 ? "d4000001  .inst" : "d65f03c0  ret");
        assert(raw != NULL && strchr(row, '\033') == NULL);
        if (i == 0)
            raw_column = (size_t)(raw - row);
        assert((size_t)(raw - row) == raw_column);
    }
    assert(strcmp(symbols[0].name, control_name) == 0);
    assert(fclose(out) == 0);
}

/**
 * Permit adjacent complete words, but stop at gaps and incomplete instructions.
 */
static void test_segment_boundaries(void) {
    uint8_t ret[] = {0xc0, 0x03, 0x5f, 0xd6};
    segment_t segments[] = {
        {.vaddr = 0x2000, .memsz = 4, .data = ret},
        {.vaddr = 0x2004, .memsz = 4, .data = ret}
    };
    loader_t ldr = {.segments = segments, .segment_count = 2};
    FILE *out = tmpfile();
    err_t err;

    assert(out != NULL);
    assert(cli_fprint_disassembly(out, &ldr, 0x2000, 2, NULL) == SUCCESS);
    assert_output(out, "0x2000: d65f03c0  ret\n"
                       "0x2004: d65f03c0  ret\n");
    assert(fclose(out) == 0);
    for (unsigned int failure = 0; failure < 2; failure++) {
        segments[1].vaddr = failure == 0 ? 0x2008 : 0x2004;
        segments[1].memsz = failure == 0 ? 4 : 3;
        out = tmpfile();
        assert(out != NULL);
        err_clear(&err);
        assert(cli_fprint_disassembly(out, &ldr, 0x2000, 2, &err) == FAILURE);
        assert(err.code == ERR_BAD_INPUT);
        assert(strstr(err.msg, "fetching instruction at 0x0000000000002004") != NULL);
        assert_output(out, "0x2000: d65f03c0  ret\n");
        assert(fclose(out) == 0);
    }
    segments[0].memsz = 2;
    segments[1].vaddr = 0x2002;
    segments[1].memsz = 2;
    out = tmpfile();
    assert(out != NULL);
    assert(cli_fprint_disassembly(out, &ldr, 0x2000, 1, NULL) == FAILURE);
    assert_output(out, "");
    assert(fclose(out) == 0);
}

/**
 * Reject bad arguments and overflow before output, and report stream errors.
 */
static void test_invalid_arguments(void) {
    loader_t ldr = {0};
    err_t err;
    FILE *out = tmpfile();

    assert(out != NULL);
    for (unsigned int i = 0; i < 6; i++) {
        FILE *stream = i == 0 ? NULL : out;
        loader_t *image = i == 1 ? NULL : &ldr;
        size_t count = i == 2 ? 0 : i == 3 ? CLI_DISASSEMBLE_MAX_COUNT + 1 : 2;
        uint64_t address = i == 4 ? 0x2001 : i == 5 ? UINT64_MAX - 3 : 0x2000;
        err_clear(&err);
        assert(cli_fprint_disassembly(stream, image, address, count, &err) == FAILURE);
        assert(err.code == ERR_BAD_INPUT && ftell(out) == 0);
    }
    assert(fclose(out) == 0);

    uint8_t ret[] = {0xc0, 0x03, 0x5f, 0xd6};
    segment_t segment = {.vaddr = 0x2000, .memsz = 4, .data = ret};
    ldr.segments = &segment;
    ldr.segment_count = 1;
    /* A read-only stream produces an output error without filesystem writes. */
    out = fopen("/dev/null", "r");
    assert(out != NULL);
    err_clear(&err);
    assert(cli_fprint_disassembly(out, &ldr, 0x2000, 1, &err) == FAILURE);
    assert(err.code == ERR_IO);
    assert(fclose(out) == 0);

    segment.vaddr = UINT64_MAX - 3;
    out = tmpfile();
    assert(out != NULL);
    assert(cli_fprint_disassembly(out, &ldr, UINT64_MAX - 3, 1, NULL) == SUCCESS);
    assert_output(out, "0xfffffffffffffffc: d65f03c0  ret\n");
    assert(fclose(out) == 0);
}

/**
 * Accept the maximum count and print exactly that many consecutive rows.
 */
static void test_maximum_count(void) {
    uint8_t bytes[CLI_DISASSEMBLE_MAX_COUNT * 4];
    segment_t segment = {.vaddr = 0x2000, .memsz = sizeof(bytes), .data = bytes};
    loader_t ldr = {.segments = &segment, .segment_count = 1};
    FILE *out = tmpfile();
    char row[128];
    size_t rows = 0;

    for (size_t i = 0; i < sizeof(bytes); i += 4) {
        bytes[i] = 0xc0;
        bytes[i + 1] = 0x03;
        bytes[i + 2] = 0x5f;
        bytes[i + 3] = 0xd6;
    }
    assert(out != NULL);
    assert(cli_fprint_disassembly(out, &ldr, 0x2000, CLI_DISASSEMBLE_MAX_COUNT, NULL) == SUCCESS);
    rewind(out);
    while (fgets(row, sizeof(row), out) != NULL)
        rows++;
    assert(rows == CLI_DISASSEMBLE_MAX_COUNT);
    assert(fclose(out) == 0);
}

typedef struct {
    char text[512];
    size_t length;
    bool raised;
} interrupt_output_t;

/**
 * Capture output and deliver a real SIGINT as the first complete row is printed.
 *
 * @param cookie Caller-owned capture state, unchanged outside this callback.
 * @param bytes Borrowed output bytes supplied by stdio.
 * @param length Byte count to append, bounded by the test's single-row output.
 * @return The consumed byte count; assertion failures terminate this test.
 */
static ssize_t interrupt_after_row(void *cookie, const char *bytes, size_t length) {
    interrupt_output_t *capture = cookie;
    assert(capture->length + length < sizeof(capture->text));
    memcpy(capture->text + capture->length, bytes, length);
    capture->length += length;
    capture->text[capture->length] = '\0';
    if (!capture->raised && memchr(bytes, '\n', length) != NULL) {
        capture->raised = true;
        assert(raise(SIGINT) == 0);
    }
    return (ssize_t)length;
}

/**
 * Cancel before output and between rows, then recover without changing the image.
 */
static void test_interruption(void) {
    uint8_t bytes[] = {0xc0, 0x03, 0x5f, 0xd6, 0xc0, 0x03, 0x5f, 0xd6};
    segment_t segment = {.vaddr = 0x2000, .memsz = sizeof(bytes), .data = bytes};
    loader_t ldr = {.segments = &segment, .segment_count = 1};
    err_t err;
    struct sigaction before, after;
    assert(sigaction(SIGINT, NULL, &before) == 0);
    assert(cli_interrupt_init(&err) == SUCCESS);
    assert(cli_interrupt_init(&err) == FAILURE && err.code == ERR_INTERNAL);
    assert(!cli_interrupt_requested());
    assert(raise(SIGINT) == 0);
    assert(cli_interrupt_requested());
    FILE *out = tmpfile();
    assert(out != NULL);
    assert(cli_fprint_disassembly(out, &ldr, 0x2000, 2, &err) == FAILURE);
    assert(err.code == ERR_INTERRUPTED);
    assert_output(out, "");
    assert(fclose(out) == 0);
    cli_interrupt_clear();

    interrupt_output_t capture = {0};
    cookie_io_functions_t functions = {.write = interrupt_after_row};
    out = fopencookie(&capture, "w", functions);
    assert(out != NULL && setvbuf(out, NULL, _IONBF, 0) == 0);
    assert(cli_fprint_disassembly(out, &ldr, 0x2000, 2, &err) == FAILURE);
    assert(err.code == ERR_INTERRUPTED && cli_interrupt_requested());
    assert(strcmp(capture.text, "0x2000: d65f03c0  ret\n") == 0);
    assert(fclose(out) == 0);
    cli_interrupt_clear();
    out = tmpfile();
    assert(out != NULL);
    assert(cli_fprint_disassembly(out, &ldr, 0x2000, 2, &err) == SUCCESS);
    assert_output(out, "0x2000: d65f03c0  ret\n"
                       "0x2004: d65f03c0  ret\n");
    assert(fclose(out) == 0);
    assert(cli_interrupt_shutdown(&err) == SUCCESS);
    assert(cli_interrupt_shutdown(&err) == SUCCESS);
    assert(sigaction(SIGINT, NULL, &after) == 0);
    assert(before.sa_handler == after.sa_handler);
}

/**
 * Run the linear inspection contract and its failure boundaries.
 *
 * @return Zero when all assertions pass.
 */
int main(void) {
    test_rows_and_annotations();
    test_symbol_columns();
    test_segment_boundaries();
    test_invalid_arguments();
    test_maximum_count();
    test_interruption();
    puts("CLI disassembly tests: PASSED");
    return 0;
}

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "loader/internal/loader_internal.h"

/** Check independent literal numeric expectations at unaligned ELF addresses. */
static void test_numeric_values(void) {
    uint8_t bytes[] = {
        0xa5, 0x78, 0x56, 0x34, 0x92, 0xef, 0xcd, 0xab, 0x80,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff
    };
    segment_t segment = {.vaddr = 0x4000, .memsz = sizeof(bytes), .data = bytes};
    loader_t ldr = {.segments = &segment, .segment_count = 1};
    uint8_t byte;
    uint16_t half;
    uint32_t word;
    uint64_t wide;
    uint8_t raw[8];
    const uint8_t expected[] = {0x78, 0x56, 0x34, 0x92, 0xef, 0xcd, 0xab, 0x80};

    // Expected integers are literals, not memcpy results or values constructed
    // with the same shift recipe as the implementation. PF_R/PF_X are both zero.
    assert(loader_read(&ldr, 0x4001, raw, sizeof(raw), NULL) == SUCCESS);
    assert(memcmp(raw, expected, sizeof(raw)) == 0);
    assert(loader_read_u8(&ldr, 0x4001, &byte, NULL) == SUCCESS && byte == 0x78);
    assert(loader_read_u16(&ldr, 0x4001, &half, NULL) == SUCCESS && half == 0x5678);
    assert(loader_read_u32(&ldr, 0x4001, &word, NULL) == SUCCESS);
    assert(word == UINT32_C(0x92345678));
    assert(loader_read_u64(&ldr, 0x4001, &wide, NULL) == SUCCESS);
    assert(wide == UINT64_C(0x80abcdef92345678));
    assert(loader_read_u8(&ldr, 0x4009, &byte, NULL) == SUCCESS && byte == UINT8_MAX);
    assert(loader_read_u16(&ldr, 0x4009, &half, NULL) == SUCCESS && half == UINT16_MAX);
    assert(loader_read_u32(&ldr, 0x4009, &word, NULL) == SUCCESS && word == UINT32_MAX);
    assert(loader_read_u64(&ldr, 0x4009, &wide, NULL) == SUCCESS && wide == UINT64_MAX);

    word = 0xdeadbeef;
    assert(loader_fetch_instruction(&ldr, 0x4001, &word, NULL) == FAILURE);
    assert(word == UINT32_C(0xdeadbeef));
}

/**
 * Require all numeric helpers to reject an unavailable address transactionally.
 *
 * @param ldr Borrowed synthetic image or NULL for a missing-loader control.
 * @param address Unavailable ELF byte address.
 */
static void assert_numeric_failure(loader_t *ldr, uint64_t address) {
    uint8_t byte = 0xa5;
    uint16_t half = 0xa5a5;
    uint32_t word = 0xa5a5a5a5;
    uint64_t wide = UINT64_C(0xa5a5a5a5a5a5a5a5);
    err_t err;

    err_clear(&err);
    assert(loader_read_u8(ldr, address, &byte, &err) == FAILURE);
    assert(err.code == ERR_BAD_INPUT && byte == 0xa5);
    err_clear(&err);
    assert(loader_read_u16(ldr, address, &half, &err) == FAILURE);
    assert(err.code == ERR_BAD_INPUT && half == 0xa5a5);
    err_clear(&err);
    assert(loader_read_u32(ldr, address, &word, &err) == FAILURE);
    assert(err.code == ERR_BAD_INPUT && word == UINT32_C(0xa5a5a5a5));
    err_clear(&err);
    assert(loader_read_u64(ldr, address, &wide, &err) == FAILURE);
    assert(err.code == ERR_BAD_INPUT && wide == UINT64_C(0xa5a5a5a5a5a5a5a5));
}

/** Keep raw/numeric ranges within one segment and preserve all failed outputs. */
static void test_read_boundaries(void) {
    uint8_t bytes[16] = {0};
    segment_t segments[] = {
        {.vaddr = 0x1000, .memsz = 8, .data = bytes},
        {.vaddr = 0x1008, .memsz = 8, .data = bytes + 8}
    };
    loader_t ldr = {.segments = segments, .segment_count = 2};
    uint8_t output[8];
    uint8_t expected[8];
    memset(output, 0xa5, sizeof(output));
    memset(expected, 0xa5, sizeof(expected));
    uint16_t half = 0xa5a5;
    uint32_t word = 0xa5a5a5a5;
    uint64_t wide = UINT64_C(0xa5a5a5a5a5a5a5a5);

    assert(loader_read(&ldr, 0x1007, output, 2, NULL) == FAILURE);
    assert(loader_read(&ldr, 0x1000, output, SIZE_MAX, NULL) == FAILURE);
    assert(loader_read(&ldr, 0x1010, output, 1, NULL) == FAILURE);
    assert(loader_read(NULL, 0x1000, output, 1, NULL) == FAILURE);
    assert(memcmp(output, expected, sizeof(output)) == 0);
    assert(loader_read_u16(&ldr, 0x1007, &half, NULL) == FAILURE && half == 0xa5a5);
    assert(loader_read_u32(&ldr, 0x1006, &word, NULL) == FAILURE);
    assert(word == UINT32_C(0xa5a5a5a5));
    assert(loader_read_u64(&ldr, 0x1001, &wide, NULL) == FAILURE);
    assert(wide == UINT64_C(0xa5a5a5a5a5a5a5a5));
    assert_numeric_failure(&ldr, 0x1010);
    assert_numeric_failure(NULL, 0x1000);
    assert(loader_read_u8(&ldr, 0x1000, NULL, NULL) == FAILURE);
    assert(loader_read_u16(&ldr, 0x1000, NULL, NULL) == FAILURE);
    assert(loader_read_u32(&ldr, 0x1000, NULL, NULL) == FAILURE);
    assert(loader_read_u64(&ldr, 0x1000, NULL, NULL) == FAILURE);
    assert(loader_read(&ldr, 0x1000, NULL, 1, NULL) == FAILURE);

    // Zero length retains the mapped-start rule, without evaluating NULL + 0
    // or passing NULL to memcpy. A missing backing allocation is not accessed.
    assert(loader_read(&ldr, 0x1000, NULL, 0, NULL) == SUCCESS);
    assert(loader_read(&ldr, 0x1007, output, 0, NULL) == SUCCESS);
    assert(loader_read(&ldr, 0x1010, NULL, 0, NULL) == FAILURE);
    assert(loader_read(NULL, 0x1000, NULL, 0, NULL) == FAILURE);
    segments[0].data = NULL;
    assert(loader_read(&ldr, 0x1000, NULL, 0, NULL) == SUCCESS);
    assert(loader_read(&ldr, 0x1000, output, 1, NULL) == FAILURE);
    assert(memcmp(output, expected, sizeof(output)) == 0);
}

/** Exercise last-byte arithmetic without allocating an enormous mapping. */
static void test_high_addresses(void) {
    uint8_t bytes[16] = {0x78, 0x56, 0x34, 0x92, 0xef, 0xcd, 0xab, 0x80};
    segment_t segment = {.vaddr = UINT64_MAX - 7, .memsz = 8, .data = bytes};
    loader_t ldr = {.segments = &segment, .segment_count = 1};
    uint8_t byte;
    uint64_t wide;
    uint16_t half = 0xa5a5;
    uint32_t word = 0xa5a5a5a5;

    // These are borrowed synthetic mappings, not overflowing ELF files accepted
    // by loader_load_elf(). No owning unload is performed on stack storage.
    assert(loader_read_u64(&ldr, UINT64_MAX - 7, &wide, NULL) == SUCCESS);
    assert(wide == UINT64_C(0x80abcdef92345678));
    assert(loader_read_u8(&ldr, UINT64_MAX, &byte, NULL) == SUCCESS && byte == 0x80);
    assert(loader_read(&ldr, UINT64_MAX, NULL, 0, NULL) == SUCCESS);
    assert(loader_read_u16(&ldr, UINT64_MAX, &half, NULL) == FAILURE && half == 0xa5a5);
    segment.memsz = sizeof(bytes);
    assert(loader_read_u32(&ldr, UINT64_MAX - 1, &word, NULL) == FAILURE);
    assert(word == UINT32_C(0xa5a5a5a5));
    assert_numeric_failure(&ldr, 0);

#if SIZE_MAX < UINT64_MAX
    // On a narrow host, rejection must precede truncation and pointer arithmetic.
    segment.vaddr = 0;
    segment.memsz = (uint64_t)SIZE_MAX + 2;
    assert_numeric_failure(&ldr, (uint64_t)SIZE_MAX + 1);
#endif
}

/** Check file-offset limits before I/O, and distinguish partial EOF from rollback. */
static void test_exact_file_reads(void) {
    const uint8_t bytes[] = {0x78, 0x56, 0x34, 0x92};
    uint8_t output[5] = {0xa5, 0xa5, 0xa5, 0xa5, 0xa5};
    FILE *file = tmpfile();
    assert(file != NULL);
    assert(fwrite(bytes, 1, sizeof(bytes), file) == sizeof(bytes));
    assert(fflush(file) == 0);
    int fd = fileno(file);
    err_t err;

    assert(loader_read_exact(fd, output, 2, 1, NULL) == SUCCESS);
    assert(output[0] == 0x56 && output[1] == 0x34);
    memset(output, 0xa5, sizeof(output));
    assert(loader_read_exact(-1, NULL, 0, INT64_MAX, NULL) == SUCCESS);
    err_clear(&err);
    assert(loader_read_exact(fd, output, 1, INT64_MAX, &err) == FAILURE);
    assert(err.code == ERR_IO && output[0] == 0xa5);
    assert(loader_read_exact(fd, output, SIZE_MAX, INT64_MAX - 1, NULL) == FAILURE);
    assert(loader_read_exact(fd, NULL, 0, -1, NULL) == FAILURE);
    assert(loader_read_exact(fd, NULL, 1, 0, NULL) == FAILURE);
    for (size_t i = 0; i < sizeof(output); i++)
        assert(output[i] == 0xa5);

    err_clear(&err);
    assert(loader_read_exact(fd, output, sizeof(output), 0, &err) == FAILURE);
    assert(err.code == ERR_IO);
    assert(memcmp(output, bytes, sizeof(bytes)) == 0 && output[4] == 0xa5);
    assert(fclose(file) == 0);
}

/** Verify generated ELF range controls and failed-load preservation. */
static void test_loaded_bytes_and_ranges(void) {
    loader_t ldr = {0};
    assert(loader_load_elf(&ldr, "../../data/valid/reads_bytes.elf", NULL) == SUCCESS);
    uint64_t wide;
    uint16_t half;
    assert(loader_read_u64(&ldr, 0x1000, &wide, NULL) == SUCCESS);
    assert(wide == UINT64_C(0x80abcdef92345678));
    assert(loader_read_u16(&ldr, 0x1001, &half, NULL) == SUCCESS && half == 0x3456);
    assert(loader_read_u64(&ldr, 0x1010, &wide, NULL) == SUCCESS && wide == 0);

    const char *invalid[] = {
        "phoff_high", "phoff_max", "phoff_end",
        "payload_high", "payload_end", "virtual_end"
    };
    segment_t *saved = ldr.segments;
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
        char path[128];
        snprintf(path, sizeof(path), "../../data/invalid/reads_%s.elf", invalid[i]);
        err_t err;
        err_clear(&err);
        assert(loader_load_elf(&ldr, path, &err) == FAILURE);
        assert(err.code == ERR_BAD_PHDR && ldr.segments == saved);
        assert(loader_read_u64(&ldr, 0x1000, &wide, NULL) == SUCCESS);
        assert(wide == UINT64_C(0x80abcdef92345678));
    }
    loader_unload_elf(&ldr);
}

/**
 * Run raw-byte, numeric, and file-range contract checks.
 *
 * @return Zero when all assertions pass.
 */
int main(void) {
    test_numeric_values();
    test_read_boundaries();
    test_high_addresses();
    test_exact_file_reads();
    test_loaded_bytes_and_ranges();
    puts("Loader raw/numeric read portability: PASSED");
    return 0;
}

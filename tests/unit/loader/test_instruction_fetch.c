#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "loader/loader.h"

/**
 * Check little-endian assembly, alignment, inspection permissions, and rollback.
 */
static void test_fetch_contract(void) {
    uint8_t bytes[] = {0x20, 0xa8, 0x00, 0x91, 0xc0, 0x03, 0x5f, 0xd6};
    segment_t segment = {.vaddr = 0x1000, .memsz = sizeof(bytes), .data = bytes};
    loader_t ldr = {.segments = &segment, .segment_count = 1};
    uint32_t word;
    err_t err;

    /* No PF_X or PF_R flag is needed for mapped-byte inspection. */
    err_clear(&err);
    assert(loader_fetch_instruction(&ldr, 0x1000, &word, &err) == SUCCESS);
    assert(err.code == ERR_SUCCESS && word == UINT32_C(0x9100a820));
    assert(loader_fetch_instruction(&ldr, 0x1004, &word, NULL) == SUCCESS);
    assert(word == UINT32_C(0xd65f03c0));

    /* The shared fetch contract works without any ELF header or permissions. */
    ldr.format = LOADER_IMAGE_RAW;
    assert(loader_fetch_instruction(&ldr, 0x1000, &word, NULL) == SUCCESS);
    assert(word == UINT32_C(0x9100a820));

    const uint64_t bad_addresses[] = {0x1001, 0x1002, 0x1003, 0xffc, 0x1008};
    for (size_t i = 0; i < sizeof(bad_addresses) / sizeof(bad_addresses[0]); i++) {
        word = 0xdeadbeef;
        err_clear(&err);
        assert(loader_fetch_instruction(&ldr, bad_addresses[i], &word, &err) == FAILURE);
        assert(err.code == ERR_BAD_INPUT && word == UINT32_C(0xdeadbeef));
        assert(loader_fetch_instruction(&ldr, bad_addresses[i], &word, NULL) == FAILURE);
        assert(word == UINT32_C(0xdeadbeef));
    }
    err_clear(&err);
    assert(loader_fetch_instruction(NULL, 0x1000, &word, &err) == FAILURE);
    assert(err.code == ERR_BAD_INPUT && word == UINT32_C(0xdeadbeef));
    err_clear(&err);
    assert(loader_fetch_instruction(&ldr, 0x1000, NULL, &err) == FAILURE);
    assert(err.code == ERR_BAD_INPUT);
    /* General byte reads retain their ability to start at unaligned addresses. */
    uint8_t byte;
    assert(loader_read(&ldr, 0x1001, &byte, 1, NULL) == SUCCESS && byte == 0xa8);
}

/**
 * Keep instruction reads inside one segment and handle the highest word safely.
 */
static void test_fetch_boundaries(void) {
    uint8_t bytes[] = {0xc0, 0x03, 0x5f, 0xd6, 0, 0};
    segment_t segments[] = {
        {.vaddr = 0x2000, .memsz = 2, .data = bytes},
        {.vaddr = 0x2002, .memsz = 2, .data = bytes + 2}
    };
    loader_t ldr = {.segments = segments, .segment_count = 2};
    uint32_t word = 0xdeadbeef;
    err_t err;

    err_clear(&err);
    assert(loader_fetch_instruction(&ldr, 0x2000, &word, &err) == FAILURE);
    assert(err.code == ERR_BAD_INPUT && word == UINT32_C(0xdeadbeef));
    segments[0].memsz = 6;
    ldr.segment_count = 1;
    assert(loader_fetch_instruction(&ldr, 0x2000, &word, NULL) == SUCCESS);
    assert(word == UINT32_C(0xd65f03c0));
    assert(loader_fetch_instruction(&ldr, 0x2004, &word, NULL) == FAILURE);
    assert(word == UINT32_C(0xd65f03c0));

    /* Synthetic in-memory mappings also exercise a word ending at UINT64_MAX.
     * No ELF fixture claims a wrapping PT_LOAD range accepted by the loader. */
    segments[0].vaddr = UINT64_MAX - 3;
    segments[0].memsz = 4;
    assert(loader_fetch_instruction(&ldr, UINT64_MAX - 3, &word, NULL) == SUCCESS);
    assert(word == UINT32_C(0xd65f03c0));
    segments[0].memsz = 3;
    word = 0xdeadbeef;
    assert(loader_fetch_instruction(&ldr, UINT64_MAX - 3, &word, NULL) == FAILURE);
    assert(word == UINT32_C(0xdeadbeef));
}

/**
 * Run instruction-fetch byte-order and boundary checks.
 *
 * @return Zero when every assertion passes.
 */
int main(void) {
    test_fetch_contract();
    test_fetch_boundaries();
    puts("Loader instruction fetch: PASSED");
    return 0;
}

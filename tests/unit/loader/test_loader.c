#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include <unistd.h>
#include "loader/loader.h"
#include "base/error.h"

#define DATA_VALID "../../data/valid/"
#define DATA_INVALID "../../data/invalid/"

/**
 * Verify successful loads, failure rollback, replacement, and unloading.
 *
 * @param ldr Loader used for the test.
 * @param err Error object used for loader failures.
 */
static void test_load_lifecycle(loader_t *ldr, err_t *err) {
    char filename[256] = {0};
    segment_t *loaded_segments;
    size_t loaded_segment_count;

    printf("==========\n");
    printf("running test: %s\n", __func__);

    printf("  1. loading a valid ELF\n");
    strcat(filename, DATA_VALID);
    strcat(filename, "sample1.elf");
    assert(loader_load_elf(ldr, filename, err) == SUCCESS);
    assert(ldr->segment_count > 0);
    loaded_segments = ldr->segments;
    loaded_segment_count = ldr->segment_count;
    err_clear(err);

    printf("  2. preserving the loaded ELF when a replacement fails\n");
    filename[0] = '\0';
    strcat(filename, DATA_INVALID);
    strcat(filename, "bad_magic.elf");
    assert(loader_load_elf(ldr, filename, err) == FAILURE);
    assert(err->code == ERR_UNSUPP);
    assert(ldr->segments == loaded_segments);
    assert(ldr->segment_count == loaded_segment_count);
    err_clear(err);

    printf("  3. replacing the loaded ELF after a successful reload\n");
    filename[0] = '\0';
    strcat(filename, DATA_VALID);
    strcat(filename, "sample1.elf");
    assert(loader_load_elf(ldr, filename, err) == SUCCESS);
    assert(ldr->segments != loaded_segments);

    printf("  4. clearing loader state and allowing repeated unloads\n");
    loader_unload_elf(ldr);
    assert(ldr->phdrs == NULL);
    assert(ldr->phdr_count == 0);
    assert(ldr->segments == NULL);
    assert(ldr->segment_count == 0);

    loader_unload_elf(ldr);

    printf("\nFinished Test: %s\nResult: PASSED\n", __func__);
    printf("==========\n");
}

/**
 * Verify mapped reads, zero-filled data, and range validation.
 */
static void test_loader_read(void) {
    uint8_t data[8] = {0x78, 0x56, 0x34, 0x12, 0, 0, 0, 0};
    segment_t segment = {
        .vaddr = 0x1000,
        .memsz = sizeof(data),
        .filesz = 4,
        .data = data
    };
    loader_t ldr = {
        .segments = &segment,
        .segment_count = 1
    };
    uint8_t bytes[4] = {0};
    uint32_t word = 0;
    err_t err;

    printf("==========\n");
    printf("running test: %s\n", __func__);

    err_clear(&err);

    printf("  1. reading bytes from a mapped address\n");
    assert(loader_read(&ldr, 0x1000, bytes, sizeof(bytes), &err) == SUCCESS);
    assert(memcmp(bytes, data, sizeof(bytes)) == 0);

    printf("  2. reading a fixed-width 32-bit value\n");
    assert(loader_read_u32(&ldr, 0x1000, &word, &err) == SUCCESS);
    assert(word == UINT32_C(0x12345678));

    printf("  3. reading zero-filled bytes beyond the file-backed data\n");
    assert(loader_read(&ldr, 0x1004, bytes, sizeof(bytes), &err) == SUCCESS);
    assert(bytes[0] == 0 && bytes[1] == 0 &&
           bytes[2] == 0 && bytes[3] == 0);

    printf("  4. rejecting a read that crosses the segment boundary\n");
    assert(loader_read(&ldr, 0x1007, bytes, 2, &err) == FAILURE);
    assert(err.code == ERR_BAD_INPUT);
    err_clear(&err);

    printf("  5. rejecting an unmapped virtual address\n");
    assert(loader_read(&ldr, 0x2000, bytes, 1, &err) == FAILURE);
    assert(err.code == ERR_BAD_INPUT);
    err_clear(&err);

    printf("  6. rejecting a size that would overflow the read range\n");
    assert(loader_read(&ldr, 0x1000, bytes, SIZE_MAX, &err) == FAILURE);
    assert(err.code == ERR_BAD_INPUT);
    err_clear(&err);

    printf("  7. rejecting missing loader and buffer arguments\n");
    assert(loader_read(NULL, 0x1000, bytes, 1, &err) == FAILURE);
    assert(loader_read(&ldr, 0x1000, NULL, 1, &err) == FAILURE);

    printf("\nFinished Test: %s\nResult: PASSED\n", __func__);
    printf("==========\n");
}


/**
 * Run the ELF-header unit tests.
 *
 * @return Zero when all assertions pass.
 */
int main(void) {

    char cwd[512];
    if (getcwd(cwd, sizeof(cwd)) != NULL) {
        printf("%s\n", cwd);
    }

    err_t err;
    err_clear(&err);

    loader_t ldr = {0};

    
    test_load_lifecycle(&ldr, &err);
    test_loader_read();


    return 0;

}

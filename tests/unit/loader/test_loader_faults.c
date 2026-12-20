/* GNU ld wrappers exercise real production rollback without runtime test hooks.
 * The fixed allocation/descriptor ledger also detects cleanup omissions when
 * LeakSanitizer cannot run under the test environment's tracer. */
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "loader/loader.h"

extern void *__real_malloc(size_t size);
extern void *__real_calloc(size_t count, size_t size);
extern char *__real_strdup(const char *text);
extern void __real_free(void *pointer);
extern int __real_open64(const char *path, int flags, ...);
extern int __real_close(int fd);
extern int __real_fstat64(int fd, struct stat *status);
extern ssize_t __real_pread64(int fd, void *buffer, size_t size, off_t offset);

typedef enum {
    FAULT_NONE, FAULT_ALLOC, FAULT_OPEN, FAULT_STAT, FAULT_READ,
    FAULT_EOF, FAULT_CLOSE, FAULT_EINTR, FAULT_SHORT
} fault_mode_t;

static fault_mode_t mode;
static size_t fail_at;
static size_t allocation_calls;
static size_t read_calls;
static bool injected;
static void *live_allocations[256];
static size_t live_count;
static int source_fd = -1;

/**
 * Arm a single fault and clear call counters without altering the live ledger.
 * @param selected Failure/retry control, or FAULT_NONE for ordinary loading.
 * @param index One-based allocation/read position for indexed failures.
 */
static void reset_fault(fault_mode_t selected, size_t index) {
    mode = selected;
    fail_at = index;
    allocation_calls = 0;
    read_calls = 0;
    injected = false;
}

/** @return True at the selected allocation, recording a real ENOMEM condition. */
static bool fail_allocation(void) {
    allocation_calls++;
    if (mode == FAULT_ALLOC && allocation_calls == fail_at) {
        injected = true;
        errno = ENOMEM;
        return true;
    }
    return false;
}

/**
 * Record a successful production allocation without allocating ledger storage.
 * @param pointer Newly allocated block, or NULL after an actual allocator error.
 * @return The original pointer for the wrapper's return value.
 */
static void *remember(void *pointer) {
    if (pointer != NULL) {
        assert(live_count < sizeof(live_allocations) / sizeof(live_allocations[0]));
        live_allocations[live_count++] = pointer;
    }
    return pointer;
}

/**
 * Inject malloc failures and track successful blocks.
 * @param size Requested bytes.
 * @return A tracked block or NULL with ENOMEM at the selected call.
 */
void *__wrap_malloc(size_t size) {
    return fail_allocation() ? NULL : remember(__real_malloc(size));
}

/**
 * Inject calloc failures and track successful blocks.
 * @param count Requested element count.
 * @param size Element size in bytes.
 * @return A tracked zeroed block or NULL at the selected call.
 */
void *__wrap_calloc(size_t count, size_t size) {
    return fail_allocation() ? NULL : remember(__real_calloc(count, size));
}

/**
 * Include the late source-filename allocation in the failure sweep.
 * @param text Borrowed filename to copy.
 * @return A tracked string or NULL at the selected call.
 */
char *__wrap_strdup(const char *text) {
    return fail_allocation() ? NULL : remember(__real_strdup(text));
}

/**
 * Remove exactly one tracked allocation before actually freeing it.
 * @param pointer Owned production block, or NULL for unvisited partial state.
 */
void __wrap_free(void *pointer) {
    if (pointer != NULL) {
        size_t index = 0;
        while (index < live_count && live_allocations[index] != pointer)
            index++;
        assert(index < live_count); // Unknown/double frees must fail immediately.
        live_allocations[index] = live_allocations[--live_count];
    }
    __real_free(pointer);
}

/**
 * Track the loader's read-only source descriptor, optionally failing its open.
 * @param path Source path passed by production.
 * @param flags Read-only/nonblocking/close-on-exec flags; no mode is consumed.
 * @return An actual descriptor, or -1 with EACCES for the open failure control.
 */
int __wrap_open64(const char *path, int flags, ...) {
    if (mode == FAULT_OPEN) {
        injected = true;
        errno = EACCES;
        return -1;
    }
    assert(source_fd == -1);
    source_fd = __real_open64(path, flags);
    return source_fd;
}

/**
 * Close the real descriptor even when simulating a Linux close error.
 * @param fd Tracked source descriptor.
 * @return Zero normally, or -1/EIO after releasing it for FAULT_CLOSE.
 */
int __wrap_close(int fd) {
    assert(fd == source_fd && fd >= 0);
    int result = __real_close(fd);
    assert(result == 0);
    source_fd = -1;
    if (mode == FAULT_CLOSE) {
        injected = true;
        errno = EIO;
        return -1;
    }
    return result;
}

/**
 * Inject failure while retrieving source bounds.
 * @param fd Borrowed source descriptor.
 * @param status Caller-owned native stat output.
 * @return The real fstat result or -1/EIO for FAULT_STAT.
 */
int __wrap_fstat64(int fd, struct stat *status) {
    if (mode == FAULT_STAT) {
        injected = true;
        errno = EIO;
        return -1;
    }
    return __real_fstat64(fd, status);
}

/**
 * Exercise read errors/EOF at every stage, plus EINTR and successful short reads.
 * @param fd Borrowed source descriptor.
 * @param buffer Caller-owned output, filled only by actual reads.
 * @param size Requested byte count, capped to three in FAULT_SHORT mode.
 * @param offset Signed file byte offset.
 * @return Actual bytes read, zero for injected EOF, or -1 for an injected error.
 */
ssize_t __wrap_pread64(int fd, void *buffer, size_t size, off_t offset) {
    read_calls++;
    if ((mode == FAULT_READ || mode == FAULT_EOF) && read_calls == fail_at) {
        injected = true;
        if (mode == FAULT_EOF)
            return 0;
        errno = EIO;
        return -1;
    }
    if (mode == FAULT_EINTR && !injected) {
        injected = true;
        errno = EINTR;
        return -1;
    }
    if (mode == FAULT_SHORT && size > 3) {
        injected = true;
        size = 3;
    }
    return __real_pread64(fd, buffer, size, offset);
}

/**
 * Inject a load failure with both empty and existing images, checking resources.
 * @param selected Fault type.
 * @param index One-based failure position for indexed faults.
 * @param path Generated file to attempt loading.
 * @param expected Required project error code.
 * @param raw Load the bytes as a flat mapping if true.
 */
static void check_failure(fault_mode_t selected, size_t index,
                           const char *path, err_code_t expected, bool raw) {
    for (int existing = 0; existing <= 1; existing++) {
        loader_t ldr = {0};
        reset_fault(FAULT_NONE, 0);
        if (existing)
            assert(loader_load_elf(&ldr, "../../data/valid/symbols_both.elf", NULL) == SUCCESS);
        unsigned char saved[sizeof(ldr)];
        memcpy(saved, &ldr, sizeof(ldr));
        const loader_symbol_t *borrowed = loader_find_symbol(&ldr, "main");
        size_t baseline = live_count;
        reset_fault(selected, index);
        err_t err = {0};
        int result = raw ? loader_load_raw(&ldr, path, 0x20000, &err)
                         : loader_load_elf(&ldr, path, &err);
        assert(result == FAILURE);
        assert(injected && err.code == expected);
        if (selected == FAULT_ALLOC)
            assert(err.sys_errno == ENOMEM);
        if (selected == FAULT_READ || selected == FAULT_STAT || selected == FAULT_CLOSE)
            assert(err.sys_errno == EIO);
        assert(source_fd == -1 && live_count == baseline);
        assert(memcmp(saved, &ldr, sizeof(ldr)) == 0);
        if (borrowed != NULL) {
            assert(loader_find_symbol(&ldr, "main") == borrowed);
            assert(strcmp(borrowed->name, "main") == 0);
            uint32_t word;
            assert(loader_fetch_instruction(&ldr, 0x10000, &word, NULL) == SUCCESS);
            assert(word == UINT32_C(0xd65f03c0));
        }
        reset_fault(FAULT_NONE, 0);
        loader_unload_elf(&ldr);
        loader_unload_elf(&ldr);
        assert(live_count == 0 && source_fd == -1);
    }
}

/**
 * Exercise raw load faults and confirm candidate allocations are released.
 *
 * @param path Existing fixture whose bytes are used as opaque input.
 */
static void test_raw_faults(const char *path) {
    loader_t ldr = {0};
    reset_fault(FAULT_NONE, 0);
    assert(loader_load_raw(&ldr, path, 0x20000, NULL) == SUCCESS);
    size_t allocations = allocation_calls;
    loader_unload(&ldr);
    assert(allocations >= 3 && live_count == 0);
    for (size_t index = 1; index <= allocations; index++)
        check_failure(FAULT_ALLOC, index, path, ERR_HEAP, true);
    check_failure(FAULT_OPEN, 1, path, ERR_IO, true);
    check_failure(FAULT_STAT, 1, path, ERR_IO, true);
    check_failure(FAULT_READ, 1, path, ERR_IO, true);
    check_failure(FAULT_EOF, 1, path, ERR_IO, true);
    check_failure(FAULT_CLOSE, 1, path, ERR_IO, true);
}

/** Check candidate cleanup at every allocation in dynamic metadata recovery. */
static void test_dynamic_faults(void) {
    const char *path = "../../data/valid/dynamic_pie_sectionless.elf";
    loader_t ldr = {0};
    reset_fault(FAULT_NONE, 0);
    assert(loader_load_elf(&ldr, path, NULL) == SUCCESS);
    size_t allocations = allocation_calls;
    assert(ldr.relocation_count == 2);
    loader_unload(&ldr);
    assert(live_count == 0 && source_fd == -1);
    for (size_t index = 1; index <= allocations; index++)
        check_failure(FAULT_ALLOC, index, path, ERR_HEAP, false);
}

/** @return Zero after allocation, descriptor, retry, and late-stage rollback checks. */
int main(void) {
    const char *path = "../../data/valid/symbols_named_sections.elf";
    loader_t ldr = {0};
    reset_fault(FAULT_NONE, 0);
    assert(loader_load_elf(&ldr, path, NULL) == SUCCESS);
    size_t allocations = allocation_calls;
    size_t reads = read_calls;
    assert(allocations >= 10 && reads >= 8 && source_fd == -1);
    loader_unload_elf(&ldr);
    assert(live_count == 0);
    for (size_t index = 1; index <= allocations; index++)
        check_failure(FAULT_ALLOC, index, path, ERR_HEAP, false);
    for (size_t index = 1; index <= reads; index++) {
        check_failure(FAULT_READ, index, path, ERR_IO, false);
        check_failure(FAULT_EOF, index, path, ERR_IO, false);
    }
    check_failure(FAULT_OPEN, 1, path, ERR_IO, false);
    check_failure(FAULT_STAT, 1, path, ERR_IO, false);
    check_failure(FAULT_CLOSE, 1, path, ERR_IO, false);
    check_failure(FAULT_ALLOC, 3, "../../data/valid/loader_limit_exact.elf", ERR_HEAP, false);
    for (fault_mode_t selected = FAULT_EINTR; selected <= FAULT_SHORT; selected++) {
        reset_fault(selected, 0);
        assert(loader_load_elf(&ldr, path, NULL) == SUCCESS);
        assert(injected && read_calls > reads && source_fd == -1);
        reset_fault(FAULT_NONE, 0);
        loader_unload_elf(&ldr);
        assert(live_count == 0);
    }
    test_raw_faults(path);
    test_dynamic_faults();
    printf("Loader fault injection: PASSED (%zu ELF allocations and %zu reads, plus raw faults)\n",
           allocations, reads);
    return 0;
}

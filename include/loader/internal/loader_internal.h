/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef LOADER_INTERNAL_H
#define LOADER_INTERNAL_H

#include <limits.h>
#include <sys/types.h>
#include "loader/loader.h"

/* Native metadata reads need standard ELF64 layouts and eight-bit bytes.
 * The INT64_MAX range checks below require a signed 64-bit off_t in every
 * loader translation unit; _FILE_OFFSET_BITS=64 selects it on 32-bit libc. */
_Static_assert(CHAR_BIT == 8, "loader requires eight-bit bytes");
_Static_assert(sizeof(off_t) == sizeof(int64_t) && (off_t)-1 < 0,
               "loader requires signed 64-bit off_t (_FILE_OFFSET_BITS=64)");
_Static_assert(sizeof(Elf64_Ehdr) == 64 && sizeof(Elf64_Phdr) == 56 &&
               sizeof(Elf64_Shdr) == 64 && sizeof(Elf64_Sym) == 24,
               "loader requires standard ELF64 structure layouts");

/**
 * Read exactly len bytes, retrying interrupted and partial reads.
 *
 * @param fd Borrowed open descriptor; not accessed for a zero-length read.
 * @param buf Caller-owned buffer of at least len bytes; NULL only for len zero.
 * @param len Byte count, with the exclusive end representable as signed off_t.
 * @param off Nonnegative file byte offset, not an ELF virtual address.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE. Invalid ranges fail before access; EOF or I/O
 *         errors may leave a partially filled buffer. Zero length still checks off.
 */
int loader_read_exact(int fd, void *buf, size_t len, off_t off, err_t *err);

/**
 * Reserve retained section/symbol storage before allocation.
 *
 * @param used Caller-owned running byte total, initially zero.
 * @param bytes Additional allocation size in bytes, including duplicate storage.
 * @param err Optional error output.
 * @return SUCCESS after advancing used, or FAILURE/ERR_UNSUPP without modifying
 *         it when the per-image metadata limit would be exceeded.
 */
int loader_reserve_metadata(size_t *used, uint64_t bytes, err_t *err);

/**
 * Read optional section/symbol metadata into a temporary loader.
 *
 * @param fd Borrowed source descriptor, never closed here.
 * @param ldr Temporary loader owning all partial allocations on failure.
 * @param file_size Validated nonnegative size from fstat of the source file.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE; partial allocations are released by the caller.
 */
int loader_read_symbols(int fd, loader_t *ldr, uint64_t file_size, err_t *err);

/**
 * Find the mapped segment containing a virtual address.
 *
 * @param ldr Loader containing the mapped segments.
 * @param vaddr Virtual address to locate.
 * @return The containing segment, or NULL if the address is not mapped.
 */
segment_t *find_segment(loader_t *ldr, Elf64_Addr vaddr);

#endif

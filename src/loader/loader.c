/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <stdlib.h>
#include <elf.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <limits.h>
#include <inttypes.h>
#include <sys/stat.h>
#include "loader/loader.h"
#include "loader/internal/loader_internal.h"
#include "base/error.h"
#include "base/internal/bytes.h"
#include "base/log.h"

static const uint8_t elf_magic[SELFMAG] = { 0x7f, 'E', 'L', 'F' };

static int verify_ehdr(const Elf64_Ehdr *ehdr, err_t *err);
static int read_ehdr(int fd, Elf64_Ehdr *ehdr, err_t *err);
static int read_phdrs(int fd, Elf64_Ehdr *ehdr, Elf64_Phdr **phdrs,
                      uint64_t file_size, err_t *err);
static int map_segments(int fd, loader_t *ldr, uint64_t file_size, err_t *err);

/**
 * Open a regular source file and obtain its size before mapping.
 *
 * @param filename Borrowed source path.
 * @param label Source format name for diagnostics.
 * @param fd Caller-owned descriptor output. May own an open descriptor on
 *           failure and must be passed to finish_image_load().
 * @param size Caller-owned file size in bytes, set on success.
 * @param err Optional diagnostic for open, stat, or file type failure.
 * @return SUCCESS or FAILURE.
 */
static int open_image_source(const char *filename, const char *label, int *fd,
                             uint64_t *size, err_t *err) {
    // Nonblocking open lets us reject a FIFO without waiting for a writer.
    *fd = open(filename, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (*fd < 0) {
        errno_set(err, ERR_IO, "failed to open %s", filename);
        return FAILURE;
    }
    struct stat st;
    if (fstat(*fd, &st) == -1) {
        errno_set(err, ERR_IO, "getting %s file size", label);
        err_ctx(err, "%s", filename);
        return FAILURE;
    }
    if (!S_ISREG(st.st_mode) || st.st_size < 0) {
        err_set(err, ERR_UNSUPP, "%s input must be a regular file with a nonnegative size", label);
        err_ctx(err, "%s", filename);
        return FAILURE;
    }
    *size = (uint64_t)st.st_size;
    return SUCCESS;
}

/**
 * Finish loading a candidate image and transfer it to the caller on success.
 *
 * @param ldr Caller-owned loader. Preserved on failure.
 * @param candidate Owned temporary image, including any partially loaded data.
 * @param filename Borrowed source spelling, copied on success.
 * @param fd Owned source descriptor, or -1 if opening failed.
 * @param status Outcome of opening, validating, and reading the image.
 * @param err Optional diagnostic. The first load error is preserved.
 * @return SUCCESS after replacement, or FAILURE after discarding the candidate.
 */
static int finish_image_load(loader_t *ldr, loader_t *candidate, const char *filename,
                             int fd, int status, err_t *err) {
    if (status == SUCCESS) {
        candidate->filename = strdup(filename);
        if (candidate->filename == NULL) {
            errno_set(err, ERR_HEAP, "retaining source filename");
            status = FAILURE;
        }
    }

    // Linux releases the descriptor even when close reports EINTR. Do not
    // retry and risk closing a reused descriptor.
    const char *label = candidate->format == LOADER_IMAGE_ELF ? "ELF" : "raw";
    if (fd >= 0 && close(fd) == -1 && status == SUCCESS) {
        errno_set(err, ERR_IO, "closing %s source", label);
        err_ctx(err, "%s", filename);
        status = FAILURE;
    }
    if (status != SUCCESS) {
        loader_unload(candidate);
        return FAILURE;
    }

    loader_unload(ldr);
    *ldr = *candidate;
    return SUCCESS;
}

// ==== PUBLIC APIs ====

/**
 * Build a complete replacement image before releasing the current one.
 *
 * @param ldr Caller-owned zero-initialized or loaded object.
 * @param filename Source path, copied into loader-owned storage on success.
 * @param err Optional error output; failed reads/validation preserve ldr.
 * @return SUCCESS after commit, or FAILURE after releasing partial resources.
 */
int loader_load_elf(loader_t *ldr, const char *filename, err_t *err) {
    loader_t new_ldr = {.format = LOADER_IMAGE_ELF};
    int fd = -1;

    if (!ldr || !filename) {
        err_set(err, ERR_BAD_INPUT, "loader and filename are required");
        return FAILURE;
    }

    // ELF metadata is read into native structs. Numeric image reads below are
    // endian-independent, but metadata parsing has not yet gained conversion.
    const uint16_t host_order = 1;
    if (*(const unsigned char *)&host_order != 1) {
        err_set(err, ERR_UNSUPP, "native ELF metadata parsing requires a little-endian host");
        return FAILURE;
    }

    uint64_t file_size;
    int ret = open_image_source(filename, "ELF", &fd, &file_size, err);
    if (ret != SUCCESS)
        goto out;

    // 1. read elf header
    ret = read_ehdr(fd, &new_ldr.ehdr, err);
    if (ret) {
        err_ctx(err, "%s", filename);
        goto out;
    }

    new_ldr.phdr_count = new_ldr.ehdr.e_phnum;
    
    // 2. read program headers
    ret = read_phdrs(fd, &new_ldr.ehdr, &new_ldr.phdrs, file_size, err);
    if (ret) {
        err_ctx(err, "%s", filename);
        goto out;
    }

    // 3. map PT_LOAD segments
    ret = map_segments(fd, &new_ldr, file_size, err);
    if (ret) {
        err_ctx(err, "%s", filename);
        goto out;
    }

    // 4. read optional section headers, symbol tables, and linked strings
    // These reads need the open file: symbol metadata can lie outside the
    // mapped segments. Keep failures inside the same transaction as mapping.
    ret = loader_read_symbols(fd, &new_ldr, file_size, err);
    if (ret)
        err_ctx(err, "%s", filename);

out:
    return finish_image_load(ldr, &new_ldr, filename, fd, ret, err);
}

/**
 * Map a flat file into one owned segment at a caller-supplied address.
 *
 * @param ldr Caller-owned zero-initialized or loaded object.
 * @param filename Borrowed source path, copied on success.
 * @param base Mapped virtual byte address of file offset zero.
 * @param err Optional diagnostic. Failure preserves the current image.
 * @return SUCCESS after replacement, or FAILURE after freeing the candidate.
 */
int loader_load_raw(loader_t *ldr, const char *filename, uint64_t base, err_t *err) {
    if (ldr == NULL || filename == NULL) {
        err_set(err, ERR_BAD_INPUT, "loader and filename are required");
        return FAILURE;
    }

    loader_t candidate = {.format = LOADER_IMAGE_RAW};
    int fd = -1;
    uint64_t file_size;
    int status = open_image_source(filename, "raw", &fd, &file_size, err);
    if (status != SUCCESS)
        return finish_image_load(ldr, &candidate, filename, fd, status, err);

    status = FAILURE;
    if (file_size == 0) {
        err_set(err, ERR_BAD_INPUT, "raw image is empty");
        goto out;
    }
    if (file_size > LOADER_MAX_IMAGE_BYTES || file_size > SIZE_MAX) {
        err_set(err, ERR_UNSUPP, "raw image exceeds the mapped image size limit");
        goto out;
    }
    // The exclusive end must fit in the address type used by mapping queries.
    if (file_size > UINT64_MAX - base) {
        err_set(err, ERR_BAD_INPUT, "raw image address range overflows");
        goto out;
    }

    candidate.segments = calloc(1, sizeof(*candidate.segments));
    if (candidate.segments == NULL) {
        errno_set(err, ERR_HEAP, "allocating raw segment");
        goto out;
    }
    candidate.segment_count = 1;
    segment_t *segment = candidate.segments;
    segment->vaddr = base;
    segment->filesz = file_size;
    segment->memsz = file_size;
    segment->data = malloc((size_t)file_size);
    if (segment->data == NULL) {
        errno_set(err, ERR_HEAP, "allocating raw image bytes");
        goto out;
    }
    status = loader_read_exact(fd, segment->data, (size_t)file_size, 0, err);

out:
    if (status != SUCCESS)
        err_ctx(err, "%s", filename);
    return finish_image_load(ldr, &candidate, filename, fd, status, err);
}

/**
 * Release an image and every retained metadata allocation, then zero its state.
 *
 * @param ldr Owned loader to clear; NULL and repeated unloads are safe.
 */
void loader_unload(loader_t *ldr) {
    if (!ldr)
        return;

    free(ldr->filename);
    free(ldr->section_names);
    free(ldr->phdrs);

    for (size_t i = 0; i < ldr->segment_count; i++) {
        free(ldr->segments[i].data);
    }

    free(ldr->segments);
    free(ldr->shdrs);
    free(ldr->relocations);
    // Records borrow names from the raw tables; they own no separate strings.
    free(ldr->symbols);
    // Each table owns both allocations, even when two tables link to the same
    // ELF string section. Unvisited descriptors are zeroed, so free(NULL) also
    // makes this loop safe when parsing stopped partway through the list.
    for (size_t i = 0; i < ldr->symbol_table_count; i++) {
        free(ldr->symbol_tables[i].symbols);
        free(ldr->symbol_tables[i].strings);
    }
    free(ldr->symbol_tables);
    memset(ldr, 0, sizeof(*ldr));
}

/**
 * Release an image through the original ELF API.
 * @param ldr Owned loader to clear; NULL and repeated unloads are safe.
 */
void loader_unload_elf(loader_t *ldr) {
    loader_unload(ldr);
}

int loader_fprint_ehdr(FILE *out, const Elf64_Ehdr *ehdr, err_t *err) {
    if (!out) {
        err_set(err, ERR_BAD_INPUT, "output stream is NULL");
        return FAILURE;
    }

    if (!ehdr) {
        err_set(err, ERR_BAD_INPUT, "ELF header is NULL");
        return FAILURE;
    }

    fprintf(out, "ELF Header:\n");

    fprintf(out, "  Magic:   ");
    for (int i = 0; i < EI_NIDENT; i++)
        fprintf(out, "%02x ", ehdr->e_ident[i]);
    fprintf(out, "\n");

    fprintf(out, "  Class:                             %u\n", ehdr->e_ident[EI_CLASS]);
    fprintf(out, "  Data:                              %u\n", ehdr->e_ident[EI_DATA]);
    fprintf(out, "  Version:                           %u\n", ehdr->e_ident[EI_VERSION]);
    fprintf(out, "  OS/ABI:                            %u\n", ehdr->e_ident[EI_OSABI]);

    fprintf(out, "  Type:                              0x%x\n", ehdr->e_type);
    fprintf(out, "  Machine:                           0x%x\n", ehdr->e_machine);
    fprintf(out, "  Version:                           0x%x\n", ehdr->e_version);
    fprintf(out, "  Entry point address:               0x%lx\n", ehdr->e_entry);
    fprintf(out, "  Start of program headers:          %lu\n", ehdr->e_phoff);
    fprintf(out, "  Start of section headers:          %lu\n", ehdr->e_shoff);
    fprintf(out, "  Flags:                             0x%x\n", ehdr->e_flags);
    fprintf(out, "  Size of this header:               %u\n", ehdr->e_ehsize);
    fprintf(out, "  Size of program headers:           %u\n", ehdr->e_phentsize);
    fprintf(out, "  Number of program headers:         %u\n", ehdr->e_phnum);
    fprintf(out, "  Size of section headers:           %u\n", ehdr->e_shentsize);
    fprintf(out, "  Number of section headers:         %u\n", ehdr->e_shnum);
    fprintf(out, "  Section header string table index: %u\n", ehdr->e_shstrndx);

    if (ferror(out)) {
        errno_set(err, ERR_IO, "failed to print ELF header");
        return FAILURE;
    }

    return SUCCESS;
}



int loader_fprint_phdrs(FILE *out, const Elf64_Phdr *phdrs,
                        size_t phdr_count, err_t *err) {
    if (!out) {
        err_set(err, ERR_BAD_INPUT, "output stream is NULL");
        return FAILURE;
    }

    if (!phdrs) {
        err_set(err, ERR_BAD_INPUT, "program headers are NULL");
        return FAILURE;
    }

    for (size_t i = 0; i < phdr_count; i++) {
        fprintf(out, "Program Header %zu\n", i);
        fprintf(out, " p_type:                %lu\n", (unsigned long)phdrs[i].p_type);
        fprintf(out, " p_flags:               %lu\n", (unsigned long)phdrs[i].p_flags);
        fprintf(out, " p_offset:              %lu\n", (unsigned long)phdrs[i].p_offset);
        fprintf(out, " p_vaddr:               %#lx\n", (unsigned long)phdrs[i].p_vaddr);
        fprintf(out, " p_paddr:               %#lx\n", (unsigned long)phdrs[i].p_paddr);
        fprintf(out, " p_filesz:              %lu\n", (unsigned long)phdrs[i].p_filesz);
        fprintf(out, " p_memsz:               %lu\n", (unsigned long)phdrs[i].p_memsz);
        fprintf(out, " p_align:               %lu\n", (unsigned long)phdrs[i].p_align);
    }

    if (ferror(out)) {
        errno_set(err, ERR_IO, "failed to print program headers");
        return FAILURE;
    }

    return SUCCESS;
}


// ================================================


/**
 * Map every PT_LOAD program header into loader-owned memory.
 *
 * @param fd File descriptor for the ELF file.
 * @param ldr Loader containing the program headers and receiving segments.
 *            Partial allocations stay attached to this candidate for rollback.
 * @param file_size Source file size in bytes, captured before parsing.
 * @param err Error object populated on failure.
 * @return SUCCESS on success or FAILURE on error.
 */
static int map_segments(int fd, loader_t *ldr, uint64_t file_size, err_t *err) {
    Elf64_Phdr *phdrs = ldr->phdrs;
    size_t phdr_count = ldr->phdr_count;
    size_t segment_count = 0;
    uint64_t image_bytes = 0;

    // 1. find how many PT_LOAD segments there are
    for (size_t i = 0; i < phdr_count; i++) {
        Elf64_Phdr *phdr = &phdrs[i];

        if (phdr->p_type != PT_LOAD)
            continue;

        if (phdr->p_filesz > phdr->p_memsz) {
            err_set(err, ERR_BAD_PHDR,
                    "PT_LOAD file size exceeds memory size");
            return FAILURE;
        }

        if (phdr->p_vaddr > UINT64_MAX - phdr->p_memsz) {
            err_set(err, ERR_BAD_PHDR,
                    "PT_LOAD virtual-address range overflows");
            return FAILURE;
        }

        if (phdr->p_memsz > SIZE_MAX) {
            err_set(err, ERR_BAD_PHDR, "PT_LOAD segment is too large");
            return FAILURE;
        }

        if (phdr->p_offset > INT64_MAX ||
            phdr->p_filesz > (uint64_t)INT64_MAX - phdr->p_offset) {
            err_set(err, ERR_BAD_PHDR, "PT_LOAD file range overflows");
            return FAILURE;
        }

        // p_align 0/1 means no constraint. Otherwise ELF requires a power of
        // two and matching virtual/file residues; this is not host page size.
        uint64_t alignment = phdr->p_align;
        if (alignment > 1 && ((alignment & (alignment - 1)) != 0 ||
            phdr->p_vaddr % alignment != phdr->p_offset % alignment)) {
            err_set(err, ERR_BAD_PHDR, "invalid PT_LOAD alignment or address/file congruence");
            return FAILURE;
        }
        if (phdr->p_offset > file_size || phdr->p_filesz > file_size - phdr->p_offset) {
            err_set(err, ERR_BAD_PHDR, "PT_LOAD payload exceeds file bounds");
            return FAILURE;
        }
        // Count overlapping segments separately because each has its own
        // backing allocation. Check the sum before allocating any payload.
        if (phdr->p_memsz > LOADER_MAX_IMAGE_BYTES - image_bytes) {
            err_set(err, ERR_UNSUPP, "mapped image exceeds 512 MiB inspection limit");
            return FAILURE;
        }
        image_bytes += phdr->p_memsz;

        if (phdr->p_memsz != 0)
            segment_count++;
    }

    if (segment_count == 0) {
        err_set(err, ERR_BAD_PHDR, "no loadable segments");
        return FAILURE;
    }

    // 2. allocate memory for segment array
    ldr->segments = calloc(segment_count, sizeof(segment_t));
    if (!ldr->segments) { 
        errno_set(err, ERR_HEAP, "calloc() error for %zu x %zu bytes",
                  segment_count, sizeof(segment_t));
        return FAILURE;
    }

    ldr->segment_count = segment_count;

    // 3. copy the segment data + metadata to segment_t structs
    size_t seg_idx = 0;
    for (size_t i = 0; i < phdr_count; i++) {
        Elf64_Phdr *phdr = &phdrs[i];

        if (phdr->p_type != PT_LOAD || phdr->p_memsz == 0)
            continue;
        
        segment_t *seg = &ldr->segments[seg_idx++];

        seg->vaddr = phdr->p_vaddr;
        seg->memsz = phdr->p_memsz;
        seg->filesz = phdr->p_filesz;
        seg->file_offset = phdr->p_offset;
        seg->flags = phdr->p_flags;
        
        // Validation above establishes size_t/off_t representability before
        // these conversions. filesz <= memsz also bounds the payload size.
        seg->data = calloc(1, (size_t)seg->memsz);
        if (!seg->data) {
            errno_set(err, ERR_HEAP, "calloc() error for %zu bytes",
                      (size_t)seg->memsz);
            return FAILURE;
        }
        
        if (loader_read_exact(fd, seg->data, (size_t)seg->filesz,
                              (off_t)phdr->p_offset, err) != SUCCESS) {
            err_ctx(err, "copying segment data from ELF file");
            return FAILURE;
        }
    }

    return SUCCESS;
}


// ==== STATIC HELPERS ====

segment_t *find_segment(loader_t *ldr, uint64_t vaddr) {
    if (!ldr)
        return NULL;

    for (size_t i = 0; i < ldr->segment_count; i++) {
        segment_t *seg = &ldr->segments[i];

        if (vaddr >= seg->vaddr && vaddr - seg->vaddr < seg->memsz) {
            log_debug(LOG_LOADER, "found address in segment %zu; "
                      "seg->vaddr = %#lx, vaddr = %#lx",
                      i, seg->vaddr, vaddr);
            return seg;
        }
    }

    return NULL;
}


/**
 * Copy a complete raw-byte range from one segment, without endian conversion.
 *
 * @param ldr Borrowed zero-initialized or loaded image.
 * @param vaddr Starting Mapped virtual byte address; unaligned values are allowed.
 * @param buf Caller-owned, nonoverlapping output; NULL only when size is zero.
 * @param size Byte count; zero still requires a mapped start but touches no bytes.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE/ERR_BAD_INPUT. All checks precede the copy so the
 *         destination is unchanged on failure. Adjacent segments are not joined.
 */
int loader_read(loader_t *ldr, uint64_t vaddr, void *buf, size_t size, err_t *err) {
    if (!ldr || (!buf && size != 0)) {
        err_set(err, ERR_BAD_INPUT, "loader and buffer are required");
        return FAILURE;
    }

    segment_t *seg = find_segment(ldr, vaddr);

    if (!seg) {
        err_set(err, ERR_BAD_INPUT, "address %#" PRIx64 " is not mapped", (uint64_t)vaddr);
        return FAILURE;
    }

    // A zero-byte read validates address membership, but must not evaluate
    // pointer arithmetic or memcpy on a permitted NULL destination.
    if (size == 0)
        return SUCCESS;

    uint64_t offset = vaddr - seg->vaddr;
    log_debug(LOG_LOADER, "offset from start of segment: 0x%" PRIx64 " bytes", offset);

    // Keep ELF offsets wide until their host representation is established.
    // Check the last accessed address, allowing a byte exactly at UINT64_MAX
    // in synthetic mappings without permitting a wrap to address zero.
    if (seg->memsz > SIZE_MAX || offset > SIZE_MAX ||
        size > seg->memsz - offset || size - 1 > UINT64_MAX - vaddr ||
        seg->data == NULL) {
        err_set(err, ERR_BAD_INPUT, "read exceeds segment bounds");
        return FAILURE;
    }

    memcpy(buf, seg->data + (size_t)offset, size);

    return SUCCESS;
}

/**
 * Read one numeric byte using the raw mapped-read contract.
 *
 * @param ldr Borrowed mapped image.
 * @param vaddr Mapped virtual byte address.
 * @param out Caller-owned value output, unchanged on failure; NULL is invalid.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE with the loader_read() error.
 */
int loader_read_u8(loader_t *ldr, uint64_t vaddr, uint8_t *out, err_t *err) {
    return loader_read(ldr, vaddr, out, sizeof(*out), err);
}

/**
 * Assemble a 16-bit little-endian value from a complete mapped-byte read.
 *
 * @param ldr Borrowed mapped image.
 * @param vaddr Mapped virtual byte address, possibly unaligned.
 * @param out Caller-owned numeric output, unchanged on failure; NULL is invalid.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE/ERR_BAD_INPUT. No host integer loads read the image.
 */
int loader_read_u16(loader_t *ldr, uint64_t vaddr, uint16_t *out, err_t *err) {
    uint8_t bytes[2];
    if (out == NULL) {
        err_set(err, ERR_BAD_INPUT, "numeric output is required");
        return FAILURE;
    }
    if (loader_read(ldr, vaddr, bytes, sizeof(bytes), err) != SUCCESS)
        return FAILURE;
    *out = (uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8);
    return SUCCESS;
}

/**
 * Assemble a 32-bit little-endian value from a complete mapped-byte read.
 *
 * @param ldr Borrowed mapped image.
 * @param vaddr Mapped virtual byte address, possibly unaligned.
 * @param out Caller-owned numeric output, unchanged on failure; NULL is invalid.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE/ERR_BAD_INPUT. Cast before shifting to preserve bit 31.
 */
int loader_read_u32(loader_t *ldr, uint64_t vaddr, uint32_t *out, err_t *err) {
    uint8_t bytes[4];
    if (out == NULL) {
        err_set(err, ERR_BAD_INPUT, "numeric output is required");
        return FAILURE;
    }
    if (loader_read(ldr, vaddr, bytes, sizeof(bytes), err) != SUCCESS)
        return FAILURE;
    *out = read_le32(bytes);
    return SUCCESS;
}

/**
 * Assemble a 64-bit little-endian value from a complete mapped-byte read.
 *
 * @param ldr Borrowed mapped image.
 * @param vaddr Mapped virtual byte address, possibly unaligned.
 * @param out Caller-owned numeric output, unchanged on failure; NULL is invalid.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE/ERR_BAD_INPUT. Every shift uses an unsigned 64-bit value.
 */
int loader_read_u64(loader_t *ldr, uint64_t vaddr, uint64_t *out, err_t *err) {
    uint8_t bytes[8];
    if (out == NULL) {
        err_set(err, ERR_BAD_INPUT, "numeric output is required");
        return FAILURE;
    }
    if (loader_read(ldr, vaddr, bytes, sizeof(bytes), err) != SUCCESS)
        return FAILURE;
    *out = read_le_unsigned(bytes, sizeof(bytes));
    return SUCCESS;
}

/**
 * Fetch an aligned AArch64 word from one mapped segment for inspection.
 *
 * Byte assembly is explicitly little-endian rather than a host-endian integer
 * copy. Execute permission is not required, matching the CLI's data-inspection
 * policy. loader_read() enforces the complete four-byte segment boundary.
 *
 * @param ldr Loader containing the mapped image.
 * @param vaddr Instruction virtual address in bytes; must be four-byte aligned.
 * @param out Caller-owned word output; written only on success.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE with ERR_BAD_INPUT for invalid arguments,
 *         alignment, or a range unavailable within a single segment.
 */
int loader_fetch_instruction(loader_t *ldr, uint64_t vaddr, uint32_t *out,
                              err_t *err) {
    if (ldr == NULL || out == NULL) {
        err_set(err, ERR_BAD_INPUT, "loader and instruction output are required");
        return FAILURE;
    }
    if ((vaddr & 3U) != 0) {
        err_set(err, ERR_BAD_INPUT,
                "A64 instruction address %#" PRIx64 " is not four-byte aligned",
                (uint64_t)vaddr);
        return FAILURE;
    }
    return loader_read_u32(ldr, vaddr, out, err);
}

/**
 * Read an exact number of bytes from a file offset.
 *
 * @param fd File descriptor to read.
 * @param buf Caller-owned buffer of at least len bytes; NULL only for len zero.
 * @param len Number of bytes to read.
 * @param off File offset at which to begin.
 * @param err Error object populated on failure.
 * @return SUCCESS or FAILURE on invalid input, I/O error, or EOF. Invalid ranges
 *         fail before access; other failures may leave a partial buffer.
 */
int loader_read_exact(int fd, void *buf, size_t len, off_t off, err_t *err) {
    if (buf == NULL && len != 0) {
        err_set(err, ERR_BAD_INPUT, "file read buffer is required");
        return FAILURE;
    }
    // Establish the range before advancing off on any subsequent partial read.
    if (off < 0 || (uint64_t)len > (uint64_t)INT64_MAX - (uint64_t)off) {
        err_set(err, ERR_IO, "file read range overflows");
        return FAILURE;
    }

    size_t done = 0;
    while (done < len) {
        size_t chunk = len - done;
        // pread() reports its byte count as ssize_t, even though len is size_t.
        if (chunk > (size_t)SSIZE_MAX)
            chunk = SSIZE_MAX;
        ssize_t n = pread(fd, (uint8_t *)buf + done, chunk, off + (off_t)done);
        if (n < 0) {
            // An interrupted read has not advanced done; retry that same range.
            if (errno == EINTR)
                continue;
            errno_set(err, ERR_IO, "pread failed");
            return FAILURE;
        }
        if (n == 0) {
            // EOF is only an error while bytes remain. len == 0 skips the loop.
            err_set(err, ERR_IO, "unexpected EOF");
            return FAILURE;
        }
        // A successful short read is progress, not EOF: request the remainder.
        done += (size_t)n;
    }
    return SUCCESS;
}

/**
 * Verify that an ELF header describes a supported AArch64 binary.
 *
 * @param ehdr ELF header to verify.
 * @param err Error object populated when the header is unsupported.
 * @return SUCCESS when supported or FAILURE otherwise.
 */
static int verify_ehdr(const Elf64_Ehdr *ehdr, err_t *err) {
    // magic should be: 7f 'E' 'L' 'F'
    if (memcmp(ehdr->e_ident, elf_magic, SELFMAG) != 0) {
        err_set(err, ERR_UNSUPP, "file is not an ELF file");
        return FAILURE;
    }

    if (ehdr->e_ident[EI_CLASS] != ELFCLASS64) {
        err_set(err, ERR_UNSUPP, "file is not for 64-bit machine");
        return FAILURE;
    }

    if (ehdr->e_ident[EI_DATA] != ELFDATA2LSB) {
        err_set(err, ERR_UNSUPP, "file is not in little-endian format");
        return FAILURE;
    }

    if (ehdr->e_ident[EI_VERSION] != EV_CURRENT || ehdr->e_version != EV_CURRENT ||
        ehdr->e_ehsize != sizeof(Elf64_Ehdr)) {
        err_set(err, ERR_UNSUPP, "unsupported ELF version or header size");
        return FAILURE;
    }
    if (ehdr->e_type != ET_EXEC && ehdr->e_type != ET_DYN) {
        err_set(err, ERR_UNSUPP, "only ET_EXEC and ET_DYN ELF images are supported");
        return FAILURE;
    }

    if (ehdr->e_machine != EM_AARCH64) {
        err_set(err, ERR_UNSUPP, "file is not compiled for aarch64 machine\n");
        return FAILURE;
    }

    return SUCCESS;
}

/**
 * Read and verify an ELF header.
 *
 * @param fd File descriptor for the ELF file.
 * @param ehdr Destination for the ELF header.
 * @param err Error object populated on failure.
 * @return SUCCESS on success or FAILURE on error.
 */
static int read_ehdr(int fd, Elf64_Ehdr *ehdr, err_t *err) {
    if (loader_read_exact(fd, ehdr, sizeof(*ehdr), 0, err) != SUCCESS) {
        err_ctx(err, "reading ELF header");
        return FAILURE;
    }

    return verify_ehdr(ehdr, err);
}


/**
 * Read all program headers described by an ELF header.
 *
 * @param fd File descriptor for the ELF file.
 * @param ehdr ELF header describing the program-header table.
 * @param phdrs Caller-owned array output; any partial allocation on failure
 *              remains attached for the load transaction's unloader.
 * @param file_size Source file size in bytes, captured before parsing.
 * @param err Error object populated on failure.
 * @return SUCCESS on success or FAILURE on error.
 */
static int read_phdrs(int fd, Elf64_Ehdr *ehdr, Elf64_Phdr **phdrs,
                      uint64_t file_size, err_t *err) {
    if (ehdr->e_phnum == PN_XNUM) {
        err_set(err, ERR_UNSUPP, "extended program-header numbering is unsupported");
        return FAILURE;
    }
    // find the program headers
    if (ehdr->e_phnum == 0) {
        err_set(err, ERR_BAD_PHDR, "no program headers");
        return FAILURE;
    }
    if (ehdr->e_phentsize != sizeof(Elf64_Phdr)) {
        err_set(err, ERR_BAD_PHDR, "invalid program header size");
        return FAILURE;
    }

    // Widen before multiplying and validate before allocating or casting e_phoff.
    // off_t is required to be signed 64-bit by loader_internal.h.
    uint64_t table_size = (uint64_t)ehdr->e_phnum * sizeof(Elf64_Phdr);
    if (table_size > SIZE_MAX || ehdr->e_phoff > INT64_MAX ||
        table_size > (uint64_t)INT64_MAX - ehdr->e_phoff) {
        err_set(err, ERR_BAD_PHDR, "program header table range overflows");
        return FAILURE;
    }
    if (ehdr->e_phoff < sizeof(Elf64_Ehdr) || ehdr->e_phoff > file_size ||
        table_size > file_size - ehdr->e_phoff) {
        err_set(err, ERR_BAD_PHDR, "program header table exceeds file bounds or overlaps ELF header");
        return FAILURE;
    }
    size_t phdrs_size = (size_t)table_size;
    *phdrs = malloc(phdrs_size);
    if (*phdrs == NULL) {
        errno_set(err, ERR_HEAP, "failed to malloc %zu bytes", phdrs_size);
        return FAILURE;
    }

    if (loader_read_exact(fd, *phdrs, phdrs_size, (off_t)ehdr->e_phoff,
                   err) != SUCCESS) {
        err_ctx(err, "reading program headers");
        return FAILURE;
    }


    return SUCCESS;
}

// ===============================

/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <string.h>

#include "base/internal/text.h"
#include "cli/internal/imports.h"

enum {
    PLT_WORD_COUNT = 4,
    IMPORT_NAME_BYTES = 64
};

/**
 * Test whether all four stub words are file-backed executable bytes.
 * @param ldr Borrowed image with validated mappings.
 * @param address Starting virtual byte address.
 * @return True if the first containing mapping has the complete stub.
 */
static bool stub_is_file_backed(const loader_t *ldr, uint64_t address) {
    for (size_t i = 0; i < ldr->segment_count; i++) {
        const segment_t *segment = &ldr->segments[i];
        if (address < segment->vaddr)
            continue;
        uint64_t offset = address - segment->vaddr;
        if (offset < segment->memsz)
            return (segment->flags & PF_X) && offset <= segment->filesz &&
                   PLT_WORD_COUNT * 4 <= segment->filesz - offset;
    }
    return false;
}

/**
 * Match the 64-bit GPRs used by the standard linker stub.
 * @param reg Borrowed register descriptor.
 * @param number Expected register number.
 * @return True for the specified X register.
 */
static bool is_x_register(const a64_reg_t *reg, unsigned int number) {
    return reg->kind == A64_REG_GENERAL && reg->width == 64 && reg->number == number;
}

/**
 * Match a register operand used by a linker stub.
 * @param operand Borrowed decoded operand.
 * @param number Expected X register number.
 * @return True for the specified register operand.
 */
static bool is_x_operand(const a64_operand_t *operand, unsigned int number) {
    return operand->kind == A64_OPERAND_REGISTER && is_x_register(&operand->value.reg, number);
}

/**
 * Follow the slot address encoded by an ordinary AArch64 PLT entry.
 *
 * The four decoded instructions must set X16 to the page, load X17 from
 * [X16 + offset], advance X16 to that same slot, and branch through X17.
 * @param ldr Borrowed image providing file-backed code and relocation slots.
 * @param address Candidate entry address in virtual bytes.
 * @return Borrowed imported name or NULL for an unsupported or ambiguous target.
 */
const char *cli_import_at_stub(loader_t *ldr, uint64_t address) {
    if (ldr == NULL || ldr->relocation_count == 0 || !stub_is_file_backed(ldr, address))
        return NULL;

    static const a64_encoding_t encodings[] = {
        A64_ENCODING_ADRP, A64_ENCODING_LDR_IMMEDIATE_UNSIGNED_OFFSET_64,
        A64_ENCODING_ADD_IMMEDIATE, A64_ENCODING_BR_REGISTER
    };
    a64_insn_t insns[PLT_WORD_COUNT];
    for (size_t i = 0; i < PLT_WORD_COUNT; i++) {
        uint64_t pc = address + i * 4;
        uint32_t word;
        if (loader_fetch_instruction(ldr, pc, &word, NULL) != SUCCESS ||
            a64_decode(word, pc, &insns[i], NULL) != SUCCESS ||
            insns[i].encoding != encodings[i])
            return NULL;
    }
    const a64_operand_t *page = insns[0].operands;
    const a64_operand_t *load = insns[1].operands;
    const a64_operand_t *add = insns[2].operands;
    const a64_operand_t *branch = insns[3].operands;
    if (!is_x_operand(&page[0], 16) || page[1].kind != A64_OPERAND_ADDRESS ||
        !is_x_operand(&load[0], 17) || load[1].kind != A64_OPERAND_MEMORY ||
        !is_x_operand(&add[0], 16) || !is_x_operand(&add[1], 16) ||
        add[2].kind != A64_OPERAND_IMMEDIATE || !is_x_operand(&branch[0], 17))
        return NULL;

    const a64_memory_t *memory = &load[1].value.memory;
    if (!is_x_register(&memory->base, 16) || memory->offset.kind != A64_MEMORY_OFFSET_IMMEDIATE)
        return NULL;
    int64_t offset = memory->offset.value.immediate;
    uint64_t page_address = page[1].value.address.address;
    if (offset < 0 || offset >= 4096 || add[2].value.imm != offset ||
        (uint64_t)offset > UINT64_MAX - page_address)
        return NULL;
    return loader_import_at_slot(ldr, page_address + (uint64_t)offset);
}

/**
 * Print a short ASCII-safe name for an inline annotation or diagram box.
 * @param out Borrowed stream.
 * @param name Borrowed dynamic string.
 * @param err Optional diagnostic for write failure.
 * @return SUCCESS or FAILURE.
 */
int cli_fprint_import_name(FILE *out, const char *name, err_t *err) {
    size_t length = strnlen(name, IMPORT_NAME_BYTES);
    if (text_fprint_ascii_escaped(out, name, length, err) != SUCCESS)
        return FAILURE;
    if (name[length] != '\0' && fputs("...", out) == EOF) {
        errno_set(err, ERR_IO, "failed to print import name");
        return FAILURE;
    }
    return SUCCESS;
}

/**
 * Append a proven import name to a decoded direct transfer's numeric operand.
 * @param out Borrowed output stream.
 * @param ldr Borrowed image with file-backed code and relocation metadata.
 * @param insn Borrowed decoded instruction.
 * @param err Optional error output.
 * @return SUCCESS or FAILURE for formatter or write failures.
 */
int cli_fprint_insn_with_import(FILE *out, loader_t *ldr, const a64_insn_t *insn, err_t *err) {
    const char *name = NULL;
    for (size_t i = 0; i < insn->operand_count; i++) {
        const a64_operand_t *operand = &insn->operands[i];
        if (operand->kind == A64_OPERAND_BRANCH_TARGET) {
            name = cli_import_at_stub(ldr, operand->value.branch_target.address);
            break;
        }
    }
    if (name == NULL)
        return a64_fprint_insn(out, insn, err);
    if (a64_fprint_insn_body(out, insn, err) != SUCCESS)
        return FAILURE;
    if (fputs(" // import: ", out) == EOF)
        goto io_error;
    if (cli_fprint_import_name(out, name, err) != SUCCESS)
        return FAILURE;
    if (fputc('\n', out) == EOF)
        goto io_error;
    return SUCCESS;

io_error:
    errno_set(err, ERR_IO, "failed to print import annotation");
    return FAILURE;
}

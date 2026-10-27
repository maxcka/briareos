/* LDRSW unsigned immediate: local Arm reference pages 470-471. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/a64.h"

/**
 * Check signed-word load metadata independently of generated recipes.
 *
 * LDRSW loads 32 bits and sign-extends into X; the decoder records that opcode
 * without reading memory or executing extension. imm12 counts four-byte words,
 * whereas the decoded offset is in bytes. No writeback overlap rule applies.
 *
 * @param immediate Encoded unsigned imm12, before byte scaling.
 * @param target Destination register number; 31 means XZR.
 * @param base Address register number; 31 means SP.
 */
static void check_signed_word(unsigned int immediate, unsigned int target,
                              unsigned int base) {
    uint32_t word = 0xb9800000 | (immediate << 10) | (base << 5) | target;
    a64_insn_t instruction;
    err_t error;
    err_clear(&error);
    assert(a64_decode(word, 0x4000, &instruction, &error) == SUCCESS);
    assert(error.code == ERR_SUCCESS);
    assert(instruction.raw == word && instruction.address == 0x4000);
    assert(instruction.opcode == A64_OPCODE_LDRSW);
    assert(instruction.encoding == A64_ENCODING_LDRSW_IMMEDIATE_UNSIGNED_OFFSET);
    assert(instruction.attributes == A64_ATTR_LOAD && instruction.operand_count == 2);
    const a64_operand_t *transfer = &instruction.operands[0];
    assert(transfer->kind == A64_OPERAND_REGISTER && transfer->access == A64_ACCESS_WRITE);
    assert(transfer->value.reg.number == target && transfer->value.reg.width == 64);
    assert(transfer->value.reg.kind == (target == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
    assert(instruction.operands[1].kind == A64_OPERAND_MEMORY);
    assert(instruction.operands[1].access == A64_ACCESS_READ);
    const a64_memory_t *memory = &instruction.operands[1].value.memory;
    assert(memory->access_width == 32);
    assert(memory->base.number == base && memory->base.width == 64);
    assert(memory->base.kind == (base == 31 ? A64_REG_SP : A64_REG_GENERAL));
    assert(memory->base_access == A64_ACCESS_READ && memory->mode == A64_MEMORY_OFFSET);
    assert(memory->offset.kind == A64_MEMORY_OFFSET_IMMEDIATE);
    assert(memory->offset.value.immediate == (int64_t)immediate * 4);
}

/**
 * Cover every imm12 and all register pairs at zero, scaling, and range limits.
 */
static void test_fields(void) {
    const unsigned int pairs[][2] = {{0, 1}, {30, 29}, {5, 5}, {31, 0}, {0, 31}, {31, 31}};
    const unsigned int boundaries[] = {0, 1, 2, 2048, 4095};
    for (unsigned int immediate = 0; immediate < 4096; immediate++) {
        for (unsigned int pair = 0; pair < sizeof(pairs) / sizeof(pairs[0]); pair++)
            check_signed_word(immediate, pairs[pair][0], pairs[pair][1]);
    }
    for (unsigned int index = 0; index < sizeof(boundaries) / sizeof(boundaries[0]); index++) {
        for (unsigned int target = 0; target < 32; target++) {
            for (unsigned int base = 0; base < 32; base++)
                check_signed_word(boundaries[index], target, base);
        }
    }
    a64_insn_t instruction;
    assert(a64_decode(0xb9bfffff, 0, &instruction, NULL) == SUCCESS);
    assert(instruction.operands[1].value.memory.offset.value.immediate == 16380);
}

/**
 * Verify caller-built formatting and preserve output for unsupported neighbors.
 */
static void test_text_and_neighbors(void) {
    a64_insn_t instruction = {
        .opcode = A64_OPCODE_LDRSW, .operand_count = 2,
        .operands = {
            {.kind = A64_OPERAND_REGISTER, .access = A64_ACCESS_WRITE,
             .value.reg = {31, 64, A64_REG_ZERO}},
            {.kind = A64_OPERAND_MEMORY, .access = A64_ACCESS_READ,
             .value.memory = {
                 .base = {31, 64, A64_REG_SP}, .base_access = A64_ACCESS_READ,
                 .access_width = 32, .mode = A64_MEMORY_OFFSET,
                 .offset = {.kind = A64_MEMORY_OFFSET_IMMEDIATE, .value.immediate = 16380}
             }}
        }
    };
    char text[96];
    FILE *out = tmpfile();
    assert(out != NULL);
    assert(a64_fprint_insn(out, &instruction, NULL) == SUCCESS);
    rewind(out);
    assert(fgets(text, sizeof(text), out) != NULL);
    assert(strcmp(text, "ldrsw xzr, [sp, #0x3ffc]\n") == 0);
    assert(fclose(out) == 0);
    const uint32_t neighbors[] = {
        0xb8800420, 0xb8800c20, /* LDRSW post/pre-index. */
        0xb8a26820, 0xb8800020, 0xb8800820, /* Register, unscaled, unprivileged. */
        0x39800020, 0x79800020, /* Other signed sizes. */
        0x3d400020, 0xf9800020, 0xf9c00020 /* SIMD, PRFM, reserved. */
    };
    a64_insn_t snapshot;
    memset(&instruction, 0xa5, sizeof(instruction));
    memcpy(&snapshot, &instruction, sizeof(snapshot));
    for (size_t index = 0; index < sizeof(neighbors) / sizeof(neighbors[0]); index++) {
        err_t error;
        err_clear(&error);
        assert(a64_decode(neighbors[index], 0, &instruction, &error) == FAILURE);
        assert(error.code == ERR_UNSUPP);
        assert(memcmp(&instruction, &snapshot, sizeof(instruction)) == 0);
        assert(a64_decode(neighbors[index], 0, &instruction, NULL) == FAILURE);
        assert(memcmp(&instruction, &snapshot, sizeof(instruction)) == 0);
    }
}

/**
 * Verify X-result/word-memory widths, scaled offsets, text, and error rollback.
 *
 * @return Zero after all assertions pass.
 */
int main(void) {
    test_fields();
    test_text_and_neighbors();
    puts("A64 LDRSW unsigned-offset tests: PASSED");
    return 0;
}

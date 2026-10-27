/* Unsigned narrow transfers: local Arm reference pages 454/458/770/774. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/a64.h"

typedef struct {
    uint32_t word;
    a64_opcode_t opcode;
    a64_encoding_t encoding;
    uint8_t memory_bits;
    bool load;
} narrow_variant_t;

static const narrow_variant_t variants[] = {
    {0x39400000, A64_OPCODE_LDRB, A64_ENCODING_LDRB_IMMEDIATE_UNSIGNED_OFFSET, 8, true},
    {0x39000000, A64_OPCODE_STRB, A64_ENCODING_STRB_IMMEDIATE_UNSIGNED_OFFSET, 8, false},
    {0x79400000, A64_OPCODE_LDRH, A64_ENCODING_LDRH_IMMEDIATE_UNSIGNED_OFFSET, 16, true},
    {0x79000000, A64_OPCODE_STRH, A64_ENCODING_STRH_IMMEDIATE_UNSIGNED_OFFSET, 16, false}
};

/**
 * Check transfer width, memory width, scaled byte offset, and register roles.
 *
 * @param variant Independently specified operation and memory width in bits.
 * @param immediate Encoded unsigned imm12, before byte scaling.
 * @param target Transfer register number; 31 means WZR.
 * @param base Address register number; 31 means SP.
 */
static void check_narrow(const narrow_variant_t *variant, uint32_t immediate,
                         uint32_t target, uint32_t base) {
    uint32_t word = variant->word | (immediate << 10) | (base << 5) | target;
    a64_insn_t instruction;
    err_t error;

    err_clear(&error);
    assert(a64_decode(word, 0x4000, &instruction, &error) == SUCCESS);
    assert(error.code == ERR_SUCCESS);
    assert(instruction.raw == word && instruction.address == 0x4000);
    assert(instruction.opcode == variant->opcode && instruction.encoding == variant->encoding);
    assert(instruction.attributes == (variant->load ? A64_ATTR_LOAD : A64_ATTR_STORE));
    assert(instruction.operand_count == 2);
    const a64_operand_t *transfer = &instruction.operands[0];
    assert(transfer->kind == A64_OPERAND_REGISTER);
    assert(transfer->access == (variant->load ? A64_ACCESS_WRITE : A64_ACCESS_READ));
    assert(transfer->value.reg.number == target && transfer->value.reg.width == 32);
    assert(transfer->value.reg.kind == (target == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
    assert(instruction.operands[1].kind == A64_OPERAND_MEMORY);
    assert(instruction.operands[1].access == (variant->load ? A64_ACCESS_READ : A64_ACCESS_WRITE));
    const a64_memory_t *memory = &instruction.operands[1].value.memory;
    assert(memory->access_width == variant->memory_bits);
    assert(memory->base.number == base && memory->base.width == 64);
    assert(memory->base.kind == (base == 31 ? A64_REG_SP : A64_REG_GENERAL));
    assert(memory->base_access == A64_ACCESS_READ && memory->mode == A64_MEMORY_OFFSET);
    assert(memory->offset.kind == A64_MEMORY_OFFSET_IMMEDIATE);
    assert(memory->offset.value.immediate == (int64_t)immediate * (variant->memory_bits / 8));
}

/**
 * Exercise every imm12 and all base/transfer pairs at zero and scaling limits.
 */
static void test_fields(void) {
    static const uint32_t pairs[][2] = {{0, 1}, {30, 29}, {5, 5}, {31, 0}, {0, 31}, {31, 31}};
    static const uint32_t boundaries[] = {0, 1, 2, 2048, 4095};
    for (size_t variant = 0; variant < sizeof(variants) / sizeof(variants[0]); variant++) {
        for (uint32_t immediate = 0; immediate < 4096; immediate++) {
            for (size_t pair = 0; pair < sizeof(pairs) / sizeof(pairs[0]); pair++)
                check_narrow(&variants[variant], immediate, pairs[pair][0], pairs[pair][1]);
        }
        for (size_t index = 0; index < sizeof(boundaries) / sizeof(boundaries[0]); index++) {
            for (uint32_t target = 0; target < 32; target++) {
                for (uint32_t base = 0; base < 32; base++)
                    check_narrow(&variants[variant], boundaries[index], target, base);
            }
        }
        a64_insn_t instruction;
        assert(a64_decode(variants[variant].word | 0x3ff, 0, &instruction, NULL) == SUCCESS);
    }
}

/**
 * Keep signed loads, SIMD, unscaled, and unprivileged forms distinct.
 */
static void test_neighbors(void) {
    static const uint32_t words[] = {
        0x39800020, 0x39c00020, 0x79800020, 0x79c00020, /* Signed loads. */
        0x3d400020, 0x7d000020, /* SIMD. */
        0x38400020, 0x78000020, 0x38400820 /* Unscaled/unprivileged. */
    };
    a64_insn_t instruction, snapshot;
    err_t error;
    memset(&instruction, 0xa5, sizeof(instruction));
    memcpy(&snapshot, &instruction, sizeof(snapshot));
    for (size_t index = 0; index < sizeof(words) / sizeof(words[0]); index++) {
        err_clear(&error);
        assert(a64_decode(words[index], 0, &instruction, &error) == FAILURE);
        assert(error.code == ERR_UNSUPP);
        assert(memcmp(&instruction, &snapshot, sizeof(instruction)) == 0);
        assert(a64_decode(words[index], 0, &instruction, NULL) == FAILURE);
        assert(memcmp(&instruction, &snapshot, sizeof(instruction)) == 0);
    }
}

/**
 * Format caller-built narrow memory without deriving expectations from recipes.
 */
static void test_constructed_format(void) {
    a64_insn_t instruction = {
        .opcode = A64_OPCODE_LDRH, .operand_count = 2,
        .operands = {
            {.kind = A64_OPERAND_REGISTER,
             .value.reg = {.number = 31, .width = 32, .kind = A64_REG_ZERO}},
            {.kind = A64_OPERAND_MEMORY, .value.memory = {
                .base = {.number = 31, .width = 64, .kind = A64_REG_SP},
                .base_access = A64_ACCESS_READ, .access_width = 16, .mode = A64_MEMORY_OFFSET,
                .offset = {.kind = A64_MEMORY_OFFSET_IMMEDIATE, .value.immediate = 8190}}}
        }
    };
    FILE *out = tmpfile();
    char text[80];
    assert(out != NULL);
    assert(a64_fprint_insn(out, &instruction, NULL) == SUCCESS);
    rewind(out);
    assert(fgets(text, sizeof(text), out) != NULL);
    assert(strcmp(text, "ldrh wzr, [sp, #0x1ffe]\n") == 0);
    assert(fclose(out) == 0);
}

/**
 * Run unsigned narrow memory contracts and independent formatting checks.
 *
 * @return Zero after all assertions pass.
 */
int main(void) {
    test_fields();
    test_neighbors();
    test_constructed_format();
    puts("A64 narrow unsigned memory tests: PASSED");
    return 0;
}

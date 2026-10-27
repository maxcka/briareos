/* Logical shifted registers: local Arm reference AND/ANDS pages 33/35. */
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
    bool flags;
} logical_variant_t;

static const logical_variant_t variants[] = {
    {0x0a000000, A64_OPCODE_AND, A64_ENCODING_AND_SHIFTED_REGISTER, false},
    {0x2a000000, A64_OPCODE_ORR, A64_ENCODING_ORR_SHIFTED_REGISTER, false},
    {0x4a000000, A64_OPCODE_EOR, A64_ENCODING_EOR_SHIFTED_REGISTER, false},
    {0x6a000000, A64_OPCODE_ANDS, A64_ENCODING_ANDS_SHIFTED_REGISTER, true},
    {0x0a200000, A64_OPCODE_BIC, A64_ENCODING_BIC_SHIFTED_REGISTER, false},
    {0x2a200000, A64_OPCODE_ORN, A64_ENCODING_ORN_SHIFTED_REGISTER, false},
    {0x4a200000, A64_OPCODE_EON, A64_ENCODING_EON_SHIFTED_REGISTER, false},
    {0x6a200000, A64_OPCODE_BICS, A64_ENCODING_BICS_SHIFTED_REGISTER, true}
};

/**
 * Check a logical word against explicit architectural operand expectations.
 *
 * @param variant Base operation and flag effect; inversion belongs to opcode.
 * @param width Register width in bits, either 32 or 64.
 * @param shift Architectural two-bit LSL/LSR/ASR/ROR selector.
 * @param amount Shift in bits; amounts >= width are recognized-unallocated.
 * @param rd Destination register number, with 31 always ZR.
 * @param rn First source register number, with 31 always ZR.
 * @param rm Shifted source register number, with 31 always ZR.
 */
static void check_logical(const logical_variant_t *variant, uint8_t width,
                          uint32_t shift, uint32_t amount,
                          uint32_t rd, uint32_t rn, uint32_t rm) {
    uint32_t word = variant->word | (width == 64 ? UINT32_C(0x80000000) : 0) |
                    (shift << 22) | (rm << 16) | (amount << 10) | (rn << 5) | rd;
    a64_insn_t instruction, snapshot;
    err_t error;
    err_clear(&error);
    if (amount >= width) {
        memset(&instruction, 0xa5, sizeof(instruction));
        memcpy(&snapshot, &instruction, sizeof(snapshot));
        assert(a64_decode(word, 0, &instruction, &error) == FAILURE);
        assert(error.code == ERR_A64_UNALLOCATED);
        assert(memcmp(&instruction, &snapshot, sizeof(instruction)) == 0);
        assert(a64_decode(word, 0, &instruction, NULL) == FAILURE);
        assert(memcmp(&instruction, &snapshot, sizeof(instruction)) == 0);
        return;
    }
    assert(a64_decode(word, 0x4000, &instruction, &error) == SUCCESS);
    assert(error.code == ERR_SUCCESS);
    assert(instruction.raw == word && instruction.address == 0x4000);
    assert(instruction.opcode == variant->opcode && instruction.encoding == variant->encoding);
    assert(instruction.attributes == (variant->flags ? A64_ATTR_SETS_FLAGS : A64_ATTR_NONE));
    assert(instruction.operand_count == 3);
    for (size_t index = 0; index < 3; index++) {
        const a64_operand_t *operand = &instruction.operands[index];
        uint32_t number = index == 0 ? rd : (index == 1 ? rn : rm);
        assert(operand->kind == (index == 2 ? A64_OPERAND_SHIFTED_REGISTER : A64_OPERAND_REGISTER));
        assert(operand->access == (index == 0 ? A64_ACCESS_WRITE : A64_ACCESS_READ));
        const a64_reg_t *reg = index == 2 ? &operand->value.shifted_reg.reg : &operand->value.reg;
        assert(reg->number == number && reg->width == width);
        assert(reg->kind == (number == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
    }
    assert(instruction.operands[2].value.shifted_reg.shift == (a64_shift_t)shift);
    assert(instruction.operands[2].value.shifted_reg.amount == amount);
}

/**
 * Cover every shift/amount and all register triples at two modifier boundaries.
 */
static void test_fields(void) {
    static const uint32_t triples[][3] = {{0, 1, 2}, {30, 29, 28}, {31, 0, 31},
                                        {0, 31, 1}, {31, 31, 31}, {5, 5, 5}};
    for (size_t variant = 0; variant < sizeof(variants) / sizeof(variants[0]); variant++) {
        for (uint8_t width = 32; width <= 64; width += 32) {
            for (uint32_t shift = 0; shift < 4; shift++) {
                for (uint32_t amount = 0; amount < 64; amount++) {
                    for (size_t index = 0; index < sizeof(triples) / sizeof(triples[0]); index++)
                        check_logical(&variants[variant], width, shift, amount,
                                      triples[index][0], triples[index][1], triples[index][2]);
                }
            }
            for (uint32_t rd = 0; rd < 32; rd++) {
                for (uint32_t rn = 0; rn < 32; rn++) {
                    for (uint32_t rm = 0; rm < 32; rm++) {
                        check_logical(&variants[variant], width, 0, 0, rd, rn, rm);
                        check_logical(&variants[variant], width, 3, width - 1, rd, rn, rm);
                    }
                }
            }
            a64_insn_t instruction;
            uint32_t word = variants[variant].word | (width == 64 ? UINT32_C(0x80000000) : 0);
            assert(a64_decode(word, 0, &instruction, NULL) == SUCCESS);
        }
    }
}

/**
 * Preserve unsupported SIMD neighbors alongside the scalar logical family.
 */
static void test_neighbors(void) {
    static const uint32_t words[] = {0x4e221c20};
    a64_insn_t instruction, snapshot;
    err_t error;
    memset(&instruction, 0xa5, sizeof(instruction));
    memcpy(&snapshot, &instruction, sizeof(snapshot));
    for (size_t index = 0; index < sizeof(words) / sizeof(words[0]); index++) {
        err_clear(&error);
        assert(a64_decode(words[index], 0, &instruction, &error) == FAILURE);
        assert(error.code == ERR_UNSUPP);
        assert(memcmp(&instruction, &snapshot, sizeof(instruction)) == 0);
    }
}

/**
 * Check caller-built ROR and base ORR identity when MOV would be an alias.
 */
static void test_constructed_format(void) {
    a64_insn_t instruction = {
        .opcode = A64_OPCODE_ORR, .operand_count = 3,
        .operands = {
            {.kind = A64_OPERAND_REGISTER, .value.reg = {0, 64, A64_REG_GENERAL}},
            {.kind = A64_OPERAND_REGISTER, .value.reg = {31, 64, A64_REG_ZERO}},
            {.kind = A64_OPERAND_SHIFTED_REGISTER, .value.shifted_reg = {
                .reg = {2, 64, A64_REG_GENERAL}, .shift = A64_SHIFT_ROR, .amount = 63}}
        }
    };
    FILE *out = tmpfile();
    char text[80];
    assert(out != NULL);
    assert(a64_fprint_insn(out, &instruction, NULL) == SUCCESS);
    rewind(out);
    assert(fgets(text, sizeof(text), out) != NULL);
    assert(strcmp(text, "orr x0, xzr, x2, ror #63\n") == 0);
    instruction.operands[2].value.shifted_reg.amount = 64;
    assert(a64_fprint_insn(out, &instruction, NULL) == FAILURE);
    assert(fclose(out) == 0);
}

/**
 * Run logical-register operation/shift, validity, role, and string checks.
 *
 * @return Zero after all assertions pass.
 */
int main(void) {
    test_fields();
    test_neighbors();
    test_constructed_format();
    puts("A64 logical shifted-register tests: PASSED");
    return 0;
}

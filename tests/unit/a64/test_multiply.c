/* Local Arm MADD/MSUB pages 546/565: four operands, all W or all X. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/a64.h"

typedef struct {
    uint32_t word;
    a64_opcode_t opcode;
    a64_encoding_t encoding;
} multiply_variant_t;

static const multiply_variant_t variants[] = {
    {0x1b000000, A64_OPCODE_MADD, A64_ENCODING_MADD},
    {0x1b008000, A64_OPCODE_MSUB, A64_ENCODING_MSUB}
};

/**
 * Verify the four register roles and operation without evaluating a product.
 *
 * @param variant Base operation: MADD adds the product to Ra; MSUB subtracts it.
 * @param sf Width selector, shared by all four registers.
 * @param rd Destination register number; 31 means ZR.
 * @param rn Multiplicand register number; 31 means ZR.
 * @param rm Multiplier register number; 31 means ZR.
 * @param ra Addend/minuend register number; 31 means ZR, even for alias cases.
 */
static void check_multiply(const multiply_variant_t *variant, unsigned int sf,
                            unsigned int rd, unsigned int rn,
                            unsigned int rm, unsigned int ra) {
    uint32_t word = variant->word | (sf << 31) | (rm << 16) |
                    (ra << 10) | (rn << 5) | rd;
    a64_insn_t instruction;
    err_t error;
    err_clear(&error);
    assert(a64_decode(word, 0x4000, &instruction, &error) == SUCCESS);
    assert(error.code == ERR_SUCCESS);
    assert(instruction.raw == word && instruction.address == 0x4000);
    assert(instruction.opcode == variant->opcode && instruction.encoding == variant->encoding);
    assert(instruction.attributes == A64_ATTR_NONE && instruction.operand_count == 4);
    const unsigned int numbers[] = {rd, rn, rm, ra};
    for (unsigned int index = 0; index < 4; index++) {
        const a64_operand_t *operand = &instruction.operands[index];
        assert(operand->kind == A64_OPERAND_REGISTER);
        assert(operand->access == (index == 0 ? A64_ACCESS_WRITE : A64_ACCESS_READ));
        assert(operand->value.reg.number == numbers[index]);
        assert(operand->value.reg.width == (sf ? 64 : 32));
        assert(operand->value.reg.kind == (numbers[index] == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
    }
}

/**
 * Exhaust every 32^4 register tuple in both widths and operations.
 *
 * All overlaps are legal. This pins the independent Ra field at 14:10 and
 * retains destination-write access even when a separate read operand aliases it.
 */
static void test_registers(void) {
    for (size_t variant = 0; variant < sizeof(variants) / sizeof(variants[0]); variant++) {
        for (unsigned int sf = 0; sf < 2; sf++) {
            for (unsigned int rd = 0; rd < 32; rd++) {
                for (unsigned int rn = 0; rn < 32; rn++) {
                    for (unsigned int rm = 0; rm < 32; rm++) {
                        for (unsigned int ra = 0; ra < 32; ra++)
                            check_multiply(&variants[variant], sf, rd, rn, rm, ra);
                    }
                }
            }
            a64_insn_t instruction;
            assert(a64_decode(variants[variant].word | (sf << 31), 0, &instruction, NULL) == SUCCESS);
        }
    }
}

/**
 * Keep base MADD/MSUB with a zero addend and reject signed long/high/reserved neighbors.
 */
static void test_format_and_neighbors(void) {
    a64_insn_t instruction = {
        .opcode = A64_OPCODE_MSUB, .operand_count = 4,
        .operands = {
            {.kind = A64_OPERAND_REGISTER, .value.reg = {0, 64, A64_REG_GENERAL}},
            {.kind = A64_OPERAND_REGISTER, .value.reg = {1, 64, A64_REG_GENERAL}},
            {.kind = A64_OPERAND_REGISTER, .value.reg = {2, 64, A64_REG_GENERAL}},
            {.kind = A64_OPERAND_REGISTER, .value.reg = {31, 64, A64_REG_ZERO}}
        }
    };
    FILE *out = tmpfile();
    char text[96];
    assert(out != NULL);
    assert(a64_fprint_insn(out, &instruction, NULL) == SUCCESS);
    rewind(out);
    assert(fgets(text, sizeof(text), out) != NULL);
    assert(strcmp(text, "msub x0, x1, x2, xzr\n") == 0);
    assert(fclose(out) == 0);
    const uint32_t words[] = {0x9b208000, 0x9b400000, 0x3b000000};
    a64_insn_t snapshot;
    memset(&instruction, 0xa5, sizeof(instruction));
    memcpy(&snapshot, &instruction, sizeof(snapshot));
    for (size_t index = 0; index < sizeof(words) / sizeof(words[0]); index++) {
        err_t error;
        err_clear(&error);
        assert(a64_decode(words[index], 0, &instruction, &error) == FAILURE);
        assert(error.code == ERR_UNSUPP);
        assert(memcmp(&instruction, &snapshot, sizeof(instruction)) == 0);
        assert(a64_decode(words[index], 0, &instruction, NULL) == FAILURE);
        assert(memcmp(&instruction, &snapshot, sizeof(instruction)) == 0);
    }
}

/**
 * Verify multiply-accumulate identities, operand order, overlap, and base text.
 *
 * @return Zero after all assertions pass.
 */
int main(void) {
    test_registers();
    test_format_and_neighbors();
    puts("A64 MADD/MSUB tests: PASSED");
    return 0;
}

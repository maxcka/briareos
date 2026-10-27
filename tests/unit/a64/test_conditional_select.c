/* Local Arm CSEL/CSINC pages 325/331: condition selects, not branches. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/a64.h"

typedef struct {
    uint32_t word;
    a64_opcode_t opcode;
    a64_encoding_t encoding;
} select_variant_t;

static const select_variant_t variants[] = {
    {0x1a800000, A64_OPCODE_CSEL, A64_ENCODING_CSEL},
    {0x1a800400, A64_OPCODE_CSINC, A64_ENCODING_CSINC}
};

/**
 * Check source order, width, ZR/access roles, and the unmodified condition.
 *
 * @param variant Expected base operation, including CSINC's false-path increment.
 * @param sf W/X width selector.
 * @param condition Encoded condition, including permitted AL/NV values.
 * @param rd Destination register number; 31 means ZR.
 * @param rn First source register number; 31 means ZR.
 * @param rm Second source register number; 31 means ZR.
 */
static void check_select(const select_variant_t *variant, unsigned int sf,
                          unsigned int condition, unsigned int rd,
                          unsigned int rn, unsigned int rm) {
    uint32_t word = variant->word | (sf << 31) | (rm << 16) |
                    (condition << 12) | (rn << 5) | rd;
    a64_insn_t instruction;
    err_t error;
    err_clear(&error);
    assert(a64_decode(word, 0x4000, &instruction, &error) == SUCCESS);
    assert(error.code == ERR_SUCCESS);
    assert(instruction.raw == word && instruction.address == 0x4000);
    assert(instruction.opcode == variant->opcode && instruction.encoding == variant->encoding);
    assert(instruction.attributes == A64_ATTR_NONE && instruction.operand_count == 4);
    const unsigned int numbers[] = {rd, rn, rm};
    for (unsigned int index = 0; index < 3; index++) {
        const a64_operand_t *operand = &instruction.operands[index];
        assert(operand->kind == A64_OPERAND_REGISTER);
        assert(operand->access == (index == 0 ? A64_ACCESS_WRITE : A64_ACCESS_READ));
        assert(operand->value.reg.number == numbers[index]);
        assert(operand->value.reg.width == (sf ? 64 : 32));
        assert(operand->value.reg.kind == (numbers[index] == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
    }
    assert(instruction.operands[3].kind == A64_OPERAND_CONDITION);
    assert(instruction.operands[3].access == A64_ACCESS_READ);
    assert(instruction.operands[3].value.condition == (a64_condition_t)condition);
}

/**
 * Cover all conditions and register triples, including overlapping/ZR sources.
 */
static void test_fields(void) {
    const unsigned int triples[][3] = {{0, 1, 2}, {30, 29, 28}, {0, 31, 31},
                                       {31, 0, 31}, {31, 31, 31}, {5, 5, 5}};
    for (size_t variant = 0; variant < sizeof(variants) / sizeof(variants[0]); variant++) {
        for (unsigned int sf = 0; sf < 2; sf++) {
            for (unsigned int condition = 0; condition < 16; condition++) {
                for (size_t index = 0; index < sizeof(triples) / sizeof(triples[0]); index++)
                    check_select(&variants[variant], sf, condition,
                                  triples[index][0], triples[index][1], triples[index][2]);
            }
            for (unsigned int rd = 0; rd < 32; rd++) {
                for (unsigned int rn = 0; rn < 32; rn++) {
                    for (unsigned int rm = 0; rm < 32; rm++) {
                        check_select(&variants[variant], sf, 0, rd, rn, rm);
                        check_select(&variants[variant], sf, 15, rd, rn, rm);
                    }
                }
            }
            a64_insn_t instruction;
            assert(a64_decode(variants[variant].word | (sf << 31), 0, &instruction, NULL) == SUCCESS);
        }
    }
}

/**
 * Preserve base CSINC when CSET is an alias and reject malformed conditions.
 */
static void test_format_and_neighbors(void) {
    a64_insn_t instruction = {
        .opcode = A64_OPCODE_CSINC, .operand_count = 4,
        .operands = {
            {.kind = A64_OPERAND_REGISTER, .value.reg = {0, 32, A64_REG_GENERAL}},
            {.kind = A64_OPERAND_REGISTER, .value.reg = {31, 32, A64_REG_ZERO}},
            {.kind = A64_OPERAND_REGISTER, .value.reg = {31, 32, A64_REG_ZERO}},
            {.kind = A64_OPERAND_CONDITION, .value.condition = A64_CONDITION_NE}
        }
    };
    FILE *out = tmpfile();
    char text[96];
    err_t error;
    assert(out != NULL);
    assert(a64_fprint_insn(out, &instruction, NULL) == SUCCESS);
    rewind(out);
    assert(fgets(text, sizeof(text), out) != NULL);
    assert(strcmp(text, "csinc w0, wzr, wzr, ne\n") == 0);
    instruction.operands[3].value.condition = (a64_condition_t)16;
    err_clear(&error);
    assert(a64_fprint_insn(out, &instruction, &error) == FAILURE);
    assert(error.code == ERR_BAD_INPUT);
    assert(fclose(out) == 0);
    const uint32_t words[] = {0x5a800000, 0x5a800400, 0x3a800000, 0x1a800800};
    a64_insn_t snapshot;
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
 * Verify selects as structured register/condition operations without execution.
 *
 * @return Zero after all assertions pass.
 */
int main(void) {
    test_fields();
    test_format_and_neighbors();
    puts("A64 conditional-select tests: PASSED");
    return 0;
}

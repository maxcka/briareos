/* Arithmetic source extensions follow local Arm ADD/ADDS/SUB/SUBS references. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/a64.h"
#include "a64/internal/a64.h"

_Static_assert(A64_OPERAND_BITMASK_IMMEDIATE == 9, "preserve existing operand tags");
_Static_assert(A64_OPERAND_EXTENDED_REGISTER == 10, "append arithmetic extension tag");

typedef struct {
    uint32_t word;
    a64_opcode_t opcode;
    bool flags;
    a64_encoding_t encodings[8];
} extended_variant_t;

static const extended_variant_t variants[] = {
    {0x0b200000, A64_OPCODE_ADD, false, {
        A64_ENCODING_ADD_EXTENDED_REGISTER_UXTB, A64_ENCODING_ADD_EXTENDED_REGISTER_UXTH,
        A64_ENCODING_ADD_EXTENDED_REGISTER_UXTW, A64_ENCODING_ADD_EXTENDED_REGISTER_UXTX,
        A64_ENCODING_ADD_EXTENDED_REGISTER_SXTB, A64_ENCODING_ADD_EXTENDED_REGISTER_SXTH,
        A64_ENCODING_ADD_EXTENDED_REGISTER_SXTW, A64_ENCODING_ADD_EXTENDED_REGISTER_SXTX}},
    {0x2b200000, A64_OPCODE_ADDS, true, {
        A64_ENCODING_ADDS_EXTENDED_REGISTER_UXTB, A64_ENCODING_ADDS_EXTENDED_REGISTER_UXTH,
        A64_ENCODING_ADDS_EXTENDED_REGISTER_UXTW, A64_ENCODING_ADDS_EXTENDED_REGISTER_UXTX,
        A64_ENCODING_ADDS_EXTENDED_REGISTER_SXTB, A64_ENCODING_ADDS_EXTENDED_REGISTER_SXTH,
        A64_ENCODING_ADDS_EXTENDED_REGISTER_SXTW, A64_ENCODING_ADDS_EXTENDED_REGISTER_SXTX}},
    {0x4b200000, A64_OPCODE_SUB, false, {
        A64_ENCODING_SUB_EXTENDED_REGISTER_UXTB, A64_ENCODING_SUB_EXTENDED_REGISTER_UXTH,
        A64_ENCODING_SUB_EXTENDED_REGISTER_UXTW, A64_ENCODING_SUB_EXTENDED_REGISTER_UXTX,
        A64_ENCODING_SUB_EXTENDED_REGISTER_SXTB, A64_ENCODING_SUB_EXTENDED_REGISTER_SXTH,
        A64_ENCODING_SUB_EXTENDED_REGISTER_SXTW, A64_ENCODING_SUB_EXTENDED_REGISTER_SXTX}},
    {0x6b200000, A64_OPCODE_SUBS, true, {
        A64_ENCODING_SUBS_EXTENDED_REGISTER_UXTB, A64_ENCODING_SUBS_EXTENDED_REGISTER_UXTH,
        A64_ENCODING_SUBS_EXTENDED_REGISTER_UXTW, A64_ENCODING_SUBS_EXTENDED_REGISTER_UXTX,
        A64_ENCODING_SUBS_EXTENDED_REGISTER_SXTB, A64_ENCODING_SUBS_EXTENDED_REGISTER_SXTH,
        A64_ENCODING_SUBS_EXTENDED_REGISTER_SXTW, A64_ENCODING_SUBS_EXTENDED_REGISTER_SXTX}}
};

/**
 * Check one arithmetic extension's widths, roles, shift and validity.
 *
 * @param variant Expected operation, flags, and per-extension encoding IDs.
 * @param sf W/X destination/base width selector.
 * @param option Architectural extension selector, 0..7.
 * @param amount Encoded left-shift bit count; 5..7 are reserved.
 * @param rd Destination number, with SP/ZR meaning selected by operation.
 * @param rn First source number, with 31 meaning SP.
 * @param rm Extended source number, with 31 meaning ZR.
 */
static void check_extended(const extended_variant_t *variant, unsigned int sf,
                            unsigned int option, unsigned int amount,
                            unsigned int rd, unsigned int rn, unsigned int rm) {
    uint32_t word = variant->word | (sf << 31) | (rm << 16) |
                    (option << 13) | (amount << 10) | (rn << 5) | rd;
    unsigned int width = sf ? 64 : 32;
    a64_insn_t instruction, snapshot;
    err_t error;
    err_clear(&error);
    if (amount > 4) {
        memset(&instruction, 0xa5, sizeof(instruction));
        memcpy(&snapshot, &instruction, sizeof(snapshot));
        assert(a64_decode(word, 0x4000, &instruction, &error) == FAILURE);
        assert(error.code == ERR_A64_UNALLOCATED);
        assert(memcmp(&instruction, &snapshot, sizeof(instruction)) == 0);
        assert(a64_decode(word, 0x4000, &instruction, NULL) == FAILURE);
        assert(memcmp(&instruction, &snapshot, sizeof(instruction)) == 0);
        return;
    }
    assert(a64_decode(word, 0x4000, &instruction, &error) == SUCCESS);
    assert(error.code == ERR_SUCCESS);
    assert(instruction.raw == word && instruction.address == 0x4000);
    assert(instruction.opcode == variant->opcode && instruction.encoding == variant->encodings[option]);
    assert(instruction.attributes == (variant->flags ? A64_ATTR_SETS_FLAGS : A64_ATTR_NONE));
    assert(instruction.operand_count == 3);
    for (size_t index = 0; index < 2; index++) {
        const a64_operand_t *operand = &instruction.operands[index];
        unsigned int number = index == 0 ? rd : rn;
        a64_reg_kind_t special = index == 0 && variant->flags ? A64_REG_ZERO : A64_REG_SP;
        assert(operand->kind == A64_OPERAND_REGISTER);
        assert(operand->access == (index == 0 ? A64_ACCESS_WRITE : A64_ACCESS_READ));
        assert(operand->value.reg.number == number && operand->value.reg.width == width);
        assert(operand->value.reg.kind == (number == 31 ? special : A64_REG_GENERAL));
    }
    const a64_operand_t *source = &instruction.operands[2];
    assert(source->kind == A64_OPERAND_EXTENDED_REGISTER && source->access == A64_ACCESS_READ);
    assert(source->value.extended_reg.reg.number == rm);
    assert(source->value.extended_reg.reg.width == (sf && (option == 3 || option == 7) ? 64 : 32));
    assert(source->value.extended_reg.reg.kind == (rm == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
    assert(source->value.extended_reg.extend == (a64_register_extend_t)option);
    assert(source->value.extended_reg.amount == amount);
}

/**
 * Cover every extension/amount/width and register roles, including overlap.
 */
static void test_fields(void) {
    const unsigned int triples[][3] = {{0, 1, 2}, {30, 29, 28}, {31, 0, 31},
                                       {0, 31, 1}, {31, 31, 31}, {5, 5, 5}};
    for (size_t variant = 0; variant < sizeof(variants) / sizeof(variants[0]); variant++) {
        for (unsigned int sf = 0; sf < 2; sf++) {
            for (unsigned int option = 0; option < 8; option++) {
                for (unsigned int amount = 0; amount < 8; amount++) {
                    for (size_t index = 0; index < sizeof(triples) / sizeof(triples[0]); index++)
                        check_extended(&variants[variant], sf, option, amount,
                                        triples[index][0], triples[index][1], triples[index][2]);
                }
            }
            for (unsigned int rd = 0; rd < 32; rd++) {
                for (unsigned int rn = 0; rn < 32; rn++) {
                    for (unsigned int rm = 0; rm < 32; rm++) {
                        check_extended(&variants[variant], sf, 3, 0, rd, rn, rm);
                        check_extended(&variants[variant], sf, 3, 4, rd, rn, rm);
                    }
                }
            }
            a64_insn_t instruction;
            assert(a64_decode(variants[variant].word | (sf << 31), 0, &instruction, NULL) == SUCCESS);
        }
    }
}

/**
 * Format caller-owned operands and compare the complete output string.
 *
 * @param instruction Read-only public instruction model.
 * @param expected Exact text, including newline.
 */
static void assert_text(const a64_insn_t *instruction, const char *expected) {
    FILE *out = tmpfile();
    char text[100];
    assert(out != NULL);
    assert(a64_fprint_insn(out, instruction, NULL) == SUCCESS);
    rewind(out);
    assert(fgets(text, sizeof(text), out) != NULL);
    assert(strcmp(text, expected) == 0);
    assert(fclose(out) == 0);
}

/**
 * Preserve extension identity while choosing only the preferred SP-context LSL.
 */
static void test_format(void) {
    a64_insn_t instruction = {
        .opcode = A64_OPCODE_ADD, .operand_count = 3,
        .operands = {
            {.kind = A64_OPERAND_REGISTER, .value.reg = {31, 64, A64_REG_SP}},
            {.kind = A64_OPERAND_REGISTER, .value.reg = {31, 64, A64_REG_SP}},
            {.kind = A64_OPERAND_EXTENDED_REGISTER, .value.extended_reg = {
                .reg = {2, 64, A64_REG_GENERAL}, .extend = A64_REGISTER_EXTEND_UXTX, .amount = 0}}
        }
    };
    assert_text(&instruction, "add sp, sp, x2\n");
    instruction.operands[2].value.extended_reg.amount = 4;
    assert_text(&instruction, "add sp, sp, x2, lsl #4\n");
    instruction.operands[0].value.reg = (a64_reg_t){0, 64, A64_REG_GENERAL};
    instruction.operands[1].value.reg = (a64_reg_t){1, 64, A64_REG_GENERAL};
    assert_text(&instruction, "add x0, x1, x2, uxtx #4\n");
    instruction.opcode = A64_OPCODE_ADDS;
    instruction.operands[0].value.reg = (a64_reg_t){31, 64, A64_REG_ZERO};
    assert_text(&instruction, "adds xzr, x1, x2, uxtx #4\n");
    FILE *out = tmpfile();
    assert(out != NULL);
    instruction.operands[2].value.extended_reg.amount = 5;
    assert(a64_fprint_insn(out, &instruction, NULL) == FAILURE);
    instruction.operands[2].value.extended_reg.amount = 0;
    instruction.operands[2].value.extended_reg.extend = (a64_register_extend_t)8;
    assert(a64_fprint_insn(out, &instruction, NULL) == FAILURE);
    instruction.operands[2].value.extended_reg.extend = A64_REGISTER_EXTEND_UXTX;
    instruction.operands[2].value.extended_reg.reg = (a64_reg_t){31, 64, A64_REG_SP};
    assert(a64_fprint_insn(out, &instruction, NULL) == FAILURE);
    assert(fclose(out) == 0);
}

/**
 * Reject malformed metadata and retain old shifted arithmetic and neighbors.
 */
static void test_metadata_and_neighbors(void) {
    const a64_operand_desc_t valid = {
        .kind = A64_OPERAND_EXTENDED_REGISTER, .access = A64_ACCESS_READ,
        .data.extended_reg = {.reg = {16, 5, A64_WIDTH_32, A64_REG31_ZERO},
            .extend = A64_REGISTER_EXTEND_SXTW, .amount_lsb = 10, .amount_width = 3}
    };
    a64_operand_desc_t operand = valid;
    a64_decode_desc_t descriptor = {
        .mask = 0x7fe0e000, .value = 0x0b20c000, .opcode = A64_OPCODE_ADD,
        .encoding = A64_ENCODING_ADD_EXTENDED_REGISTER_SXTW,
        .operand_descs = &operand, .operand_count = 1
    };
    a64_decode_node_t node = {
        .mask = 0x7fe0e000, .value = 0x0b20c000, .kind = A64_DECODE_NODE_LEAF,
        .data.leaf = {.descriptors = &descriptor, .descriptor_count = 1}
    };
    assert(a64_validate_decode_nodes(&node, 1, NULL) == SUCCESS);
    for (unsigned int index = 0; index < 9; index++) {
        operand = valid;
        switch (index) {
            case 0: operand.access = A64_ACCESS_WRITE; break;
            case 1: operand.data.extended_reg.extend = (a64_register_extend_t)8; break;
            case 2: operand.data.extended_reg.reg.width_rule = A64_WIDTH_NONE; break;
            case 3: operand.data.extended_reg.reg.reg31_rule = A64_REG31_SP; break;
            case 4: operand.data.extended_reg.amount_width = 2; break;
            case 5: operand.data.extended_reg.amount_lsb = 30; break;
            case 6: operand.data.extended_reg.amount_lsb = 16; break;
            case 7: operand.data.extended_reg.reg.width_rule = A64_WIDTH_FROM_SF;
                    operand.data.extended_reg.amount_lsb = 29; break;
            case 8: operand.data.extended_reg.amount_lsb = 13; break;
        }
        err_t error;
        err_clear(&error);
        assert(a64_validate_decode_nodes(&node, 1, &error) == FAILURE);
        assert(error.code == ERR_INTERNAL);
        assert(a64_validate_decode_nodes(&node, 1, NULL) == FAILURE);
    }
    uint32_t used = 0x1234;
    assert(a64_validate_extended_register_desc(NULL, &used, NULL) == FAILURE && used == 0x1234);
    assert(a64_validate_extended_register_desc(&valid.data.extended_reg, NULL, NULL) == FAILURE);
    a64_insn_t instruction, snapshot;
    assert(a64_decode(0x0b000000, 0, &instruction, NULL) == SUCCESS);
    assert(instruction.encoding == A64_ENCODING_ADD_SHIFTED_REGISTER);
    memset(&instruction, 0xa5, sizeof(instruction));
    memcpy(&snapshot, &instruction, sizeof(snapshot));
    err_t error;
    err_clear(&error);
    assert(a64_decode(0x0b600000, 0, &instruction, &error) == FAILURE);
    assert(error.code == ERR_UNSUPP);
    assert(memcmp(&instruction, &snapshot, sizeof(instruction)) == 0);
}

/**
 * Verify arithmetic extensions without reading or evaluating source registers.
 *
 * @return Zero after all assertions pass.
 */
int main(void) {
    test_fields();
    test_format();
    test_metadata_and_neighbors();
    puts("A64 extended arithmetic tests: PASSED");
    return 0;
}

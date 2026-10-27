#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/internal/a64.h"

/**
 * Check every imm16 at every valid lane/width, plus every Rd at boundary values.
 */
static void test_move_wide_values(void) {
    static const struct {
        uint32_t word;
        a64_opcode_t opcode;
        a64_encoding_t encoding;
        a64_access_t access;
    } operations[] = {
        {0x52800000, A64_OPCODE_MOVZ, A64_ENCODING_MOVZ_IMMEDIATE, A64_ACCESS_WRITE},
        {0x12800000, A64_OPCODE_MOVN, A64_ENCODING_MOVN_IMMEDIATE, A64_ACCESS_WRITE},
        {0x72800000, A64_OPCODE_MOVK, A64_ENCODING_MOVK_IMMEDIATE, A64_ACCESS_READ_WRITE}
    };
    a64_insn_t insn;
    a64_insn_t before;
    err_t err;

    for (size_t op = 0; op < sizeof(operations) / sizeof(operations[0]); op++) {
        for (unsigned int sf = 0; sf < 2; sf++) {
            for (unsigned int lane = 0; lane < 4; lane++) {
                uint32_t base = operations[op].word | (sf << 31) | (lane << 21);
                if (sf == 0 && lane >= 2) {
                    memset(&insn, 0xa5, sizeof(insn));
                    memcpy(&before, &insn, sizeof(before));
                    err_clear(&err);
                    assert(a64_decode(base, 0, &insn, &err) == FAILURE);
                    assert(err.code == ERR_A64_UNALLOCATED);
                    assert(memcmp(&insn, &before, sizeof(insn)) == 0);
                    assert(a64_decode(base | 0x1fffffU, 0, &insn, NULL) == FAILURE);
                    assert(memcmp(&insn, &before, sizeof(insn)) == 0);
                    continue;
                }
                for (uint32_t immediate = 0; immediate <= 0xffff; immediate++) {
                    /* Every Rd is visited across the exhaustive literal sweep. */
                    unsigned int rd = immediate & 31U;
                    uint32_t word = base | (immediate << 5) | rd;
                    assert(a64_decode(word, 0x4000, &insn, NULL) == SUCCESS);
                    assert(insn.raw == word && insn.address == 0x4000);
                    assert(insn.opcode == operations[op].opcode);
                    assert(insn.encoding == operations[op].encoding);
                    assert(insn.attributes == A64_ATTR_NONE);
                    assert(insn.operand_count == 2);
                    assert(insn.operands[0].kind == A64_OPERAND_REGISTER);
                    assert(insn.operands[0].access == operations[op].access);
                    assert(insn.operands[0].value.reg.number == rd);
                    assert(insn.operands[0].value.reg.width == (sf ? 64 : 32));
                    assert(insn.operands[0].value.reg.kind ==
                           (rd == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
                    assert(insn.operands[1].kind == A64_OPERAND_SHIFTED_IMMEDIATE);
                    assert(insn.operands[1].access == A64_ACCESS_READ);
                    assert(insn.operands[1].value.shifted_imm.immediate == immediate);
                    assert(insn.operands[1].value.shifted_imm.shift == lane * 16);
                }
                /* Vary Rd independently of the literal at both imm16 limits. */
                for (unsigned int rd = 0; rd < 32; rd++) {
                    for (unsigned int limit = 0; limit < 2; limit++) {
                        uint32_t immediate = limit ? 0xffff : 0;
                        assert(a64_decode(base | (immediate << 5) | rd,
                                          0, &insn, NULL) == SUCCESS);
                        assert(insn.operands[0].value.reg.number == rd);
                        assert(insn.operands[0].value.reg.kind ==
                               (rd == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
                        assert(insn.operands[1].value.shifted_imm.immediate == immediate);
                        assert(insn.operands[1].value.shifted_imm.shift == lane * 16);
                    }
                }
            }
        }
    }
    memset(&insn, 0xa5, sizeof(insn));
    memcpy(&before, &insn, sizeof(before));
    /* opc=01 is outside the three supported move-wide operations. */
    err_clear(&err);
    assert(a64_decode(0x32800000, 0, &insn, &err) == FAILURE);
    assert(err.code == ERR_UNSUPP);
    assert(memcmp(&insn, &before, sizeof(insn)) == 0);
}

/**
 * Keep literal, shift, and base mnemonic explicit, including zero/high lanes.
 */
static void test_move_wide_formatting(void) {
    static const struct {
        a64_opcode_t opcode;
        unsigned int width;
        uint32_t immediate;
        uint8_t shift;
        const char *text;
    } cases[] = {
        {A64_OPCODE_MOVZ, 64, 0, 48, "movz x0, #0x0, lsl #48\n"},
        {A64_OPCODE_MOVN, 32, 0xffff, 0, "movn w0, #0xffff\n"},
        {A64_OPCODE_MOVK, 64, 0xffff, 48, "movk x0, #0xffff, lsl #48\n"}
    };
    a64_insn_t insn = {.operand_count = 2};
    char actual[128];
    FILE *out;
    err_t err;

    insn.operands[0].kind = A64_OPERAND_REGISTER;
    insn.operands[0].value.reg.kind = A64_REG_GENERAL;
    insn.operands[1].kind = A64_OPERAND_SHIFTED_IMMEDIATE;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        insn.opcode = cases[i].opcode;
        insn.operands[0].value.reg.width = cases[i].width;
        insn.operands[1].value.shifted_imm.immediate = cases[i].immediate;
        insn.operands[1].value.shifted_imm.shift = cases[i].shift;
        out = tmpfile();
        assert(out != NULL);
        assert(a64_fprint_insn(out, &insn, NULL) == SUCCESS);
        rewind(out);
        assert(fgets(actual, sizeof(actual), out) != NULL);
        assert(strcmp(actual, cases[i].text) == 0);
        assert(fclose(out) == 0);
    }
    out = tmpfile();
    assert(out != NULL);
    insn.operands[1].value.shifted_imm.shift = 64;
    err_clear(&err);
    assert(a64_fprint_insn(out, &insn, &err) == FAILURE);
    assert(err.code == ERR_BAD_INPUT);
    assert(fclose(out) == 0);
}

/**
 * Reject malformed shifted-immediate recipes, including fixed/overlapping bits.
 */
static void test_move_wide_metadata(void) {
    const a64_operand_desc_t valid = {
        .kind = A64_OPERAND_SHIFTED_IMMEDIATE, .access = A64_ACCESS_READ,
        .data.shifted_imm = {.immediate_lsb = 5, .immediate_width = 16,
                            .shift_lsb = 21, .shift_width = 2, .shift_scale = 16}
    };
    a64_operand_desc_t operand = valid;
    a64_decode_desc_t descriptor = {
        .mask = 0x7f800000, .value = 0x52800000,
        .opcode = A64_OPCODE_MOVZ, .encoding = A64_ENCODING_MOVZ_IMMEDIATE,
        .operand_descs = &operand, .operand_count = 1
    };
    a64_decode_node_t node = {
        .mask = 0x7f800000, .value = 0x52800000, .kind = A64_DECODE_NODE_LEAF,
        .data.leaf = {.descriptors = &descriptor, .descriptor_count = 1}
    };
    err_t err;

    assert(a64_validate_decode_nodes(&node, 1, NULL) == SUCCESS);
    operand.data.shifted_imm.shift_scale = 21;
    assert(a64_validate_decode_nodes(&node, 1, NULL) == SUCCESS);
    for (unsigned int i = 0; i < 9; i++) {
        operand = valid;
        switch (i) {
            case 0: operand.access = A64_ACCESS_WRITE; break;
            case 1: operand.data.shifted_imm.immediate_width = 0; break;
            case 2: operand.data.shifted_imm.immediate_width = 32; break;
            case 3: operand.data.shifted_imm.shift_width = 0; break;
            case 4: operand.data.shifted_imm.shift_width = 7; break;
            case 5: operand.data.shifted_imm.shift_lsb = 20; break;
            case 6: operand.data.shifted_imm.shift_lsb = 23; break;
            case 7: operand.data.shifted_imm.shift_scale = 0; break;
            case 8: operand.data.shifted_imm.shift_scale = 22; break;
        }
        err_clear(&err);
        assert(a64_validate_decode_nodes(&node, 1, &err) == FAILURE);
        assert(err.code == ERR_INTERNAL);
        assert(a64_validate_decode_nodes(&node, 1, NULL) == FAILURE);
    }
}

/**
 * Run move-wide operand, reserved-lane, formatting, and metadata checks.
 *
 * @return Zero when all assertions pass.
 */
int main(void) {
    test_move_wide_values();
    test_move_wide_formatting();
    test_move_wide_metadata();
    puts("A64 move-wide tests: PASSED");
    return 0;
}

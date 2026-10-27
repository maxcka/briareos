/* Architectural expectations for compare branches and shifted arithmetic.
 * Raw-word sweeps cover operand boundaries and reserved combinations. The
 * assembly fixture/objdump test independently checks representative encodings.
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/a64.h"

/** Check number, bit width, and ZR interpretation for these two families. */
static void assert_register(const a64_reg_t *reg, unsigned int number,
                             unsigned int width) {
    assert(reg->number == number);
    assert(reg->width == width);
    assert(reg->kind == (number == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
}

/** Check both compare branches at displacement boundaries and every Rt. */
static void test_compare_branches(void) {
    const int32_t offsets[] = {-1048576, -4, 0, 4, 1048572};
    const uint64_t addresses[] = {0, UINT64_C(0x4000), UINT64_MAX - 3};

    for (unsigned int nonzero = 0; nonzero < 2; nonzero++) {
        for (unsigned int sf = 0; sf < 2; sf++) {
            for (unsigned int rt = 0; rt < 32; rt++) {
                for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
                    uint32_t immediate = (uint32_t)(offsets[i] / 4) & 0x7ffffU;
                    uint32_t word = UINT32_C(0x34000000) | (sf << 31) |
                                    (nonzero << 24) | (immediate << 5) | rt;
                    for (size_t j = 0; j < sizeof(addresses) / sizeof(addresses[0]); j++) {
                        a64_insn_t insn;
                        err_t err;
                        err_clear(&err);
                        assert(a64_decode(word, addresses[j], &insn, &err) == SUCCESS);
                        assert(err.code == ERR_SUCCESS);
                        assert(insn.raw == word && insn.address == addresses[j]);
                        assert(insn.opcode == (nonzero ? A64_OPCODE_CBNZ : A64_OPCODE_CBZ));
                        assert(insn.encoding == (nonzero ? A64_ENCODING_CBNZ : A64_ENCODING_CBZ));
                        assert(insn.attributes == (A64_ATTR_BRANCH | A64_ATTR_CONDITIONAL));
                        assert(insn.operand_count == 2);
                        assert(insn.operands[0].kind == A64_OPERAND_REGISTER);
                        assert(insn.operands[0].access == A64_ACCESS_READ);
                        assert_register(&insn.operands[0].value.reg, rt, sf ? 64 : 32);
                        assert(insn.operands[1].kind == A64_OPERAND_BRANCH_TARGET);
                        assert(insn.operands[1].access == A64_ACCESS_READ);
                        assert(insn.operands[1].value.branch_target.displacement == offsets[i]);
                        assert(insn.operands[1].value.branch_target.address ==
                               addresses[j] + (uint64_t)(int64_t)offsets[i]);
                    }
                }
            }
        }
    }
}

/** Check all shift selectors/amounts, flag variants, widths, and register 31. */
static void test_shifted_arithmetic(void) {
    const a64_opcode_t opcodes[] = {A64_OPCODE_ADD, A64_OPCODE_ADDS,
                                   A64_OPCODE_SUB, A64_OPCODE_SUBS};
    const a64_encoding_t encodings[] = {
        A64_ENCODING_ADD_SHIFTED_REGISTER, A64_ENCODING_ADDS_SHIFTED_REGISTER,
        A64_ENCODING_SUB_SHIFTED_REGISTER, A64_ENCODING_SUBS_SHIFTED_REGISTER
    };
    // Mixed tuples exercise zero registers independently in each position.
    const unsigned int registers[][3] = {{0, 1, 2}, {31, 30, 0},
                                         {30, 31, 1}, {1, 0, 31}, {31, 31, 31}};
    for (unsigned int variant = 0; variant < 4; variant++) {
        for (unsigned int sf = 0; sf < 2; sf++) {
            for (unsigned int shift = 0; shift < 4; shift++) {
                for (unsigned int amount = 0; amount < 64; amount++) {
                    for (size_t i = 0; i < sizeof(registers) / sizeof(registers[0]); i++) {
                        unsigned int rd = registers[i][0];
                        unsigned int rn = registers[i][1];
                        unsigned int rm = registers[i][2];
                        uint32_t word = UINT32_C(0x0b000000) | (variant << 29) |
                                        (sf << 31) | (shift << 22) | (rm << 16) |
                                        (amount << 10) | (rn << 5) | rd;
                        a64_insn_t insn, snapshot;
                        err_t err;
                        memset(&insn, 0xa5, sizeof(insn));
                        memcpy(&snapshot, &insn, sizeof(insn));
                        err_clear(&err);
                        int result = a64_decode(word, 0, &insn, &err);
                        if (shift == 3 || (!sf && amount >= 32)) {
                            assert(result == FAILURE);
                            assert(err.code == ERR_A64_UNALLOCATED);
                            assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
                            continue;
                        }
                        assert(result == SUCCESS && err.code == ERR_SUCCESS);
                        assert(insn.opcode == opcodes[variant]);
                        assert(insn.encoding == encodings[variant]);
                        assert(insn.attributes == ((variant & 1) ? A64_ATTR_SETS_FLAGS : 0));
                        assert(insn.operand_count == 3);
                        assert(insn.operands[0].kind == A64_OPERAND_REGISTER);
                        assert(insn.operands[0].access == A64_ACCESS_WRITE);
                        assert(insn.operands[1].kind == A64_OPERAND_REGISTER);
                        assert(insn.operands[1].access == A64_ACCESS_READ);
                        assert(insn.operands[2].kind == A64_OPERAND_SHIFTED_REGISTER);
                        assert(insn.operands[2].access == A64_ACCESS_READ);
                        assert_register(&insn.operands[0].value.reg, rd, sf ? 64 : 32);
                        assert_register(&insn.operands[1].value.reg, rn, sf ? 64 : 32);
                        const a64_shifted_register_t *source = &insn.operands[2].value.shifted_reg;
                        assert_register(&source->reg, rm, sf ? 64 : 32);
                        assert(source->shift == (a64_shift_t)shift);
                        assert(source->amount == amount);
                    }
                }
            }
        }
    }
}

/** Nearby valid families remain unsupported; failures never publish output. */
static void test_neighbors(void) {
    const uint32_t words[] = {
        UINT32_C(0x1ac22020)  // Variable LSL remains outside this slice.
    };
    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        a64_insn_t insn, snapshot;
        err_t err;
        memset(&insn, 0xa5, sizeof(insn));
        memcpy(&snapshot, &insn, sizeof(insn));
        err_clear(&err);
        assert(a64_decode(words[i], 0, &insn, &err) == FAILURE);
        assert(err.code == ERR_UNSUPP);
        assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
    }
    a64_insn_t insn;
    assert(a64_decode(UINT32_C(0x0bc00000), 0, &insn, NULL) == FAILURE);
}

/** Format a constructed operand so these expectations do not rely on decoding. */
static void test_shift_formatting(void) {
    a64_insn_t insn = {
        .opcode = A64_OPCODE_ADD,
        .encoding = A64_ENCODING_ADD_SHIFTED_REGISTER,
        .operand_count = 3,
        .operands = {
            {.kind = A64_OPERAND_REGISTER, .value.reg = {0, 64, A64_REG_GENERAL}},
            {.kind = A64_OPERAND_REGISTER, .value.reg = {1, 64, A64_REG_GENERAL}},
            {.kind = A64_OPERAND_SHIFTED_REGISTER,
             .value.shifted_reg = {{2, 64, A64_REG_GENERAL}, A64_SHIFT_LSL, 0}}
        }
    };
    const struct {
        a64_shift_t shift;
        uint8_t amount;
        const char *text;
    } cases[] = {
        {A64_SHIFT_LSL, 0, "add x0, x1, x2\n"},
        {A64_SHIFT_LSL, 3, "add x0, x1, x2, lsl #3\n"},
        {A64_SHIFT_LSR, 0, "add x0, x1, x2, lsr #0\n"},
        {A64_SHIFT_ASR, 63, "add x0, x1, x2, asr #63\n"}
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        char text[128];
        err_t err;
        FILE *out = tmpfile();
        assert(out != NULL);
        insn.operands[2].value.shifted_reg.shift = cases[i].shift;
        insn.operands[2].value.shifted_reg.amount = cases[i].amount;
        err_clear(&err);
        assert(a64_fprint_insn(out, &insn, &err) == SUCCESS);
        rewind(out);
        assert(fgets(text, sizeof(text), out) != NULL);
        assert(strcmp(text, cases[i].text) == 0);
        assert(fclose(out) == 0);
    }
    for (unsigned int invalid = 0; invalid < 2; invalid++) {
        FILE *out = tmpfile();
        err_t err;
        assert(out != NULL);
        insn.operands[2].value.shifted_reg.shift = invalid ? (a64_shift_t)99 : A64_SHIFT_LSL;
        insn.operands[2].value.shifted_reg.amount = invalid ? 0 : 64;
        err_clear(&err);
        assert(a64_fprint_insn(out, &insn, &err) == FAILURE);
        assert(err.code == ERR_BAD_INPUT);
        assert(fclose(out) == 0);
    }
}

int main(void) {
    test_compare_branches();
    test_shifted_arithmetic();
    test_neighbors();
    test_shift_formatting();
    puts("A64 compare/shift tests: PASSED");
    return 0;
}

/* FMOV (general), local Arm reference pages 1209–1210: bit copies, not conversions. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/a64.h"

typedef struct {
    uint32_t word;
    a64_encoding_t encoding;
    unsigned int width;
    bool to_fp;
    const char *text;
} move_case_t;

static const move_case_t cases[] = {
    {0x1e260000, A64_ENCODING_FMOV_SIMD_TO_GPR_32, 32, false, "fmov wzr, s31\n"},
    {0x1e270000, A64_ENCODING_FMOV_GPR_TO_SIMD_32, 32, true, "fmov s31, wzr\n"},
    {0x9e660000, A64_ENCODING_FMOV_SIMD_TO_GPR_64, 64, false, "fmov xzr, d31\n"},
    {0x9e670000, A64_ENCODING_FMOV_GPR_TO_SIMD_64, 64, true, "fmov d31, xzr\n"}
};

/**
 * Verify every source/destination number, including separate-bank number 31.
 */
static void test_registers(void) {
    for (size_t variant = 0; variant < sizeof(cases) / sizeof(cases[0]); variant++) {
        const move_case_t *expected = &cases[variant];
        for (unsigned int rd = 0; rd < 32; rd++) {
            for (unsigned int rn = 0; rn < 32; rn++) {
                uint32_t word = expected->word | (rn << 5) | rd;
                a64_insn_t insn;
                err_t error;
                err_clear(&error);
                assert(a64_decode(word, 0x4000, &insn, &error) == SUCCESS);
                assert(error.code == ERR_SUCCESS && insn.raw == word && insn.address == 0x4000);
                assert(insn.opcode == A64_OPCODE_FMOV && insn.encoding == expected->encoding);
                assert(insn.attributes == A64_ATTR_NONE && insn.operand_count == 2);
                for (unsigned int index = 0; index < 2; index++) {
                    unsigned int number = index ? rn : rd;
                    bool fp = expected->to_fp == (index == 0);
                    const a64_operand_t *operand = &insn.operands[index];
                    assert(operand->access == (index ? A64_ACCESS_READ : A64_ACCESS_WRITE));
                    if (fp) {
                        assert(operand->kind == A64_OPERAND_SIMD_REGISTER);
                        const a64_simd_reg_t *reg = &operand->value.simd_reg;
                        assert(reg->number == number && reg->width == expected->width);
                        assert(reg->view == A64_SIMD_SCALAR && reg->lane_count == 1);
                        assert(reg->element_width == expected->width);
                    } else {
                        assert(operand->kind == A64_OPERAND_REGISTER);
                        assert(operand->value.reg.number == number && operand->value.reg.width == expected->width);
                        assert(operand->value.reg.kind == (number == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
                    }
                }
            }
        }
        a64_insn_t insn;
        assert(a64_decode(expected->word | 0x3ff, 0, &insn, NULL) == SUCCESS);
        FILE *out = tmpfile();
        char text[80];
        assert(out != NULL && a64_fprint_insn(out, &insn, NULL) == SUCCESS);
        rewind(out);
        assert(fgets(text, sizeof(text), out) != NULL);
        assert(strcmp(text, expected->text) == 0);
        assert(fclose(out) == 0);
    }
}

/** Reject half, lane, immediate, same-bank and mismatched-width neighbors. */
static void test_neighbors(void) {
    const uint32_t words[] = {0x1ee60000, 0x9eae0000, 0x1e2e1000,
                              0x1e204020, 0x9e260000, 0x1e660000, 0xbe660000};
    a64_insn_t insn, snapshot;
    memset(&insn, 0xa5, sizeof(insn));
    memcpy(&snapshot, &insn, sizeof(snapshot));
    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        err_t error;
        err_clear(&error);
        assert(a64_decode(words[i], 0, &insn, &error) == FAILURE && error.code == ERR_UNSUPP);
        assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
        assert(a64_decode(words[i], 0, &insn, NULL) == FAILURE);
        assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
    }
}

/**
 * Run mixed-bank move identity, field, formatting and error checks.
 *
 * @return Zero after all assertions pass.
 */
int main(void) {
    test_registers();
    test_neighbors();
    puts("A64 FMOV GPR/SIMD tests: PASSED");
    return 0;
}

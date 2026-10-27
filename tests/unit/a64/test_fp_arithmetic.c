/* Local Arm FADD/FMUL (scalar), pages 999/1220: decode operands, never FP values. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/a64.h"

typedef struct {
    uint32_t word;
    a64_opcode_t opcode;
    a64_encoding_t encoding;
    unsigned int width;
    const char *text;
} arithmetic_case_t;

static const arithmetic_case_t cases[] = {
    {0x1e202800, A64_OPCODE_FADD, A64_ENCODING_FADD_SCALAR_32, 32, "fadd s0, s1, s31\n"},
    {0x1e602800, A64_OPCODE_FADD, A64_ENCODING_FADD_SCALAR_64, 64, "fadd d0, d1, d31\n"},
    {0x1e200800, A64_OPCODE_FMUL, A64_ENCODING_FMUL_SCALAR_32, 32, "fmul s0, s1, s31\n"},
    {0x1e600800, A64_OPCODE_FMUL, A64_ENCODING_FMUL_SCALAR_64, 64, "fmul d0, d1, d31\n"}
};

/** Exhaust registers and ordinary overlap for every operation/precision. */
static void test_registers(void) {
    for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        const arithmetic_case_t *expected = &cases[c];
        for (unsigned int rd = 0; rd < 32; rd++) {
            for (unsigned int rn = 0; rn < 32; rn++) {
                for (unsigned int rm = 0; rm < 32; rm++) {
                    uint32_t word = expected->word | rd | (rn << 5) | (rm << 16);
                    a64_insn_t insn;
                    err_t error;
                    err_clear(&error);
                    assert(a64_decode(word, 0x4000, &insn, &error) == SUCCESS);
                    assert(error.code == ERR_SUCCESS && insn.raw == word && insn.address == 0x4000);
                    assert(insn.opcode == expected->opcode && insn.encoding == expected->encoding);
                    assert(insn.attributes == A64_ATTR_NONE && insn.operand_count == 3);
                    const unsigned int numbers[] = {rd, rn, rm};
                    for (unsigned int index = 0; index < 3; index++) {
                        const a64_operand_t *operand = &insn.operands[index];
                        assert(operand->kind == A64_OPERAND_SIMD_REGISTER);
                        assert(operand->access == (index ? A64_ACCESS_READ : A64_ACCESS_WRITE));
                        const a64_simd_reg_t *reg = &operand->value.simd_reg;
                        assert(reg->number == numbers[index] && reg->width == expected->width);
                        assert(reg->view == A64_SIMD_SCALAR && reg->element_width == expected->width);
                        assert(reg->lane_count == 1);
                    }
                }
            }
        }
        a64_insn_t insn;
        assert(a64_decode(expected->word | (31 << 16) | (1 << 5), 0, &insn, NULL) == SUCCESS);
        FILE *out = tmpfile();
        char text[80];
        assert(out != NULL && a64_fprint_insn(out, &insn, NULL) == SUCCESS);
        rewind(out);
        assert(fgets(text, sizeof(text), out) != NULL);
        assert(strcmp(text, expected->text) == 0);
        assert(fclose(out) == 0);
    }
}

/** Preserve unsupported FP16, reserved type, other scalar and vector neighbors. */
static void test_neighbors(void) {
    const uint32_t words[] = {0x1ea02800, 0x1ee02800, 0x1ea00800, 0x1ee00800,
                              0x9e202800, 0x3e200800, 0x1e203800, 0x1e201800,
                              0x1e208800, 0x0e22d420, 0x6e22dc20};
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
 * Verify scalar FP identities, widths, register roles, exact text, and rollback.
 *
 * @return Zero after all assertions pass.
 */
int main(void) {
    test_registers();
    test_neighbors();
    puts("A64 scalar FADD/FMUL tests: PASSED");
    return 0;
}

/* Local Arm reference: SCVTF/UCVTF scalar integer pp.1435/1686;
 * vector integer pp.1439-1440; FCVTZS scalar/vector integer pp.1111/1115-1116.
 * Expectations below describe operand extraction, never computed FP results.
 */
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
    unsigned int gpr_width; // Zero for an entirely SIMD-bank conversion.
    unsigned int width;
    bool to_gpr;
    a64_simd_view_t view;
    unsigned int element_width;
} conversion_case_t;

static const conversion_case_t cases[] = {
    {0x1e220000, A64_OPCODE_SCVTF, A64_ENCODING_SCVTF_GPR_32_FP_32, 32, 32, false, A64_SIMD_SCALAR, 32},
    {0x1e620000, A64_OPCODE_SCVTF, A64_ENCODING_SCVTF_GPR_32_FP_64, 32, 64, false, A64_SIMD_SCALAR, 64},
    {0x9e220000, A64_OPCODE_SCVTF, A64_ENCODING_SCVTF_GPR_64_FP_32, 64, 32, false, A64_SIMD_SCALAR, 32},
    {0x9e620000, A64_OPCODE_SCVTF, A64_ENCODING_SCVTF_GPR_64_FP_64, 64, 64, false, A64_SIMD_SCALAR, 64},
    {0x1e230000, A64_OPCODE_UCVTF, A64_ENCODING_UCVTF_GPR_32_FP_32, 32, 32, false, A64_SIMD_SCALAR, 32},
    {0x1e630000, A64_OPCODE_UCVTF, A64_ENCODING_UCVTF_GPR_32_FP_64, 32, 64, false, A64_SIMD_SCALAR, 64},
    {0x9e230000, A64_OPCODE_UCVTF, A64_ENCODING_UCVTF_GPR_64_FP_32, 64, 32, false, A64_SIMD_SCALAR, 32},
    {0x9e630000, A64_OPCODE_UCVTF, A64_ENCODING_UCVTF_GPR_64_FP_64, 64, 64, false, A64_SIMD_SCALAR, 64},
    {0x1e380000, A64_OPCODE_FCVTZS, A64_ENCODING_FCVTZS_GPR_32_FP_32, 32, 32, true, A64_SIMD_SCALAR, 32},
    {0x1e780000, A64_OPCODE_FCVTZS, A64_ENCODING_FCVTZS_GPR_32_FP_64, 32, 64, true, A64_SIMD_SCALAR, 64},
    {0x9e380000, A64_OPCODE_FCVTZS, A64_ENCODING_FCVTZS_GPR_64_FP_32, 64, 32, true, A64_SIMD_SCALAR, 32},
    {0x9e780000, A64_OPCODE_FCVTZS, A64_ENCODING_FCVTZS_GPR_64_FP_64, 64, 64, true, A64_SIMD_SCALAR, 64},
    {0x5e21d800, A64_OPCODE_SCVTF, A64_ENCODING_SCVTF_SIMD_SCALAR_32_32, 0, 32, false, A64_SIMD_SCALAR, 32},
    {0x5e61d800, A64_OPCODE_SCVTF, A64_ENCODING_SCVTF_SIMD_SCALAR_64_64, 0, 64, false, A64_SIMD_SCALAR, 64},
    {0x7e21d800, A64_OPCODE_UCVTF, A64_ENCODING_UCVTF_SIMD_SCALAR_32_32, 0, 32, false, A64_SIMD_SCALAR, 32},
    {0x7e61d800, A64_OPCODE_UCVTF, A64_ENCODING_UCVTF_SIMD_SCALAR_64_64, 0, 64, false, A64_SIMD_SCALAR, 64},
    {0x5ea1b800, A64_OPCODE_FCVTZS, A64_ENCODING_FCVTZS_SIMD_SCALAR_32_32, 0, 32, false, A64_SIMD_SCALAR, 32},
    {0x5ee1b800, A64_OPCODE_FCVTZS, A64_ENCODING_FCVTZS_SIMD_SCALAR_64_64, 0, 64, false, A64_SIMD_SCALAR, 64},
    {0x0e21d800, A64_OPCODE_SCVTF, A64_ENCODING_SCVTF_SIMD_VECTOR_64_32, 0, 64, false, A64_SIMD_VECTOR, 32},
    {0x4e21d800, A64_OPCODE_SCVTF, A64_ENCODING_SCVTF_SIMD_VECTOR_128_32, 0, 128, false, A64_SIMD_VECTOR, 32},
    {0x4e61d800, A64_OPCODE_SCVTF, A64_ENCODING_SCVTF_SIMD_VECTOR_128_64, 0, 128, false, A64_SIMD_VECTOR, 64},
    {0x2e21d800, A64_OPCODE_UCVTF, A64_ENCODING_UCVTF_SIMD_VECTOR_64_32, 0, 64, false, A64_SIMD_VECTOR, 32},
    {0x6e21d800, A64_OPCODE_UCVTF, A64_ENCODING_UCVTF_SIMD_VECTOR_128_32, 0, 128, false, A64_SIMD_VECTOR, 32},
    {0x6e61d800, A64_OPCODE_UCVTF, A64_ENCODING_UCVTF_SIMD_VECTOR_128_64, 0, 128, false, A64_SIMD_VECTOR, 64},
    {0x0ea1b800, A64_OPCODE_FCVTZS, A64_ENCODING_FCVTZS_SIMD_VECTOR_64_32, 0, 64, false, A64_SIMD_VECTOR, 32},
    {0x4ea1b800, A64_OPCODE_FCVTZS, A64_ENCODING_FCVTZS_SIMD_VECTOR_128_32, 0, 128, false, A64_SIMD_VECTOR, 32},
    {0x4ee1b800, A64_OPCODE_FCVTZS, A64_ENCODING_FCVTZS_SIMD_VECTOR_128_64, 0, 128, false, A64_SIMD_VECTOR, 64},};

/**
 * Check the explicit bank, view, width, and ordinary V31 or GPR ZR contract.
 *
 * @param operand Decoded register operand, owned by the caller.
 * @param expected Reference case fixing the conversion family and precision.
 * @param index Destination (zero) or source (one).
 * @param number Expected encoded register number, from zero through 31.
 */
static void check_register(const a64_operand_t *operand,
                           const conversion_case_t *expected,
                           unsigned int index, unsigned int number) {
    assert(operand->access == (index == 0 ? A64_ACCESS_WRITE : A64_ACCESS_READ));
    bool gpr = expected->gpr_width != 0 && index == (expected->to_gpr ? 0U : 1U);
    if (gpr) {
        assert(operand->kind == A64_OPERAND_REGISTER);
        assert(operand->value.reg.number == number);
        assert(operand->value.reg.width == expected->gpr_width);
        assert(operand->value.reg.kind == (number == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
    } else {
        assert(operand->kind == A64_OPERAND_SIMD_REGISTER);
        const a64_simd_reg_t *reg = &operand->value.simd_reg;
        assert(reg->number == number && reg->width == expected->width);
        assert(reg->view == expected->view && reg->element_width == expected->element_width);
        assert(reg->lane_count == expected->width / expected->element_width);
    }
}

/** Exhaust register pairs for every supported bank, signedness, and precision. */
static void test_registers(void) {
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const conversion_case_t *expected = &cases[i];
        for (unsigned int rd = 0; rd < 32; rd++) {
            for (unsigned int rn = 0; rn < 32; rn++) {
                uint32_t word = expected->word | rd | (rn << 5);
                a64_insn_t insn;
                err_t error;
                err_clear(&error);
                assert(a64_decode(word, 0x10000, &insn, &error) == SUCCESS);
                assert(error.code == ERR_SUCCESS && insn.raw == word && insn.address == 0x10000);
                assert(insn.opcode == expected->opcode && insn.encoding == expected->encoding);
                assert(insn.attributes == A64_ATTR_NONE && insn.operand_count == 2);
                check_register(&insn.operands[0], expected, 0, rd);
                check_register(&insn.operands[1], expected, 1, rn);
            }
        }
        a64_insn_t insn;
        assert(a64_decode(expected->word | 1023, 0, &insn, NULL) == SUCCESS);
    }
}

/** Keep FP16, fixed-point, other rounding, and reserved arrangements unsupported. */
static void test_neighbors(void) {
    const uint32_t words[] = {0x1ee20000, 0x1ea20000, 0x1e02fc00, 0x1e390000,
                              0x1e200000, 0x0e61d800, 0x0ea1d800, 0x0ee1b800,
                              0x5e79d800, 0x5ef9b800, 0x1e760000};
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
 * Verify exact spelling for bank boundaries and a vector conversion.
 *
 * @param word Independently reviewed instruction word.
 * @param expected Expected base assembly including its trailing newline.
 */
static void check_text(uint32_t word, const char *expected) {
    a64_insn_t insn;
    assert(a64_decode(word, 0, &insn, NULL) == SUCCESS);
    FILE *out = tmpfile();
    char text[80];
    assert(out != NULL && a64_fprint_insn(out, &insn, NULL) == SUCCESS);
    rewind(out);
    assert(fgets(text, sizeof(text), out) != NULL && strcmp(text, expected) == 0);
    assert(fclose(out) == 0);
}

/**
 * Verify numeric conversion identity, bank/precision, spelling, and rollback.
 *
 * @return Zero after all assertions pass.
 */
int main(void) {
    test_registers();
    test_neighbors();
    check_text(0x1e6203ff, "scvtf d31, wzr\n");
    check_text(0x9e6303ff, "ucvtf d31, xzr\n");
    check_text(0x9e7803ff, "fcvtzs xzr, d31\n");
    check_text(0x4e61dbff, "scvtf v31.2d, v31.2d\n");
    check_text(0x5ee1bbff, "fcvtzs d31, d31\n");
    puts("A64 numeric FP conversion tests: PASSED");
    return 0;
}

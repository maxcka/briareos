/* Local Arm ADD (vector), ADDV, and ADDP (scalar): pp.924, 930, 928.
 * Scalar and vector integer reductions are not floating-point operations.
 */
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
    unsigned int element;
    unsigned int operands;
    bool scalar_destination;
} add_case_t;

static const add_case_t cases[] = {
    {0x0e208400, A64_OPCODE_ADD, A64_ENCODING_ADD_VECTOR_64_8, 64, 8, 3, false},
    {0x0e608400, A64_OPCODE_ADD, A64_ENCODING_ADD_VECTOR_64_16, 64, 16, 3, false},
    {0x0ea08400, A64_OPCODE_ADD, A64_ENCODING_ADD_VECTOR_64_32, 64, 32, 3, false},
    {0x4e208400, A64_OPCODE_ADD, A64_ENCODING_ADD_VECTOR_128_8, 128, 8, 3, false},
    {0x4e608400, A64_OPCODE_ADD, A64_ENCODING_ADD_VECTOR_128_16, 128, 16, 3, false},
    {0x4ea08400, A64_OPCODE_ADD, A64_ENCODING_ADD_VECTOR_128_32, 128, 32, 3, false},
    {0x4ee08400, A64_OPCODE_ADD, A64_ENCODING_ADD_VECTOR_128_64, 128, 64, 3, false},
    {0x0e31b800, A64_OPCODE_ADDV, A64_ENCODING_ADDV_VECTOR_64_8, 64, 8, 2, true},
    {0x0e71b800, A64_OPCODE_ADDV, A64_ENCODING_ADDV_VECTOR_64_16, 64, 16, 2, true},
    {0x4e31b800, A64_OPCODE_ADDV, A64_ENCODING_ADDV_VECTOR_128_8, 128, 8, 2, true},
    {0x4e71b800, A64_OPCODE_ADDV, A64_ENCODING_ADDV_VECTOR_128_16, 128, 16, 2, true},
    {0x4eb1b800, A64_OPCODE_ADDV, A64_ENCODING_ADDV_VECTOR_128_32, 128, 32, 2, true},
    {0x5ef1b800, A64_OPCODE_ADDP, A64_ENCODING_ADDP_SCALAR_64, 128, 64, 2, true},};

/** Exhaust triples for vector ADD and pairs for the two distinct reductions. */
static void test_registers(void) {
    for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        const add_case_t *expected = &cases[c];
        for (unsigned int d = 0; d < 32; d++) {
            for (unsigned int n = 0; n < 32; n++) {
                for (unsigned int m = 0; m < (expected->operands == 3 ? 32U : 1U); m++) {
                    uint32_t word = expected->word | d | (n << 5) | (m << 16);
                    a64_insn_t insn;
                    err_t error;
                    err_clear(&error);
                    assert(a64_decode(word, 0x10000, &insn, &error) == SUCCESS);
                    assert(error.code == ERR_SUCCESS && insn.raw == word && insn.address == 0x10000);
                    assert(insn.opcode == expected->opcode && insn.encoding == expected->encoding);
                    assert(insn.operand_count == expected->operands && insn.attributes == A64_ATTR_NONE);
                    const unsigned int numbers[] = {d, n, m};
                    for (unsigned int index = 0; index < expected->operands; index++) {
                        bool scalar = index == 0 && expected->scalar_destination;
                        unsigned int width = scalar ? expected->element : expected->width;
                        const a64_operand_t *operand = &insn.operands[index];
                        assert(operand->kind == A64_OPERAND_SIMD_REGISTER);
                        assert(operand->access == (index == 0 ? A64_ACCESS_WRITE : A64_ACCESS_READ));
                        const a64_simd_reg_t *reg = &operand->value.simd_reg;
                        assert(reg->number == numbers[index] && reg->width == width);
                        assert(reg->element_width == expected->element && reg->lane_count == width / expected->element);
                        assert(reg->view == (scalar ? A64_SIMD_SCALAR : A64_SIMD_VECTOR));
                    }
                }
            }
        }
        a64_insn_t insn;
        assert(a64_decode(expected->word | 1023, 0, &insn, NULL) == SUCCESS);
    }
}

/** Keep illegal size/Q pairs, scalar ADD, vector ADDP, and SUB outside the slice. */
static void test_neighbors(void) {
    const uint32_t words[] = {0x0ee08400, 0x0eb1b800, 0x0ef1b800, 0x4ef1b800,
                              0x5ee08400, 0x0e20bc00, 0x6e208400, 0x5eb1b800};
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
 * Check exact assembly for mixed scalar/vector roles and boundary arrangements.
 *
 * @param word Independently reviewed instruction word.
 * @param expected Complete base spelling, including trailing newline.
 */
static void check_text(uint32_t word, const char *expected) {
    a64_insn_t insn;
    assert(a64_decode(word, 0, &insn, NULL) == SUCCESS);
    FILE *out = tmpfile();
    char text[100];
    assert(out != NULL && a64_fprint_insn(out, &insn, NULL) == SUCCESS);
    rewind(out);
    assert(fgets(text, sizeof(text), out) != NULL && strcmp(text, expected) == 0);
    assert(fclose(out) == 0);
}

/**
 * Verify lane-wise addition and distinct across-lane/pairwise reductions.
 *
 * @return Zero after all assertions pass.
 */
int main(void) {
    test_registers();
    test_neighbors();
    check_text(0x4ebf87ff, "add v31.4s, v31.4s, v31.4s\n");
    check_text(0x4eff87ff, "add v31.2d, v31.2d, v31.2d\n");
    check_text(0x4eb1bbff, "addv s31, v31.4s\n");
    check_text(0x5ef1bbff, "addp d31, v31.2d\n");
    check_text(0x0e31bbff, "addv b31, v31.8b\n");
    puts("A64 SIMD integer addition/reduction tests: PASSED");
    return 0;
}

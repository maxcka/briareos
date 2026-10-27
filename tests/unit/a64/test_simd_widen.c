/* Local Arm SSHLL/USHLL/UADDW including upper-half variants: pp.1580/1753/1681. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/a64.h"

typedef struct {
    uint32_t word;
    a64_opcode_t opcode;
    a64_encoding_t encoding;
    unsigned int narrow_bits;
    bool upper;
    bool shift_long;
} widen_case_t;

static const widen_case_t cases[] = {
    {0x0f08a400, A64_OPCODE_SSHLL, A64_ENCODING_SSHLL_8_16, 8, false, true},
    {0x4f08a400, A64_OPCODE_SSHLL2, A64_ENCODING_SSHLL2_8_16, 8, true, true},
    {0x2f08a400, A64_OPCODE_USHLL, A64_ENCODING_USHLL_8_16, 8, false, true},
    {0x6f08a400, A64_OPCODE_USHLL2, A64_ENCODING_USHLL2_8_16, 8, true, true},
    {0x0f10a400, A64_OPCODE_SSHLL, A64_ENCODING_SSHLL_16_32, 16, false, true},
    {0x4f10a400, A64_OPCODE_SSHLL2, A64_ENCODING_SSHLL2_16_32, 16, true, true},
    {0x2f10a400, A64_OPCODE_USHLL, A64_ENCODING_USHLL_16_32, 16, false, true},
    {0x6f10a400, A64_OPCODE_USHLL2, A64_ENCODING_USHLL2_16_32, 16, true, true},
    {0x0f20a400, A64_OPCODE_SSHLL, A64_ENCODING_SSHLL_32_64, 32, false, true},
    {0x4f20a400, A64_OPCODE_SSHLL2, A64_ENCODING_SSHLL2_32_64, 32, true, true},
    {0x2f20a400, A64_OPCODE_USHLL, A64_ENCODING_USHLL_32_64, 32, false, true},
    {0x6f20a400, A64_OPCODE_USHLL2, A64_ENCODING_USHLL2_32_64, 32, true, true},
    {0x2e201000, A64_OPCODE_UADDW, A64_ENCODING_UADDW_8_16, 8, false, false},
    {0x2e601000, A64_OPCODE_UADDW, A64_ENCODING_UADDW_16_32, 16, false, false},
    {0x2ea01000, A64_OPCODE_UADDW, A64_ENCODING_UADDW_32_64, 32, false, false},
    {0x6e201000, A64_OPCODE_UADDW2, A64_ENCODING_UADDW2_8_16, 8, true, false},
    {0x6e601000, A64_OPCODE_UADDW2, A64_ENCODING_UADDW2_16_32, 16, true, false},
    {0x6ea01000, A64_OPCODE_UADDW2, A64_ENCODING_UADDW2_32_64, 32, true, false},};

/**
 * Verify one arranged register's expected number, widths, access, and lane count.
 *
 * @param operand Decoded register, owned by the caller.
 * @param number Expected ordinary V register number, including 31.
 * @param width Total vector-view bits.
 * @param element Element bits; narrow and wide source roles differ.
 * @param access Expected read/write contract.
 */
static void check_register(const a64_operand_t *operand, unsigned int number,
                           unsigned int width, unsigned int element, a64_access_t access) {
    assert(operand->kind == A64_OPERAND_SIMD_REGISTER && operand->access == access);
    const a64_simd_reg_t *reg = &operand->value.simd_reg;
    assert(reg->number == number && reg->view == A64_SIMD_VECTOR);
    assert(reg->width == width && reg->element_width == element && reg->lane_count == width / element);
}

/** Exhaust shifts and register pairs, and all wide-add triples, at each size. */
static void test_registers_and_shifts(void) {
    for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        const widen_case_t *expected = &cases[c];
        unsigned int narrow = expected->narrow_bits;
        unsigned int source_width = expected->upper ? 128 : 64;
        unsigned int selectors = expected->shift_long ? narrow : 32;
        for (unsigned int selector = 0; selector < selectors; selector++) {
            for (unsigned int d = 0; d < 32; d++) {
                for (unsigned int n = 0; n < 32; n++) {
                    uint32_t word = expected->word | d | (n << 5) | (selector << 16);
                    a64_insn_t insn;
                    err_t error;
                    err_clear(&error);
                    assert(a64_decode(word, 0x10000, &insn, &error) == SUCCESS);
                    assert(error.code == ERR_SUCCESS && insn.raw == word && insn.address == 0x10000);
                    assert(insn.opcode == expected->opcode && insn.encoding == expected->encoding);
                    assert(insn.attributes == A64_ATTR_NONE && insn.operand_count == 3);
                    check_register(&insn.operands[0], d, 128, narrow * 2, A64_ACCESS_WRITE);
                    if (expected->shift_long) {
                        check_register(&insn.operands[1], n, source_width, narrow, A64_ACCESS_READ);
                        assert(insn.operands[2].kind == A64_OPERAND_IMMEDIATE);
                        assert(insn.operands[2].access == A64_ACCESS_READ);
                        assert(insn.operands[2].value.imm == selector);
                    } else {
                        check_register(&insn.operands[1], n, 128, narrow * 2, A64_ACCESS_READ);
                        check_register(&insn.operands[2], selector, source_width, narrow, A64_ACCESS_READ);
                    }
                }
            }
        }
        a64_insn_t insn;
        assert(a64_decode(expected->word | 1023, 0, &insn, NULL) == SUCCESS);
    }
}

/** Check all immh classes, retaining legal MOVI/MVNI neighbors at immh zero. */
static void test_immh_boundaries(void) {
    for (unsigned int u = 0; u < 2; u++) {
        for (unsigned int q = 0; q < 2; q++) {
            for (unsigned int immh = 0; immh < 16; immh++) {
                for (unsigned int immb = 0; immb < 8; immb++) {
                    uint32_t word = 0x0f00a400 | (u << 29) | (q << 30) |
                                    (immh << 19) | (immb << 16);
                    a64_insn_t insn, snapshot;
                    memset(&insn, 0xa5, sizeof(insn));
                    memcpy(&snapshot, &insn, sizeof(snapshot));
                    err_t error;
                    err_clear(&error);
                    if (immh < 8) {
                        assert(a64_decode(word, 0, &insn, &error) == SUCCESS);
                        if (immh == 0) {
                            assert(insn.opcode == (u ? A64_OPCODE_MVNI : A64_OPCODE_MOVI));
                        } else {
                            unsigned int width = immh >= 4 ? 32 : immh >= 2 ? 16 : 8;
                            assert(insn.operands[1].value.simd_reg.element_width == width);
                            assert(insn.operands[2].value.imm == ((immh << 3) | immb) - width);
                        }
                    } else {
                        assert(a64_decode(word, 0, &insn, &error) == FAILURE && error.code == ERR_UNSUPP);
                        assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
                        assert(a64_decode(word, 0, &insn, NULL) == FAILURE);
                        assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
                    }
                }
            }
        }
    }
    // size=11 has no 128-bit element wide-add form; signed SADDW is separate.
    const uint32_t unsupported[] = {0x2ee01000, 0x6ee01000, 0x0e201000};
    for (size_t i = 0; i < sizeof(unsupported) / sizeof(unsupported[0]); i++) {
        a64_insn_t insn, snapshot;
        memset(&insn, 0xa5, sizeof(insn));
        memcpy(&snapshot, &insn, sizeof(snapshot));
        err_t error;
        err_clear(&error);
        assert(a64_decode(unsupported[i], 0, &insn, &error) == FAILURE && error.code == ERR_UNSUPP);
        assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
        assert(a64_decode(unsupported[i], 0, &insn, NULL) == FAILURE);
        assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
    }
}

/**
 * Verify exact lower/upper-half base spellings, avoiding SXTL/UXTL aliases.
 *
 * @param word Independently reviewed word, including encoded shift bias.
 * @param expected Complete assembly text with trailing newline.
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
 * Verify signedness, source-half identity, shift bounds, arrangements, and errors.
 *
 * @return Zero after all assertions pass.
 */
int main(void) {
    test_registers_and_shifts();
    test_immh_boundaries();
    check_text(0x0f20a7ff, "sshll v31.2d, v31.2s, #0x0\n");
    check_text(0x4f3fa7ff, "sshll2 v31.2d, v31.4s, #0x1f\n");
    check_text(0x2f08a7ff, "ushll v31.8h, v31.8b, #0x0\n");
    check_text(0x6f1fa7ff, "ushll2 v31.4s, v31.8h, #0xf\n");
    check_text(0x6ebf13ff, "uaddw2 v31.2d, v31.2d, v31.4s\n");
    check_text(0x2e3f13ff, "uaddw v31.8h, v31.8h, v31.8b\n");
    puts("A64 SIMD widening/shift-long tests: PASSED");
    return 0;
}

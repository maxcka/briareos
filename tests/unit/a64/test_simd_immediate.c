/* Arm MOVI/MVNI pp.1387-1388/1393-1394 and AdvSIMDExpandImm p.5193.
 * The bit-by-bit expectation below is independent of production replication.
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/internal/a64.h"

typedef struct {
    uint32_t word;
    a64_opcode_t opcode;
    a64_encoding_t encoding;
    unsigned int width;
    unsigned int element;
    unsigned int shift;
    a64_simd_immediate_mode_t mode;
    bool invert;
    bool scalar;
} immediate_case_t;

static const immediate_case_t cases[] = {
    {0x0f000400, A64_OPCODE_MOVI, A64_ENCODING_MOVI_VECTOR_64_32_LSL_0, 64, 32, 0, A64_SIMD_IMMEDIATE_LSL, false, false},
    {0x0f002400, A64_OPCODE_MOVI, A64_ENCODING_MOVI_VECTOR_64_32_LSL_8, 64, 32, 8, A64_SIMD_IMMEDIATE_LSL, false, false},
    {0x0f004400, A64_OPCODE_MOVI, A64_ENCODING_MOVI_VECTOR_64_32_LSL_16, 64, 32, 16, A64_SIMD_IMMEDIATE_LSL, false, false},
    {0x0f006400, A64_OPCODE_MOVI, A64_ENCODING_MOVI_VECTOR_64_32_LSL_24, 64, 32, 24, A64_SIMD_IMMEDIATE_LSL, false, false},
    {0x0f008400, A64_OPCODE_MOVI, A64_ENCODING_MOVI_VECTOR_64_16_LSL_0, 64, 16, 0, A64_SIMD_IMMEDIATE_LSL, false, false},
    {0x0f00a400, A64_OPCODE_MOVI, A64_ENCODING_MOVI_VECTOR_64_16_LSL_8, 64, 16, 8, A64_SIMD_IMMEDIATE_LSL, false, false},
    {0x0f00c400, A64_OPCODE_MOVI, A64_ENCODING_MOVI_VECTOR_64_32_MSL_8, 64, 32, 8, A64_SIMD_IMMEDIATE_MSL, false, false},
    {0x0f00d400, A64_OPCODE_MOVI, A64_ENCODING_MOVI_VECTOR_64_32_MSL_16, 64, 32, 16, A64_SIMD_IMMEDIATE_MSL, false, false},
    {0x0f00e400, A64_OPCODE_MOVI, A64_ENCODING_MOVI_VECTOR_64_8_LSL_0, 64, 8, 0, A64_SIMD_IMMEDIATE_LSL, false, false},
    {0x2f000400, A64_OPCODE_MVNI, A64_ENCODING_MVNI_VECTOR_64_32_LSL_0, 64, 32, 0, A64_SIMD_IMMEDIATE_LSL, true, false},
    {0x2f002400, A64_OPCODE_MVNI, A64_ENCODING_MVNI_VECTOR_64_32_LSL_8, 64, 32, 8, A64_SIMD_IMMEDIATE_LSL, true, false},
    {0x2f004400, A64_OPCODE_MVNI, A64_ENCODING_MVNI_VECTOR_64_32_LSL_16, 64, 32, 16, A64_SIMD_IMMEDIATE_LSL, true, false},
    {0x2f006400, A64_OPCODE_MVNI, A64_ENCODING_MVNI_VECTOR_64_32_LSL_24, 64, 32, 24, A64_SIMD_IMMEDIATE_LSL, true, false},
    {0x2f008400, A64_OPCODE_MVNI, A64_ENCODING_MVNI_VECTOR_64_16_LSL_0, 64, 16, 0, A64_SIMD_IMMEDIATE_LSL, true, false},
    {0x2f00a400, A64_OPCODE_MVNI, A64_ENCODING_MVNI_VECTOR_64_16_LSL_8, 64, 16, 8, A64_SIMD_IMMEDIATE_LSL, true, false},
    {0x2f00c400, A64_OPCODE_MVNI, A64_ENCODING_MVNI_VECTOR_64_32_MSL_8, 64, 32, 8, A64_SIMD_IMMEDIATE_MSL, true, false},
    {0x2f00d400, A64_OPCODE_MVNI, A64_ENCODING_MVNI_VECTOR_64_32_MSL_16, 64, 32, 16, A64_SIMD_IMMEDIATE_MSL, true, false},
    {0x2f00e400, A64_OPCODE_MOVI, A64_ENCODING_MOVI_SCALAR_64_64_BYTE_MASK_0, 64, 64, 0, A64_SIMD_IMMEDIATE_BYTE_MASK, false, true},
    {0x4f000400, A64_OPCODE_MOVI, A64_ENCODING_MOVI_VECTOR_128_32_LSL_0, 128, 32, 0, A64_SIMD_IMMEDIATE_LSL, false, false},
    {0x4f002400, A64_OPCODE_MOVI, A64_ENCODING_MOVI_VECTOR_128_32_LSL_8, 128, 32, 8, A64_SIMD_IMMEDIATE_LSL, false, false},
    {0x4f004400, A64_OPCODE_MOVI, A64_ENCODING_MOVI_VECTOR_128_32_LSL_16, 128, 32, 16, A64_SIMD_IMMEDIATE_LSL, false, false},
    {0x4f006400, A64_OPCODE_MOVI, A64_ENCODING_MOVI_VECTOR_128_32_LSL_24, 128, 32, 24, A64_SIMD_IMMEDIATE_LSL, false, false},
    {0x4f008400, A64_OPCODE_MOVI, A64_ENCODING_MOVI_VECTOR_128_16_LSL_0, 128, 16, 0, A64_SIMD_IMMEDIATE_LSL, false, false},
    {0x4f00a400, A64_OPCODE_MOVI, A64_ENCODING_MOVI_VECTOR_128_16_LSL_8, 128, 16, 8, A64_SIMD_IMMEDIATE_LSL, false, false},
    {0x4f00c400, A64_OPCODE_MOVI, A64_ENCODING_MOVI_VECTOR_128_32_MSL_8, 128, 32, 8, A64_SIMD_IMMEDIATE_MSL, false, false},
    {0x4f00d400, A64_OPCODE_MOVI, A64_ENCODING_MOVI_VECTOR_128_32_MSL_16, 128, 32, 16, A64_SIMD_IMMEDIATE_MSL, false, false},
    {0x4f00e400, A64_OPCODE_MOVI, A64_ENCODING_MOVI_VECTOR_128_8_LSL_0, 128, 8, 0, A64_SIMD_IMMEDIATE_LSL, false, false},
    {0x6f000400, A64_OPCODE_MVNI, A64_ENCODING_MVNI_VECTOR_128_32_LSL_0, 128, 32, 0, A64_SIMD_IMMEDIATE_LSL, true, false},
    {0x6f002400, A64_OPCODE_MVNI, A64_ENCODING_MVNI_VECTOR_128_32_LSL_8, 128, 32, 8, A64_SIMD_IMMEDIATE_LSL, true, false},
    {0x6f004400, A64_OPCODE_MVNI, A64_ENCODING_MVNI_VECTOR_128_32_LSL_16, 128, 32, 16, A64_SIMD_IMMEDIATE_LSL, true, false},
    {0x6f006400, A64_OPCODE_MVNI, A64_ENCODING_MVNI_VECTOR_128_32_LSL_24, 128, 32, 24, A64_SIMD_IMMEDIATE_LSL, true, false},
    {0x6f008400, A64_OPCODE_MVNI, A64_ENCODING_MVNI_VECTOR_128_16_LSL_0, 128, 16, 0, A64_SIMD_IMMEDIATE_LSL, true, false},
    {0x6f00a400, A64_OPCODE_MVNI, A64_ENCODING_MVNI_VECTOR_128_16_LSL_8, 128, 16, 8, A64_SIMD_IMMEDIATE_LSL, true, false},
    {0x6f00c400, A64_OPCODE_MVNI, A64_ENCODING_MVNI_VECTOR_128_32_MSL_8, 128, 32, 8, A64_SIMD_IMMEDIATE_MSL, true, false},
    {0x6f00d400, A64_OPCODE_MVNI, A64_ENCODING_MVNI_VECTOR_128_32_MSL_16, 128, 32, 16, A64_SIMD_IMMEDIATE_MSL, true, false},
    {0x6f00e400, A64_OPCODE_MOVI, A64_ENCODING_MOVI_VECTOR_128_64_BYTE_MASK_0, 128, 64, 0, A64_SIMD_IMMEDIATE_BYTE_MASK, false, false},
};

/**
 * Build expected bits directly from element position and encoded literal bits.
 *
 * @param expected Reviewed architectural size/modifier for one encoding.
 * @param literal Encoded unsigned imm8, including all high-bit combinations.
 * @return Expanded 64-bit result, with MVNI inversion applied per output bit.
 */
static uint64_t expected_pattern(const immediate_case_t *expected, unsigned int literal) {
    uint64_t pattern = 0;
    for (unsigned int bit = 0; bit < 64; bit++) {
        unsigned int position = bit % expected->element;
        bool value = false;
        if (expected->mode == A64_SIMD_IMMEDIATE_BYTE_MASK) {
            value = (literal >> (bit / 8)) & 1;
        } else if (position >= expected->shift && position < expected->shift + 8) {
            value = (literal >> (position - expected->shift)) & 1;
        } else if (expected->mode == A64_SIMD_IMMEDIATE_MSL && position < expected->shift) {
            value = true;
        }
        if (value != expected->invert)
            pattern |= UINT64_C(1) << bit;
    }
    return pattern;
}

/** Exhaust imm8 and V0..V31 for all 36 legal selected modifier arrangements. */
static void test_literals(void) {
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const immediate_case_t *expected = &cases[i];
        for (unsigned int literal = 0; literal < 256; literal++) {
            uint64_t pattern = expected_pattern(expected, literal);
            for (unsigned int rd = 0; rd < 32; rd++) {
                uint32_t word = expected->word | rd | ((literal & 31) << 5) |
                                ((literal >> 5) << 16);
                a64_insn_t insn;
                err_t error;
                err_clear(&error);
                assert(a64_decode(word, 0x10000, &insn, &error) == SUCCESS);
                assert(error.code == ERR_SUCCESS && insn.raw == word && insn.address == 0x10000);
                assert(insn.opcode == expected->opcode && insn.encoding == expected->encoding);
                assert(insn.attributes == A64_ATTR_NONE && insn.operand_count == 2);
                const a64_operand_t *dest = &insn.operands[0];
                assert(dest->kind == A64_OPERAND_SIMD_REGISTER && dest->access == A64_ACCESS_WRITE);
                const a64_simd_reg_t *reg = &dest->value.simd_reg;
                assert(reg->number == rd && reg->width == expected->width);
                assert(reg->view == (expected->scalar ? A64_SIMD_SCALAR : A64_SIMD_VECTOR));
                assert(reg->element_width == expected->element && reg->lane_count == expected->width / expected->element);
                const a64_operand_t *operand = &insn.operands[1];
                assert(operand->kind == A64_OPERAND_SIMD_MODIFIED_IMMEDIATE && operand->access == A64_ACCESS_READ);
                const a64_simd_modified_immediate_t *imm = &operand->value.simd_modified_imm;
                assert(imm->literal == literal && imm->mode == expected->mode);
                assert(imm->shift == expected->shift && imm->element_width == expected->element);
                assert(imm->invert == expected->invert && imm->pattern == pattern);
            }
        }
    }
}

/** Reject other modified-immediate operations and reserved fixed selectors. */
static void test_neighbors(void) {
    a64_insn_t insn, snapshot;
    memset(&insn, 0xa5, sizeof(insn));
    memcpy(&snapshot, &insn, sizeof(snapshot));
    for (unsigned int q = 0; q < 2; q++) {
        for (unsigned int op = 0; op < 2; op++) {
            for (unsigned int cmode = 0; cmode < 16; cmode++) {
                uint32_t word = 0x0f000400 | (q << 30) | (op << 29) | (cmode << 12);
                bool supported = cmode % 2 == 0 || cmode == 13;
                for (unsigned int o2 = 0; o2 < 2; o2++) {
                    err_t error;
                    err_clear(&error);
                    if (supported && !o2)
                        continue;
                    assert(a64_decode(word | (o2 << 11), 0, &insn, &error) == FAILURE);
                    assert(error.code == ERR_UNSUPP && memcmp(&insn, &snapshot, sizeof(insn)) == 0);
                    assert(a64_decode(word | (o2 << 11), 0, &insn, NULL) == FAILURE);
                    assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
                }
            }
        }
    }
}

/**
 * Enforce exact base text and reject inconsistent caller-built pattern metadata.
 *
 * @param word Independently reviewed instruction word.
 * @param expected Complete assembly including trailing newline.
 */
static void check_text(uint32_t word, const char *expected) {
    a64_insn_t insn;
    assert(a64_decode(word, 0, &insn, NULL) == SUCCESS);
    FILE *out = tmpfile();
    char text[100];
    assert(out != NULL && a64_fprint_insn(out, &insn, NULL) == SUCCESS);
    rewind(out);
    assert(fgets(text, sizeof(text), out) != NULL && strcmp(text, expected) == 0);
    err_t error;
    err_clear(&error);
    insn.operands[1].value.simd_modified_imm.pattern ^= 1;
    assert(a64_fprint_insn(out, &insn, &error) == FAILURE && error.code == ERR_BAD_INPUT);
    insn.operands[1].value.simd_modified_imm.mode = (a64_simd_immediate_mode_t)-1;
    assert(a64_fprint_insn(out, &insn, NULL) == FAILURE);
    assert(fclose(out) == 0);
}

/** Test invalid metadata bounds/overlap and failure-preserving expansion outputs. */
static void test_metadata(void) {
    a64_simd_modified_immediate_desc_t desc = {.low_lsb=5, .high_lsb=16,
        .element_width=32, .shift=24, .mode=A64_SIMD_IMMEDIATE_LSL, .invert=true};
    uint32_t used;
    assert(a64_validate_simd_immediate_desc(&desc, &used, NULL) == SUCCESS && used == 0x000703e0);
    for (unsigned int invalid = 0; invalid < 5; invalid++) {
        a64_simd_modified_immediate_desc_t bad = desc;
        switch (invalid) {
            case 0: bad.low_lsb = 30; break;
            case 1: bad.high_lsb = 31; break;
            case 2: bad.high_lsb = 6; break;
            case 3: bad.shift = 7; break;
            default: bad.element_width = 0; break;
        }
        err_t error;
        err_clear(&error);
        used = 0xdeadbeef;
        assert(a64_validate_simd_immediate_desc(&bad, &used, &error) == FAILURE);
        assert(error.code == ERR_INTERNAL && used == 0xdeadbeef);
    }
    assert(a64_validate_simd_immediate_desc(NULL, &used, NULL) == FAILURE);
    assert(a64_validate_simd_immediate_desc(&desc, NULL, NULL) == FAILURE);
    a64_simd_modified_immediate_t imm = {.literal=255, .mode=A64_SIMD_IMMEDIATE_BYTE_MASK,
                                       .element_width=64};
    uint64_t pattern = 0;
    assert(a64_expand_simd_immediate(&imm, &pattern, NULL) == SUCCESS && pattern == UINT64_MAX);
    for (unsigned int invalid = 0; invalid < 6; invalid++) {
        a64_simd_modified_immediate_t bad = imm;
        switch (invalid) {
            case 0: bad.mode = (a64_simd_immediate_mode_t)-1; break;
            case 1: bad.element_width = 0; break;
            case 2: bad.shift = 8; break;
            case 3: bad.invert = true; break;
            case 4: bad.mode = A64_SIMD_IMMEDIATE_MSL; break;
            default: bad.mode = A64_SIMD_IMMEDIATE_LSL; break;
        }
        err_t error;
        err_clear(&error);
        pattern = 0x12345678;
        assert(a64_expand_simd_immediate(&bad, &pattern, &error) == FAILURE);
        assert(error.code == ERR_BAD_INPUT && pattern == 0x12345678);
    }
    assert(a64_expand_simd_immediate(NULL, &pattern, NULL) == FAILURE);
    assert(a64_expand_simd_immediate(&imm, NULL, NULL) == FAILURE);
}

/** Check consumed literal bits against other operands and inherited fixed bits. */
static void test_table_metadata(void) {
    a64_operand_desc_t operands[] = {
        {.kind=A64_OPERAND_SIMD_REGISTER, .access=A64_ACCESS_WRITE,
         .data.simd_reg={0, 5, A64_SIMD_VECTOR, 128, 32}},
        {.kind=A64_OPERAND_SIMD_MODIFIED_IMMEDIATE, .access=A64_ACCESS_READ,
         .data.simd_modified_imm={5, 16, 32, 0, A64_SIMD_IMMEDIATE_LSL, false}}
    };
    const a64_decode_desc_t descriptor = {
        .mask=0xfff8fc00, .value=0x4f000400,
        .opcode=A64_OPCODE_MOVI, .encoding=A64_ENCODING_MOVI_VECTOR_128_32_LSL_0,
        .operand_descs=operands, .operand_count=2
    };
    const a64_decode_node_t node = {
        .mask=0x9ff80c00, .value=0x0f000400, .kind=A64_DECODE_NODE_LEAF,
        .data.leaf={.descriptors=&descriptor, .descriptor_count=1}
    };
    assert(a64_validate_decode_nodes(&node, 1, NULL) == SUCCESS);
    operands[1].access = A64_ACCESS_WRITE;
    assert(a64_validate_decode_nodes(&node, 1, NULL) == FAILURE);
    operands[1].access = A64_ACCESS_READ;
    operands[1].data.simd_modified_imm.low_lsb = 0; // Overlaps destination number.
    assert(a64_validate_decode_nodes(&node, 1, NULL) == FAILURE);
    operands[1].data.simd_modified_imm.low_lsb = 5;
    operands[1].data.simd_modified_imm.high_lsb = 24; // Extracts fixed opcode bits.
    assert(a64_validate_decode_nodes(&node, 1, NULL) == FAILURE);
}

/**
 * Verify structured modified immediates, unsigned expansion, text, and failures.
 *
 * @return Zero after all assertions pass.
 */
int main(void) {
    test_literals();
    test_neighbors();
    test_metadata();
    test_table_metadata();
    check_text(0x4f00041f, "movi v31.4s, #0x0\n");
    check_text(0x6f00243f, "mvni v31.4s, #0x1, lsl #8\n");
    check_text(0x4f00d43f, "movi v31.4s, #0x1, msl #16\n");
    check_text(0x2f04e41f, "movi d31, #0xff00000000000000\n");
    check_text(0x6f07e7ff, "movi v31.2d, #0xffffffffffffffff\n");
    puts("A64 SIMD modified-immediate tests: PASSED");
    return 0;
}

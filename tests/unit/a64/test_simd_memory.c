/* Local Arm SIMD&FP LDR/STR pages 1356–1362/1638–1643, LDUR/STUR 1368/1648. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/a64.h"

typedef struct {
    uint32_t word;
    a64_encoding_t encoding;
    a64_opcode_t opcode;
    unsigned int width;
    a64_memory_mode_t mode;
    unsigned int lsb, field_width;
    bool signed_offset;
    unsigned int scale;
    bool register_offset;
    unsigned int index_width;
    a64_extend_t extend;
    bool load;
} memory_case_t;

static const memory_case_t cases[] = {
    {0xbd400000, A64_ENCODING_LDR_SIMD_UNSIGNED_OFFSET_32, A64_OPCODE_LDR,
     32, A64_MEMORY_OFFSET, 10, 12, false, 2, false, 0, A64_EXTEND_NONE, true},
    {0xbc400c00, A64_ENCODING_LDR_SIMD_PRE_INDEX_32, A64_OPCODE_LDR,
     32, A64_MEMORY_PRE_INDEX, 12, 9, true, 0, false, 0, A64_EXTEND_NONE, true},
    {0xbc400400, A64_ENCODING_LDR_SIMD_POST_INDEX_32, A64_OPCODE_LDR,
     32, A64_MEMORY_POST_INDEX, 12, 9, true, 0, false, 0, A64_EXTEND_NONE, true},
    {0xbc400000, A64_ENCODING_LDUR_SIMD_UNSCALED_32, A64_OPCODE_LDUR,
     32, A64_MEMORY_OFFSET, 12, 9, true, 0, false, 0, A64_EXTEND_NONE, true},
    {0xbc604800, A64_ENCODING_LDR_SIMD_REGISTER_OFFSET_UXTW_32, A64_OPCODE_LDR,
     32, A64_MEMORY_OFFSET, 0, 0, false, 2, true, 32, A64_EXTEND_UXTW, true},
    {0xbc606800, A64_ENCODING_LDR_SIMD_REGISTER_OFFSET_LSL_32, A64_OPCODE_LDR,
     32, A64_MEMORY_OFFSET, 0, 0, false, 2, true, 64, A64_EXTEND_LSL, true},
    {0xbc60c800, A64_ENCODING_LDR_SIMD_REGISTER_OFFSET_SXTW_32, A64_OPCODE_LDR,
     32, A64_MEMORY_OFFSET, 0, 0, false, 2, true, 32, A64_EXTEND_SXTW, true},
    {0xbc60e800, A64_ENCODING_LDR_SIMD_REGISTER_OFFSET_SXTX_32, A64_OPCODE_LDR,
     32, A64_MEMORY_OFFSET, 0, 0, false, 2, true, 64, A64_EXTEND_SXTX, true},
    {0xbd000000, A64_ENCODING_STR_SIMD_UNSIGNED_OFFSET_32, A64_OPCODE_STR,
     32, A64_MEMORY_OFFSET, 10, 12, false, 2, false, 0, A64_EXTEND_NONE, false},
    {0xbc000c00, A64_ENCODING_STR_SIMD_PRE_INDEX_32, A64_OPCODE_STR,
     32, A64_MEMORY_PRE_INDEX, 12, 9, true, 0, false, 0, A64_EXTEND_NONE, false},
    {0xbc000400, A64_ENCODING_STR_SIMD_POST_INDEX_32, A64_OPCODE_STR,
     32, A64_MEMORY_POST_INDEX, 12, 9, true, 0, false, 0, A64_EXTEND_NONE, false},
    {0xbc000000, A64_ENCODING_STUR_SIMD_UNSCALED_32, A64_OPCODE_STUR,
     32, A64_MEMORY_OFFSET, 12, 9, true, 0, false, 0, A64_EXTEND_NONE, false},
    {0xbc204800, A64_ENCODING_STR_SIMD_REGISTER_OFFSET_UXTW_32, A64_OPCODE_STR,
     32, A64_MEMORY_OFFSET, 0, 0, false, 2, true, 32, A64_EXTEND_UXTW, false},
    {0xbc206800, A64_ENCODING_STR_SIMD_REGISTER_OFFSET_LSL_32, A64_OPCODE_STR,
     32, A64_MEMORY_OFFSET, 0, 0, false, 2, true, 64, A64_EXTEND_LSL, false},
    {0xbc20c800, A64_ENCODING_STR_SIMD_REGISTER_OFFSET_SXTW_32, A64_OPCODE_STR,
     32, A64_MEMORY_OFFSET, 0, 0, false, 2, true, 32, A64_EXTEND_SXTW, false},
    {0xbc20e800, A64_ENCODING_STR_SIMD_REGISTER_OFFSET_SXTX_32, A64_OPCODE_STR,
     32, A64_MEMORY_OFFSET, 0, 0, false, 2, true, 64, A64_EXTEND_SXTX, false},
    {0xfd400000, A64_ENCODING_LDR_SIMD_UNSIGNED_OFFSET_64, A64_OPCODE_LDR,
     64, A64_MEMORY_OFFSET, 10, 12, false, 3, false, 0, A64_EXTEND_NONE, true},
    {0xfc400c00, A64_ENCODING_LDR_SIMD_PRE_INDEX_64, A64_OPCODE_LDR,
     64, A64_MEMORY_PRE_INDEX, 12, 9, true, 0, false, 0, A64_EXTEND_NONE, true},
    {0xfc400400, A64_ENCODING_LDR_SIMD_POST_INDEX_64, A64_OPCODE_LDR,
     64, A64_MEMORY_POST_INDEX, 12, 9, true, 0, false, 0, A64_EXTEND_NONE, true},
    {0xfc400000, A64_ENCODING_LDUR_SIMD_UNSCALED_64, A64_OPCODE_LDUR,
     64, A64_MEMORY_OFFSET, 12, 9, true, 0, false, 0, A64_EXTEND_NONE, true},
    {0xfc604800, A64_ENCODING_LDR_SIMD_REGISTER_OFFSET_UXTW_64, A64_OPCODE_LDR,
     64, A64_MEMORY_OFFSET, 0, 0, false, 3, true, 32, A64_EXTEND_UXTW, true},
    {0xfc606800, A64_ENCODING_LDR_SIMD_REGISTER_OFFSET_LSL_64, A64_OPCODE_LDR,
     64, A64_MEMORY_OFFSET, 0, 0, false, 3, true, 64, A64_EXTEND_LSL, true},
    {0xfc60c800, A64_ENCODING_LDR_SIMD_REGISTER_OFFSET_SXTW_64, A64_OPCODE_LDR,
     64, A64_MEMORY_OFFSET, 0, 0, false, 3, true, 32, A64_EXTEND_SXTW, true},
    {0xfc60e800, A64_ENCODING_LDR_SIMD_REGISTER_OFFSET_SXTX_64, A64_OPCODE_LDR,
     64, A64_MEMORY_OFFSET, 0, 0, false, 3, true, 64, A64_EXTEND_SXTX, true},
    {0xfd000000, A64_ENCODING_STR_SIMD_UNSIGNED_OFFSET_64, A64_OPCODE_STR,
     64, A64_MEMORY_OFFSET, 10, 12, false, 3, false, 0, A64_EXTEND_NONE, false},
    {0xfc000c00, A64_ENCODING_STR_SIMD_PRE_INDEX_64, A64_OPCODE_STR,
     64, A64_MEMORY_PRE_INDEX, 12, 9, true, 0, false, 0, A64_EXTEND_NONE, false},
    {0xfc000400, A64_ENCODING_STR_SIMD_POST_INDEX_64, A64_OPCODE_STR,
     64, A64_MEMORY_POST_INDEX, 12, 9, true, 0, false, 0, A64_EXTEND_NONE, false},
    {0xfc000000, A64_ENCODING_STUR_SIMD_UNSCALED_64, A64_OPCODE_STUR,
     64, A64_MEMORY_OFFSET, 12, 9, true, 0, false, 0, A64_EXTEND_NONE, false},
    {0xfc204800, A64_ENCODING_STR_SIMD_REGISTER_OFFSET_UXTW_64, A64_OPCODE_STR,
     64, A64_MEMORY_OFFSET, 0, 0, false, 3, true, 32, A64_EXTEND_UXTW, false},
    {0xfc206800, A64_ENCODING_STR_SIMD_REGISTER_OFFSET_LSL_64, A64_OPCODE_STR,
     64, A64_MEMORY_OFFSET, 0, 0, false, 3, true, 64, A64_EXTEND_LSL, false},
    {0xfc20c800, A64_ENCODING_STR_SIMD_REGISTER_OFFSET_SXTW_64, A64_OPCODE_STR,
     64, A64_MEMORY_OFFSET, 0, 0, false, 3, true, 32, A64_EXTEND_SXTW, false},
    {0xfc20e800, A64_ENCODING_STR_SIMD_REGISTER_OFFSET_SXTX_64, A64_OPCODE_STR,
     64, A64_MEMORY_OFFSET, 0, 0, false, 3, true, 64, A64_EXTEND_SXTX, false},
    {0x3dc00000, A64_ENCODING_LDR_SIMD_UNSIGNED_OFFSET_128, A64_OPCODE_LDR,
     128, A64_MEMORY_OFFSET, 10, 12, false, 4, false, 0, A64_EXTEND_NONE, true},
    {0x3cc00c00, A64_ENCODING_LDR_SIMD_PRE_INDEX_128, A64_OPCODE_LDR,
     128, A64_MEMORY_PRE_INDEX, 12, 9, true, 0, false, 0, A64_EXTEND_NONE, true},
    {0x3cc00400, A64_ENCODING_LDR_SIMD_POST_INDEX_128, A64_OPCODE_LDR,
     128, A64_MEMORY_POST_INDEX, 12, 9, true, 0, false, 0, A64_EXTEND_NONE, true},
    {0x3cc00000, A64_ENCODING_LDUR_SIMD_UNSCALED_128, A64_OPCODE_LDUR,
     128, A64_MEMORY_OFFSET, 12, 9, true, 0, false, 0, A64_EXTEND_NONE, true},
    {0x3ce04800, A64_ENCODING_LDR_SIMD_REGISTER_OFFSET_UXTW_128, A64_OPCODE_LDR,
     128, A64_MEMORY_OFFSET, 0, 0, false, 4, true, 32, A64_EXTEND_UXTW, true},
    {0x3ce06800, A64_ENCODING_LDR_SIMD_REGISTER_OFFSET_LSL_128, A64_OPCODE_LDR,
     128, A64_MEMORY_OFFSET, 0, 0, false, 4, true, 64, A64_EXTEND_LSL, true},
    {0x3ce0c800, A64_ENCODING_LDR_SIMD_REGISTER_OFFSET_SXTW_128, A64_OPCODE_LDR,
     128, A64_MEMORY_OFFSET, 0, 0, false, 4, true, 32, A64_EXTEND_SXTW, true},
    {0x3ce0e800, A64_ENCODING_LDR_SIMD_REGISTER_OFFSET_SXTX_128, A64_OPCODE_LDR,
     128, A64_MEMORY_OFFSET, 0, 0, false, 4, true, 64, A64_EXTEND_SXTX, true},
    {0x3d800000, A64_ENCODING_STR_SIMD_UNSIGNED_OFFSET_128, A64_OPCODE_STR,
     128, A64_MEMORY_OFFSET, 10, 12, false, 4, false, 0, A64_EXTEND_NONE, false},
    {0x3c800c00, A64_ENCODING_STR_SIMD_PRE_INDEX_128, A64_OPCODE_STR,
     128, A64_MEMORY_PRE_INDEX, 12, 9, true, 0, false, 0, A64_EXTEND_NONE, false},
    {0x3c800400, A64_ENCODING_STR_SIMD_POST_INDEX_128, A64_OPCODE_STR,
     128, A64_MEMORY_POST_INDEX, 12, 9, true, 0, false, 0, A64_EXTEND_NONE, false},
    {0x3c800000, A64_ENCODING_STUR_SIMD_UNSCALED_128, A64_OPCODE_STUR,
     128, A64_MEMORY_OFFSET, 12, 9, true, 0, false, 0, A64_EXTEND_NONE, false},
    {0x3ca04800, A64_ENCODING_STR_SIMD_REGISTER_OFFSET_UXTW_128, A64_OPCODE_STR,
     128, A64_MEMORY_OFFSET, 0, 0, false, 4, true, 32, A64_EXTEND_UXTW, false},
    {0x3ca06800, A64_ENCODING_STR_SIMD_REGISTER_OFFSET_LSL_128, A64_OPCODE_STR,
     128, A64_MEMORY_OFFSET, 0, 0, false, 4, true, 64, A64_EXTEND_LSL, false},
    {0x3ca0c800, A64_ENCODING_STR_SIMD_REGISTER_OFFSET_SXTW_128, A64_OPCODE_STR,
     128, A64_MEMORY_OFFSET, 0, 0, false, 4, true, 32, A64_EXTEND_SXTW, false},
    {0x3ca0e800, A64_ENCODING_STR_SIMD_REGISTER_OFFSET_SXTX_128, A64_OPCODE_STR,
     128, A64_MEMORY_OFFSET, 0, 0, false, 4, true, 64, A64_EXTEND_SXTX, false},
};

/**
 * Verify a memory transfer's register bank, widths, mode, offsets, and access.
 *
 * @param variant Independently specified architectural case, not emitted data.
 * @param word Encoded word to decode at virtual byte address 0x4000.
 * @param target V-bank transfer number; 31 is ordinary.
 * @param base GPR base number; 31 is SP and never aliases a V register.
 * @param immediate Expected signed byte offset for immediate addressing.
 * @param index Expected GPR index number for register addressing.
 * @param scale_bit Encoded S bit, selecting zero or variant's scale in bits.
 */
static void check_transfer(const memory_case_t *variant, uint32_t word,
                            unsigned int target, unsigned int base, int64_t immediate,
                            unsigned int index, unsigned int scale_bit) {
    a64_insn_t insn;
    err_t error;
    err_clear(&error);
    assert(a64_decode(word, 0x4000, &insn, &error) == SUCCESS);
    assert(error.code == ERR_SUCCESS && insn.raw == word && insn.address == 0x4000);
    assert(insn.opcode == variant->opcode && insn.encoding == variant->encoding);
    assert(insn.operand_count == 2);
    assert(insn.attributes == (variant->load ? A64_ATTR_LOAD : A64_ATTR_STORE));
    const a64_operand_t *operand = &insn.operands[0];
    assert(operand->kind == A64_OPERAND_SIMD_REGISTER);
    assert(operand->access == (variant->load ? A64_ACCESS_WRITE : A64_ACCESS_READ));
    const a64_simd_reg_t *reg = &operand->value.simd_reg;
    assert(reg->number == target && reg->view == A64_SIMD_SCALAR);
    assert(reg->width == variant->width && reg->element_width == variant->width && reg->lane_count == 1);
    assert(insn.operands[1].kind == A64_OPERAND_MEMORY);
    assert(insn.operands[1].access == (variant->load ? A64_ACCESS_READ : A64_ACCESS_WRITE));
    const a64_memory_t *memory = &insn.operands[1].value.memory;
    assert(memory->access_width == variant->width && memory->mode == variant->mode);
    assert(memory->base.number == base && memory->base.width == 64);
    assert(memory->base.kind == (base == 31 ? A64_REG_SP : A64_REG_GENERAL));
    assert(memory->base_access == (variant->mode == A64_MEMORY_OFFSET ? A64_ACCESS_READ : A64_ACCESS_READ_WRITE));
    if (variant->register_offset) {
        assert(memory->offset.kind == A64_MEMORY_OFFSET_REGISTER);
        const a64_memory_register_offset_t *offset = &memory->offset.value.reg;
        assert(offset->reg.number == index && offset->reg.width == variant->index_width);
        assert(offset->reg.kind == (index == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
        assert(offset->extend == variant->extend);
        assert(offset->shift == (scale_bit ? variant->scale : 0));
    } else {
        assert(memory->offset.kind == A64_MEMORY_OFFSET_IMMEDIATE);
        assert(memory->offset.value.immediate == immediate);
    }
}

/**
 * Exhaust immediate fields and register tuples, including same-number banks.
 */
static void test_fields(void) {
    const unsigned int pairs[][2] = {{0, 1}, {0, 0}, {31, 31}, {31, 0}, {0, 31}, {30, 29}};
    for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        const memory_case_t *variant = &cases[c];
        if (variant->register_offset) {
            for (unsigned int scale = 0; scale < 2; scale++) {
                for (unsigned int target = 0; target < 32; target++) {
                    for (unsigned int base = 0; base < 32; base++) {
                        for (unsigned int index = 0; index < 32; index++) {
                            uint32_t word = variant->word | target | (base << 5) | (index << 16) | (scale << 12);
                            check_transfer(variant, word, target, base, 0, index, scale);
                        }
                    }
                }
            }
        } else {
            unsigned int limit = 1U << variant->field_width;
            for (unsigned int encoded = 0; encoded < limit; encoded++) {
                int64_t offset = encoded;
                if (variant->signed_offset && encoded >= limit / 2)
                    offset -= limit;
                offset *= INT64_C(1) << variant->scale;
                for (size_t pair = 0; pair < sizeof(pairs) / sizeof(pairs[0]); pair++) {
                    unsigned int target = pairs[pair][0], base = pairs[pair][1];
                    uint32_t word = variant->word | (encoded << variant->lsb) | (base << 5) | target;
                    check_transfer(variant, word, target, base, offset, 0, 0);
                }
            }
            /* All base/target numbers at extremes also cover cross-bank equality. */
            for (unsigned int target = 0; target < 32; target++) {
                for (unsigned int base = 0; base < 32; base++) {
                    uint32_t word = variant->word | (base << 5) | target;
                    check_transfer(variant, word, target, base, 0, 0, 0);
                }
            }
        }
        a64_insn_t insn;
        assert(a64_decode(variant->word | 0x3ff, 0, &insn, NULL) == SUCCESS);
    }
}

/**
 * Preserve output for unsupported B/H, literal, unprivileged and size neighbors.
 */
static void test_neighbors(void) {
    const uint32_t words[] = {0x3d400020, 0x7d000020, 0x1c000000, 0xfc400820,
                              0xfc600820, 0x7dc00020, 0xbdc00020};
    a64_insn_t insn, snapshot;
    memset(&insn, 0xa5, sizeof(insn));
    memcpy(&snapshot, &insn, sizeof(snapshot));
    for (size_t index = 0; index < sizeof(words) / sizeof(words[0]); index++) {
        err_t error;
        err_clear(&error);
        assert(a64_decode(words[index], 0, &insn, &error) == FAILURE);
        assert(error.code == ERR_UNSUPP);
        assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
        assert(a64_decode(words[index], 0, &insn, NULL) == FAILURE);
        assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
    }
}

/**
 * Run the independent SIMD contract checks.
 *
 * @return Zero after width/bank, field, scaling, and transactional error checks.
 */
int main(void) {
    test_fields();
    test_neighbors();
    puts("A64 SIMD single-register memory tests: PASSED");
    return 0;
}

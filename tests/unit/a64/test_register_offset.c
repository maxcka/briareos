/*
 * Independent checks of word/doubleword/byte/halfword register-offset forms.
 * Arm's local ISA_A64_xml_A_profile-2026-03.pdf describes STR (register) on
 * pages 768-769; narrow forms are on 456-457/460-461/772-773/776-777.
 * Neither these tests nor decoding execute a memory access.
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
    uint8_t width;
    uint8_t memory_bits;
    uint8_t scaled_shift;
    bool load;
    uint8_t index_width;
    a64_extend_t extend;
} register_offset_variant_t;

static const register_offset_variant_t variants[] = {
    {UINT32_C(0xb8606800), A64_OPCODE_LDR, A64_ENCODING_LDR_REGISTER_OFFSET_32,
     32, 32, 2, true, 64, A64_EXTEND_LSL},
    {UINT32_C(0xb8604800), A64_OPCODE_LDR, A64_ENCODING_LDR_REGISTER_OFFSET_UXTW_32,
     32, 32, 2, true, 32, A64_EXTEND_UXTW},
    {UINT32_C(0xb860c800), A64_OPCODE_LDR, A64_ENCODING_LDR_REGISTER_OFFSET_SXTW_32,
     32, 32, 2, true, 32, A64_EXTEND_SXTW},
    {UINT32_C(0xb860e800), A64_OPCODE_LDR, A64_ENCODING_LDR_REGISTER_OFFSET_SXTX_32,
     32, 32, 2, true, 64, A64_EXTEND_SXTX},
    {UINT32_C(0xb8206800), A64_OPCODE_STR, A64_ENCODING_STR_REGISTER_OFFSET_32,
     32, 32, 2, false, 64, A64_EXTEND_LSL},
    {UINT32_C(0xb8204800), A64_OPCODE_STR, A64_ENCODING_STR_REGISTER_OFFSET_UXTW_32,
     32, 32, 2, false, 32, A64_EXTEND_UXTW},
    {UINT32_C(0xb820c800), A64_OPCODE_STR, A64_ENCODING_STR_REGISTER_OFFSET_SXTW_32,
     32, 32, 2, false, 32, A64_EXTEND_SXTW},
    {UINT32_C(0xb820e800), A64_OPCODE_STR, A64_ENCODING_STR_REGISTER_OFFSET_SXTX_32,
     32, 32, 2, false, 64, A64_EXTEND_SXTX},
    {UINT32_C(0xf8606800), A64_OPCODE_LDR, A64_ENCODING_LDR_REGISTER_OFFSET_64,
     64, 64, 3, true, 64, A64_EXTEND_LSL},
    {UINT32_C(0xf8604800), A64_OPCODE_LDR, A64_ENCODING_LDR_REGISTER_OFFSET_UXTW_64,
     64, 64, 3, true, 32, A64_EXTEND_UXTW},
    {UINT32_C(0xf860c800), A64_OPCODE_LDR, A64_ENCODING_LDR_REGISTER_OFFSET_SXTW_64,
     64, 64, 3, true, 32, A64_EXTEND_SXTW},
    {UINT32_C(0xf860e800), A64_OPCODE_LDR, A64_ENCODING_LDR_REGISTER_OFFSET_SXTX_64,
     64, 64, 3, true, 64, A64_EXTEND_SXTX},
    {UINT32_C(0xf8206800), A64_OPCODE_STR, A64_ENCODING_STR_REGISTER_OFFSET_64,
     64, 64, 3, false, 64, A64_EXTEND_LSL},
    {UINT32_C(0xf8204800), A64_OPCODE_STR, A64_ENCODING_STR_REGISTER_OFFSET_UXTW_64,
     64, 64, 3, false, 32, A64_EXTEND_UXTW},
    {UINT32_C(0xf820c800), A64_OPCODE_STR, A64_ENCODING_STR_REGISTER_OFFSET_SXTW_64,
     64, 64, 3, false, 32, A64_EXTEND_SXTW},
    {UINT32_C(0xf820e800), A64_OPCODE_STR, A64_ENCODING_STR_REGISTER_OFFSET_SXTX_64,
     64, 64, 3, false, 64, A64_EXTEND_SXTX},
    {UINT32_C(0x38604800), A64_OPCODE_LDRB, A64_ENCODING_LDRB_REGISTER_OFFSET_UXTW,
     32, 8, 0, true, 32, A64_EXTEND_UXTW},
    {UINT32_C(0x38606800), A64_OPCODE_LDRB, A64_ENCODING_LDRB_REGISTER_OFFSET_LSL,
     32, 8, 0, true, 64, A64_EXTEND_LSL},
    {UINT32_C(0x3860c800), A64_OPCODE_LDRB, A64_ENCODING_LDRB_REGISTER_OFFSET_SXTW,
     32, 8, 0, true, 32, A64_EXTEND_SXTW},
    {UINT32_C(0x3860e800), A64_OPCODE_LDRB, A64_ENCODING_LDRB_REGISTER_OFFSET_SXTX,
     32, 8, 0, true, 64, A64_EXTEND_SXTX},
    {UINT32_C(0x38204800), A64_OPCODE_STRB, A64_ENCODING_STRB_REGISTER_OFFSET_UXTW,
     32, 8, 0, false, 32, A64_EXTEND_UXTW},
    {UINT32_C(0x38206800), A64_OPCODE_STRB, A64_ENCODING_STRB_REGISTER_OFFSET_LSL,
     32, 8, 0, false, 64, A64_EXTEND_LSL},
    {UINT32_C(0x3820c800), A64_OPCODE_STRB, A64_ENCODING_STRB_REGISTER_OFFSET_SXTW,
     32, 8, 0, false, 32, A64_EXTEND_SXTW},
    {UINT32_C(0x3820e800), A64_OPCODE_STRB, A64_ENCODING_STRB_REGISTER_OFFSET_SXTX,
     32, 8, 0, false, 64, A64_EXTEND_SXTX},
    {UINT32_C(0x78604800), A64_OPCODE_LDRH, A64_ENCODING_LDRH_REGISTER_OFFSET_UXTW,
     32, 16, 1, true, 32, A64_EXTEND_UXTW},
    {UINT32_C(0x78606800), A64_OPCODE_LDRH, A64_ENCODING_LDRH_REGISTER_OFFSET_LSL,
     32, 16, 1, true, 64, A64_EXTEND_LSL},
    {UINT32_C(0x7860c800), A64_OPCODE_LDRH, A64_ENCODING_LDRH_REGISTER_OFFSET_SXTW,
     32, 16, 1, true, 32, A64_EXTEND_SXTW},
    {UINT32_C(0x7860e800), A64_OPCODE_LDRH, A64_ENCODING_LDRH_REGISTER_OFFSET_SXTX,
     32, 16, 1, true, 64, A64_EXTEND_SXTX},
    {UINT32_C(0x78204800), A64_OPCODE_STRH, A64_ENCODING_STRH_REGISTER_OFFSET_UXTW,
     32, 16, 1, false, 32, A64_EXTEND_UXTW},
    {UINT32_C(0x78206800), A64_OPCODE_STRH, A64_ENCODING_STRH_REGISTER_OFFSET_LSL,
     32, 16, 1, false, 64, A64_EXTEND_LSL},
    {UINT32_C(0x7820c800), A64_OPCODE_STRH, A64_ENCODING_STRH_REGISTER_OFFSET_SXTW,
     32, 16, 1, false, 32, A64_EXTEND_SXTW},
    {UINT32_C(0x7820e800), A64_OPCODE_STRH, A64_ENCODING_STRH_REGISTER_OFFSET_SXTX,
     32, 16, 1, false, 64, A64_EXTEND_SXTX},
};

/**
 * Check all register roles at both scale settings against architectural values.
 *
 * Rt is the W/X load destination or store source; Rn is an X/SP address base and
 * Rm a W/X/ZR index whose width follows the extension option. Equal ordinary
 * register numbers are permitted because no base writeback occurs. The S bit
 * selects an index shift, not a byte offset.
 */
static void test_register_roles(void) {
    for (size_t v = 0; v < sizeof(variants) / sizeof(variants[0]); v++) {
        const register_offset_variant_t *variant = &variants[v];
        for (uint32_t scale = 0; scale < 2; scale++) {
            for (uint32_t rn = 0; rn < 32; rn++) {
                for (uint32_t rt = 0; rt < 32; rt++) {
                    for (uint32_t rm = 0; rm < 32; rm++) {
                        uint32_t word = variant->word | (rm << 16) |
                                        (scale << 12) | (rn << 5) | rt;
                        a64_insn_t insn;
                        err_t err;
                        err_clear(&err);
                        assert(a64_decode(word, UINT64_C(0x4000), &insn, &err) == SUCCESS);
                        assert(err.code == ERR_SUCCESS);
                        assert(insn.raw == word && insn.address == UINT64_C(0x4000));
                        assert(insn.opcode == variant->opcode);
                        assert(insn.encoding == variant->encoding);
                        assert(insn.attributes == (variant->load ? A64_ATTR_LOAD : A64_ATTR_STORE));
                        assert(insn.operand_count == 2);
                        const a64_operand_t *transfer = &insn.operands[0];
                        assert(transfer->kind == A64_OPERAND_REGISTER);
                        assert(transfer->access == (variant->load ? A64_ACCESS_WRITE : A64_ACCESS_READ));
                        assert(transfer->value.reg.number == rt);
                        assert(transfer->value.reg.width == variant->width);
                        assert(transfer->value.reg.kind == (rt == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
                        assert(insn.operands[1].kind == A64_OPERAND_MEMORY);
                        assert(insn.operands[1].access == (variant->load ? A64_ACCESS_READ : A64_ACCESS_WRITE));
                        const a64_memory_t *memory = &insn.operands[1].value.memory;
                        assert(memory->base.number == rn);
                        assert(memory->base.width == 64);
                        assert(memory->base.kind == (rn == 31 ? A64_REG_SP : A64_REG_GENERAL));
                        assert(memory->base_access == A64_ACCESS_READ);
                        assert(memory->mode == A64_MEMORY_OFFSET);
                        assert(memory->access_width == variant->memory_bits);
                        assert(memory->offset.kind == A64_MEMORY_OFFSET_REGISTER);
                        const a64_memory_register_offset_t *offset = &memory->offset.value.reg;
                        assert(offset->reg.number == rm);
                        assert(offset->reg.width == variant->index_width);
                        assert(offset->reg.kind == (rm == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
                        assert(offset->extend == variant->extend);
                        assert(offset->shift == (scale ? variant->scaled_shift : 0));
                    }
                }
            }
        }
        a64_insn_t insn;
        assert(a64_decode(variant->word | UINT32_C(0x1f03ff), 0, &insn, NULL) == SUCCESS);
    }
}

/**
 * Check unsupported patterns with and without error storage and preserve output.
 *
 * @param word Instruction word outside the current supported slice.
 */
static void assert_unsupported(uint32_t word) {
    a64_insn_t insn;
    a64_insn_t snapshot;
    err_t err;
    memset(&insn, 0xa5, sizeof(insn));
    memcpy(&snapshot, &insn, sizeof(insn));
    err_clear(&err);
    assert(a64_decode(word, 0, &insn, &err) == FAILURE);
    assert(err.code == ERR_UNSUPP);
    assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
    assert(a64_decode(word, 0, &insn, NULL) == FAILURE);
    assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
}

/** Keep reserved extension selectors and neighboring transfer sizes unsupported. */
static void test_unsupported_patterns(void) {
    for (size_t v = 0; v < sizeof(variants) / sizeof(variants[0]); v++) {
        for (uint32_t option = 0; option < 8; option++) {
            if ((option & 2) != 0)
                continue;
            for (uint32_t scale = 0; scale < 2; scale++) {
                /* All allocated options have bit 1 set: 010/011/110/111.
                 * Clear the matched option before constructing reserved neighbors. */
                uint32_t word = (variants[v].word & ~UINT32_C(0xe000)) |
                                (option << 13) | (scale << 12) | UINT32_C(0x20);
                assert_unsupported(word);
            }
        }
    }
    const uint32_t neighbors[] = {
        UINT32_C(0x38a06820), UINT32_C(0x38e06820), /* Signed byte loads. */
        UINT32_C(0x78a06820), UINT32_C(0x78e06820), /* Signed halfword loads. */
        UINT32_C(0x3c206820), UINT32_C(0x3c606820)  /* SIMD/FP transfers. */
    };
    for (size_t i = 0; i < sizeof(neighbors) / sizeof(neighbors[0]); i++)
        assert_unsupported(neighbors[i]);
}

/**
 * Run register-role, scaling, matching, and rollback checks.
 *
 * @return Zero after all assertions pass; failed assertions abort the test.
 */
int main(void) {
    test_register_roles();
    test_unsupported_patterns();
    puts("A64 register-offset tests: PASSED");
    return 0;
}

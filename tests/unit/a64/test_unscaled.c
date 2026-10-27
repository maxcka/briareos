/*
 * Independent W/X LDUR/STUR checks. The local instruction reference describes
 * LDUR on page 529 and STUR on page 813. Decoding retains signed byte offsets
 * and access roles; it does not perform the memory operation.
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
    bool load;
} unscaled_variant_t;

static const unscaled_variant_t variants[] = {
    {UINT32_C(0xb8400000), A64_OPCODE_LDUR, A64_ENCODING_LDUR_IMMEDIATE_32, 32, true},
    {UINT32_C(0xf8400000), A64_OPCODE_LDUR, A64_ENCODING_LDUR_IMMEDIATE_64, 64, true},
    {UINT32_C(0xb8000000), A64_OPCODE_STUR, A64_ENCODING_STUR_IMMEDIATE_32, 32, false},
    {UINT32_C(0xf8000000), A64_OPCODE_STUR, A64_ENCODING_STUR_IMMEDIATE_64, 64, false}
};

/**
 * Decode an unscaled word and check all typed operand/access properties.
 *
 * Offset and transfer width have different units: imm9 is signed bytes, and
 * access_width is 32/64 data bits. The base is always read-only X/SP, allowing
 * ordinary Rt == Rn without any indexed-writeback overlap constraint.
 *
 * @param variant Expected operation, exact encoding, and transfer width.
 * @param offset Signed byte offset in the architectural imm9 range.
 * @param rt Transfer register number; 31 denotes WZR/XZR.
 * @param rn Address base register number; 31 denotes SP.
 */
static void assert_unscaled(const unscaled_variant_t *variant, int32_t offset,
                            uint32_t rt, uint32_t rn) {
    /* Encode negative imm9 values through unsigned masking, without signed shifts. */
    uint32_t imm9 = ((uint32_t)offset & UINT32_C(0x1ff)) << 12;
    uint32_t word = variant->word | imm9 | (rn << 5) | rt;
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
    assert(memory->access_width == variant->width);
    assert(memory->offset.kind == A64_MEMORY_OFFSET_IMMEDIATE);
    assert(memory->offset.value.immediate == offset);
}

/** Check every byte offset with general registers, overlap, SP, and ZR. */
static void test_offsets_and_registers(void) {
    const uint32_t registers[][2] = {
        {0, 1}, {30, 29}, {5, 5}, {31, 0}, {0, 31}, {31, 31}
    };
    const int32_t boundaries[] = {-256, -1, 0, 1, 255};

    for (size_t v = 0; v < sizeof(variants) / sizeof(variants[0]); v++) {
        for (int32_t offset = -256; offset <= 255; offset++) {
            for (size_t pair = 0; pair < sizeof(registers) / sizeof(registers[0]); pair++)
                assert_unscaled(&variants[v], offset, registers[pair][0], registers[pair][1]);
        }
        /* All register pairs, including ordinary aliases, must succeed at the
         * limits and around zero. Writeback hooks must not leak into this mode. */
        for (size_t i = 0; i < sizeof(boundaries) / sizeof(boundaries[0]); i++) {
            for (uint32_t rn = 0; rn < 32; rn++) {
                for (uint32_t rt = 0; rt < 32; rt++)
                    assert_unscaled(&variants[v], boundaries[i], rt, rn);
            }
        }
        a64_insn_t insn;
        assert(a64_decode(variants[v].word | UINT32_C(0x3ff), 0, &insn, NULL) == SUCCESS);
        assert(insn.operands[1].value.memory.base_access == A64_ACCESS_READ);
    }
}

/** Distinguish signed unscaled, writeback, and unsigned-offset encodings. */
static void test_addressing_modes(void) {
    const struct {
        uint32_t word;
        a64_encoding_t encoding;
        a64_memory_mode_t mode;
    } cases[] = {
        {UINT32_C(0xf8400020), A64_ENCODING_LDUR_IMMEDIATE_64, A64_MEMORY_OFFSET},
        {UINT32_C(0xf8000020), A64_ENCODING_STUR_IMMEDIATE_64, A64_MEMORY_OFFSET},
        {UINT32_C(0xf8400420), A64_ENCODING_LDR_IMMEDIATE_POST_INDEX_64, A64_MEMORY_POST_INDEX},
        {UINT32_C(0xf8000420), A64_ENCODING_STR_IMMEDIATE_POST_INDEX_64, A64_MEMORY_POST_INDEX},
        {UINT32_C(0xf8400c20), A64_ENCODING_LDR_IMMEDIATE_PRE_INDEX_64, A64_MEMORY_PRE_INDEX},
        {UINT32_C(0xf8000c20), A64_ENCODING_STR_IMMEDIATE_PRE_INDEX_64, A64_MEMORY_PRE_INDEX},
        {UINT32_C(0xf9400020), A64_ENCODING_LDR_IMMEDIATE_UNSIGNED_OFFSET_64, A64_MEMORY_OFFSET},
        {UINT32_C(0xf9000020), A64_ENCODING_STR_IMMEDIATE_UNSIGNED_OFFSET_64, A64_MEMORY_OFFSET}
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        a64_insn_t insn;
        err_t err;
        err_clear(&err);
        assert(a64_decode(cases[i].word, 0, &insn, &err) == SUCCESS);
        assert(insn.encoding == cases[i].encoding);
        const a64_memory_t *memory = &insn.operands[1].value.memory;
        assert(memory->mode == cases[i].mode);
        assert(memory->base_access == (cases[i].mode == A64_MEMORY_OFFSET ?
                                      A64_ACCESS_READ : A64_ACCESS_READ_WRITE));
    }
}

/** Reject neighboring sizes and unprivileged modes without modifying output. */
static void test_unsupported_neighbors(void) {
    const uint32_t words[] = {
        UINT32_C(0x38400020), UINT32_C(0x38000020), /* LDURB/STURB. */
        UINT32_C(0x78400020), UINT32_C(0x78000020), /* LDURH/STURH. */
        UINT32_C(0xb8800020),                     /* LDURSW. */
        UINT32_C(0x3c400020), UINT32_C(0x3c000020), /* SIMD/FP. */
        UINT32_C(0xb8400820), UINT32_C(0xb8000820), /* W LDTR/STTR. */
        UINT32_C(0xf8400820), UINT32_C(0xf8000820)  /* X LDTR/STTR. */
    };
    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        a64_insn_t insn;
        a64_insn_t snapshot;
        err_t err;
        memset(&insn, 0xa5, sizeof(insn));
        memcpy(&snapshot, &insn, sizeof(insn));
        err_clear(&err);
        assert(a64_decode(words[i], 0, &insn, &err) == FAILURE);
        assert(err.code == ERR_UNSUPP);
        assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
        assert(a64_decode(words[i], 0, &insn, NULL) == FAILURE);
        assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
    }
}

/**
 * Run independent unscaled operand, matching, and error checks.
 *
 * @return Zero after all assertions pass; failed assertions abort the test.
 */
int main(void) {
    test_offsets_and_registers();
    test_addressing_modes();
    test_unsupported_neighbors();
    puts("A64 unscaled load/store tests: PASSED");
    return 0;
}

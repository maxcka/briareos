/*
 * Exercise W/X LDR/STR and byte/halfword writeback through the production decoder.
 * Expectations follow LDR (immediate), pages 446-447, and STR (immediate),
 * pages 765-766 of ISA_A64_xml_A_profile-2026-03.pdf, not generated metadata.
 * Narrow forms follow pages 454-455/458-459/770-771/774-775.
 * These tests inspect decoded descriptions; they never execute memory accesses.
 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/a64.h"

typedef struct {
    uint32_t word;
    a64_encoding_t encoding;
    a64_memory_mode_t mode;
    uint8_t width;
    uint8_t memory_bits;
    a64_opcode_t opcode;
    bool load;
} indexed_memory_variant_t;

/* The instruction diagrams select W/X transfers with size=10/11; bit 21 is zero.
 * Size=00/01 instead selects byte/halfword accesses through W transfers.
 * Bits 11:10 distinguish post-index (01) from pre-index (11).
 */
static const indexed_memory_variant_t variants[] = {
    {UINT32_C(0xf8000400), A64_ENCODING_STR_IMMEDIATE_POST_INDEX_64,
     A64_MEMORY_POST_INDEX, 64, 64, A64_OPCODE_STR, false},
    {UINT32_C(0xf8000c00), A64_ENCODING_STR_IMMEDIATE_PRE_INDEX_64,
     A64_MEMORY_PRE_INDEX, 64, 64, A64_OPCODE_STR, false},
    {UINT32_C(0xf8400400), A64_ENCODING_LDR_IMMEDIATE_POST_INDEX_64,
     A64_MEMORY_POST_INDEX, 64, 64, A64_OPCODE_LDR, true},
    {UINT32_C(0xf8400c00), A64_ENCODING_LDR_IMMEDIATE_PRE_INDEX_64,
     A64_MEMORY_PRE_INDEX, 64, 64, A64_OPCODE_LDR, true},
    {UINT32_C(0xb8000400), A64_ENCODING_STR_IMMEDIATE_POST_INDEX_32,
     A64_MEMORY_POST_INDEX, 32, 32, A64_OPCODE_STR, false},
    {UINT32_C(0xb8000c00), A64_ENCODING_STR_IMMEDIATE_PRE_INDEX_32,
     A64_MEMORY_PRE_INDEX, 32, 32, A64_OPCODE_STR, false},
    {UINT32_C(0xb8400400), A64_ENCODING_LDR_IMMEDIATE_POST_INDEX_32,
     A64_MEMORY_POST_INDEX, 32, 32, A64_OPCODE_LDR, true},
    {UINT32_C(0xb8400c00), A64_ENCODING_LDR_IMMEDIATE_PRE_INDEX_32,
     A64_MEMORY_PRE_INDEX, 32, 32, A64_OPCODE_LDR, true},
    {UINT32_C(0x38400c00), A64_ENCODING_LDRB_IMMEDIATE_PRE_INDEX,
     A64_MEMORY_PRE_INDEX, 32, 8, A64_OPCODE_LDRB, true},
    {UINT32_C(0x38400400), A64_ENCODING_LDRB_IMMEDIATE_POST_INDEX,
     A64_MEMORY_POST_INDEX, 32, 8, A64_OPCODE_LDRB, true},
    {UINT32_C(0x38000c00), A64_ENCODING_STRB_IMMEDIATE_PRE_INDEX,
     A64_MEMORY_PRE_INDEX, 32, 8, A64_OPCODE_STRB, false},
    {UINT32_C(0x38000400), A64_ENCODING_STRB_IMMEDIATE_POST_INDEX,
     A64_MEMORY_POST_INDEX, 32, 8, A64_OPCODE_STRB, false},
    {UINT32_C(0x78400c00), A64_ENCODING_LDRH_IMMEDIATE_PRE_INDEX,
     A64_MEMORY_PRE_INDEX, 32, 16, A64_OPCODE_LDRH, true},
    {UINT32_C(0x78400400), A64_ENCODING_LDRH_IMMEDIATE_POST_INDEX,
     A64_MEMORY_POST_INDEX, 32, 16, A64_OPCODE_LDRH, true},
    {UINT32_C(0x78000c00), A64_ENCODING_STRH_IMMEDIATE_PRE_INDEX,
     A64_MEMORY_PRE_INDEX, 32, 16, A64_OPCODE_STRH, false},
    {UINT32_C(0x78000400), A64_ENCODING_STRH_IMMEDIATE_POST_INDEX,
     A64_MEMORY_POST_INDEX, 32, 16, A64_OPCODE_STRH, false},
};

/**
 * Decode a permitted indexed load/store and check its typed operands and access.
 *
 * Loads write Rt and read memory; stores read Rt and write memory. The X/SP
 * base is read and written for both modes, at either transfer width.
 * The signed immediate describes a byte offset; no transfer-size scaling or
 * effective-address calculation occurs during decoding.
 *
 * @param variant Expected exact encoding and pre/post-index mode.
 * @param word Encoded instruction to decode at virtual address 0x4000.
 * @param transfer Expected transfer register number, with 31 denoting WZR/XZR.
 * @param base Expected base register number, with 31 denoting SP.
 * @param offset Expected signed byte displacement.
 */
static void assert_decoded_transfer(const indexed_memory_variant_t *variant,
                                    uint32_t word, uint32_t transfer, uint32_t base,
                                    int64_t offset) {
    a64_insn_t insn;
    err_t err;

    err_clear(&err);
    assert(a64_decode(word, UINT64_C(0x4000), &insn, &err) == SUCCESS);
    assert(err.code == ERR_SUCCESS);
    assert(insn.raw == word);
    assert(insn.address == UINT64_C(0x4000));
    assert(insn.opcode == variant->opcode);
    assert(insn.encoding == variant->encoding);
    assert(insn.attributes == (variant->load ? A64_ATTR_LOAD : A64_ATTR_STORE));
    assert(insn.operand_count == 2);

    const a64_operand_t *reg_operand = &insn.operands[0];
    assert(reg_operand->kind == A64_OPERAND_REGISTER);
    assert(reg_operand->access == (variant->load ? A64_ACCESS_WRITE : A64_ACCESS_READ));
    assert(reg_operand->value.reg.number == transfer);
    assert(reg_operand->value.reg.width == variant->width);
    assert(reg_operand->value.reg.kind ==
           (transfer == 31 ? A64_REG_ZERO : A64_REG_GENERAL));

    const a64_operand_t *memory_operand = &insn.operands[1];
    assert(memory_operand->kind == A64_OPERAND_MEMORY);
    assert(memory_operand->access == (variant->load ? A64_ACCESS_READ : A64_ACCESS_WRITE));
    const a64_memory_t *memory = &memory_operand->value.memory;
    assert(memory->mode == variant->mode);
    assert(memory->access_width == variant->memory_bits);
    assert(memory->base_access == A64_ACCESS_READ_WRITE);
    assert(memory->base.number == base);
    assert(memory->base.width == 64);
    assert(memory->base.kind == (base == 31 ? A64_REG_SP : A64_REG_GENERAL));
    assert(memory->offset.kind == A64_MEMORY_OFFSET_IMMEDIATE);
    assert(memory->offset.value.immediate == offset);
}

/**
 * Require a failed decode to preserve every byte of caller-owned output.
 *
 * @param word Encoded instruction expected to fail validation or matching.
 * @param code Expected decoder error; also check failure with no error object.
 * @param message Expected diagnostic fragment; NULL checks only the error code.
 */
static void assert_decode_failure(uint32_t word, err_code_t code, const char *message) {
    a64_insn_t insn;
    a64_insn_t snapshot;
    err_t err;

    memset(&insn, 0xa5, sizeof(insn));
    memcpy(&snapshot, &insn, sizeof(insn));
    err_clear(&err);
    assert(a64_decode(word, 0, &insn, &err) == FAILURE);
    assert(err.code == code);
    if (message != NULL)
        assert(strstr(err.msg, message) != NULL);
    assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);

    assert(a64_decode(word, 0, &insn, NULL) == FAILURE);
    assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
}

/**
 * Check every signed imm9 value with ordinary registers and each SP/ZR role.
 *
 * The non-aligned offsets prove these are signed bytes rather than scaled
 * transfer counts. Zero-offset forms at both widths must retain writeback.
 */
static void test_all_byte_offsets(void) {
    const uint32_t registers[][2] = {
        {0, 1}, {30, 29}, {31, 0}, {0, 31}, {31, 31}
    };
    size_t checked = 0;

    for (size_t mode = 0; mode < sizeof(variants) / sizeof(variants[0]); mode++) {
        for (int32_t offset = -256; offset <= 255; offset++) {
            /* imm9 is a two's-complement field at bits 20:12. Convert before
             * masking so constructing negative cases uses no signed shift.
             */
            uint32_t encoded = ((uint32_t)offset & UINT32_C(0x1ff)) << 12;
            for (size_t pair = 0; pair < sizeof(registers) / sizeof(registers[0]); pair++) {
                uint32_t transfer = registers[pair][0];
                uint32_t base = registers[pair][1];
                uint32_t word = variants[mode].word | encoded | (base << 5) | transfer;

                assert_decoded_transfer(&variants[mode], word, transfer, base, offset);
                checked++;
            }
        }
    }
    assert(checked == 40960);
}

/**
 * Check every transfer/base pair at signed limits, zero, and adjacent offsets.
 *
 * Ordinary Rn == Rt is rejected even when the writeback offset is zero.
 * Number 31 is exempt because SP and WZR/XZR have distinct architectural roles.
 */
static void test_register_combinations(void) {
    const int32_t offsets[] = {-256, -1, 0, 1, 255};
    size_t rejected = 0;

    for (size_t mode = 0; mode < sizeof(variants) / sizeof(variants[0]); mode++) {
        for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
            uint32_t encoded = ((uint32_t)offsets[i] & UINT32_C(0x1ff)) << 12;
            for (uint32_t base = 0; base < 32; base++) {
                for (uint32_t transfer = 0; transfer < 32; transfer++) {
                    uint32_t word = variants[mode].word | encoded | (base << 5) | transfer;

                    if (base == transfer && base != 31) {
                        assert_decode_failure(word, ERR_A64_UNPREDICTABLE,
                                              variants[mode].load ? "load immediate writeback" :
                                                                    "store immediate writeback");
                        rejected++;
                    } else {
                        assert_decoded_transfer(&variants[mode], word, transfer, base, offsets[i]);
                    }
                }
            }
        }
        a64_insn_t insn;
        assert(a64_decode(variants[mode].word | UINT32_C(0x3ff), 0,
                          &insn, NULL) == SUCCESS);
        assert(insn.operands[0].value.reg.kind == A64_REG_ZERO);
        assert(insn.operands[1].value.memory.base.kind == A64_REG_SP);
    }
    assert(rejected == 2480);
}

/**
 * Keep neighboring transfer sizes, SIMD, and unsupported address modes outside
 * the supported descriptors, preserving output when no descriptor matches.
 */
static void test_unsupported_neighbors(void) {
    const uint32_t unsupported[] = {
        UINT32_C(0x38800420), UINT32_C(0x38c00c20), /* Signed byte loads. */
        UINT32_C(0x78800420), UINT32_C(0x78c00c20), /* Signed halfword loads. */
        UINT32_C(0x38000820), UINT32_C(0x78400820), /* Narrow unprivileged. */
        UINT32_C(0x3c000420), UINT32_C(0x3c000c20), /* SIMD/FP STR writeback. */
        UINT32_C(0x3c400420), UINT32_C(0x3c400c20), /* SIMD/FP LDR writeback. */
        UINT32_C(0xf8000820),                     /* STTR: unprivileged. */
        UINT32_C(0xf8400820)                      /* LDTR: unprivileged. */
    };

    for (size_t i = 0; i < sizeof(unsupported) / sizeof(unsupported[0]); i++)
        assert_decode_failure(unsupported[i], ERR_UNSUPP, NULL);
}

/**
 * Run independent value, validity, and rollback checks for indexed memory.
 *
 * @return Zero after all assertions pass; a failed assertion aborts the test.
 */
int main(void) {
    test_all_byte_offsets();
    test_register_combinations();
    test_unsupported_neighbors();
    puts("A64 indexed memory tests: PASSED");
    return 0;
}

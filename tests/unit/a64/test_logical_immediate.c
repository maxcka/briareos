/* Expected masks enumerate bit patterns independently of DecodeBitMasks. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/a64.h"
#include "a64/internal/a64.h"

_Static_assert(A64_OPERAND_SHIFTED_IMMEDIATE == 8, "preserve previous operand tags");
_Static_assert(A64_OPERAND_BITMASK_IMMEDIATE == 9, "append the unsigned mask tag");

typedef struct {
    bool valid;
    uint64_t mask;
} expected_mask_t;

typedef struct {
    uint32_t word;
    a64_opcode_t opcode;
    a64_encoding_t encoding;
    bool flags;
} mask_variant_t;

static const mask_variant_t variants[] = {
    {0x12000000, A64_OPCODE_AND, A64_ENCODING_AND_IMMEDIATE, false},
    {0x32000000, A64_OPCODE_ORR, A64_ENCODING_ORR_IMMEDIATE, false},
    {0x52000000, A64_OPCODE_EOR, A64_ENCODING_EOR_IMMEDIATE, false},
    {0x72000000, A64_OPCODE_ANDS, A64_ENCODING_ANDS_IMMEDIATE, true}
};

/**
 * Enumerate legal encoded masks by element sizes and individual output bits.
 *
 * This control starts from every possible repeated pattern of a rotated run of
 * ones. It does not find a highest set bit or use production rotation code.
 * Unvisited selector tuples are reserved. High immr bits repeat the same mask.
 *
 * @param width Destination size in bits, 32 or 64.
 * @param expected Caller-owned table, cleared then populated for this width.
 */
static void build_expectations(unsigned int width, expected_mask_t expected[2][64][64]) {
    memset(expected, 0, 2 * 64 * 64 * sizeof(expected_mask_t));
    for (unsigned int size = 2; size <= width; size *= 2) {
        unsigned int n = size == 64 ? 1 : 0;
        for (unsigned int ones = 1; ones < size; ones++) {
            unsigned int s = ((~(size * 2 - 1)) & 63U) | (ones - 1);
            for (unsigned int rotation = 0; rotation < size; rotation++) {
                uint64_t mask = 0;
                for (unsigned int bit = 0; bit < width; bit++) {
                    if ((bit + rotation) % size < ones)
                        mask |= UINT64_C(1) << bit;
                }
                for (unsigned int r = rotation; r < 64; r += size) {
                    assert(!expected[n][r][s].valid);
                    expected[n][r][s] = (expected_mask_t){true, mask};
                }
            }
        }
    }
}

/**
 * Check decoded masks, roles, and errors against a caller-supplied expectation.
 *
 * @param variant Operation and flag identity.
 * @param width Register width in bits.
 * @param n Encoded N selector.
 * @param r Encoded immr selector, including ignored upper bits.
 * @param s Encoded imms selector.
 * @param rd Destination register number; 31 is SP/WSP except for ANDS.
 * @param rn Source register number; 31 is always ZR.
 * @param expected Independent validity and expanded-mask control.
 */
static void check_mask(const mask_variant_t *variant, unsigned int width,
                       unsigned int n, unsigned int r, unsigned int s,
                       unsigned int rd, unsigned int rn, expected_mask_t expected) {
    uint32_t word = variant->word | (width == 64 ? UINT32_C(0x80000000) : 0) |
                    (n << 22) | (r << 16) | (s << 10) | (rn << 5) | rd;
    a64_insn_t instruction, snapshot;
    err_t error;

    err_clear(&error);
    if (!expected.valid) {
        memset(&instruction, 0xa5, sizeof(instruction));
        memcpy(&snapshot, &instruction, sizeof(snapshot));
        assert(a64_decode(word, 0x4000, &instruction, &error) == FAILURE);
        assert(error.code == ERR_A64_UNALLOCATED);
        assert(memcmp(&instruction, &snapshot, sizeof(instruction)) == 0);
        assert(a64_decode(word, 0x4000, &instruction, NULL) == FAILURE);
        assert(memcmp(&instruction, &snapshot, sizeof(instruction)) == 0);
        return;
    }
    assert(a64_decode(word, 0x4000, &instruction, &error) == SUCCESS);
    assert(error.code == ERR_SUCCESS);
    assert(instruction.raw == word && instruction.address == 0x4000);
    assert(instruction.opcode == variant->opcode && instruction.encoding == variant->encoding);
    assert(instruction.attributes == (variant->flags ? A64_ATTR_SETS_FLAGS : A64_ATTR_NONE));
    assert(instruction.operand_count == 3);
    for (size_t index = 0; index < 2; index++) {
        const a64_operand_t *operand = &instruction.operands[index];
        unsigned int number = index == 0 ? rd : rn;
        a64_reg_kind_t special = index == 0 && !variant->flags ? A64_REG_SP : A64_REG_ZERO;
        assert(operand->kind == A64_OPERAND_REGISTER);
        assert(operand->access == (index == 0 ? A64_ACCESS_WRITE : A64_ACCESS_READ));
        assert(operand->value.reg.number == number && operand->value.reg.width == width);
        assert(operand->value.reg.kind == (number == 31 ? special : A64_REG_GENERAL));
    }
    assert(instruction.operands[2].kind == A64_OPERAND_BITMASK_IMMEDIATE);
    assert(instruction.operands[2].access == A64_ACCESS_READ);
    assert(instruction.operands[2].value.bitmask == expected.mask);
}

/**
 * Test all 8,192 selector tuples per width/operation, including reserved words.
 */
static void test_all_selectors(void) {
    static expected_mask_t expected[2][64][64];
    static const unsigned int registers[][2] = {{0, 1}, {31, 0}, {0, 31}, {31, 31}, {5, 5}};
    for (unsigned int width = 32; width <= 64; width += 32) {
        build_expectations(width, expected);
        size_t valid = 0;
        for (unsigned int n = 0; n < 2; n++) {
            for (unsigned int r = 0; r < 64; r++) {
                for (unsigned int s = 0; s < 64; s++) {
                    valid += expected[n][r][s].valid;
                    for (size_t variant = 0; variant < sizeof(variants) / sizeof(variants[0]); variant++) {
                        for (size_t pair = 0; pair < sizeof(registers) / sizeof(registers[0]); pair++)
                            check_mask(&variants[variant], width, n, r, s,
                                       registers[pair][0], registers[pair][1], expected[n][r][s]);
                    }
                }
            }
        }
        assert(valid == (width == 32 ? 3648 : 7680));
        /* A one-bit run rotated once selects the width's high bit. */
        expected_mask_t high = {true, UINT64_C(1) << (width - 1)};
        for (size_t variant = 0; variant < sizeof(variants) / sizeof(variants[0]); variant++) {
            for (unsigned int rd = 0; rd < 32; rd++) {
                for (unsigned int rn = 0; rn < 32; rn++)
                    check_mask(&variants[variant], width, width == 64, 1, 0, rd, rn, high);
            }
            a64_insn_t instruction;
            assert(a64_decode(variants[variant].word, 0, &instruction, NULL) == SUCCESS);
        }
    }
    check_mask(&variants[0], 64, 0, 0, 39, 0, 1,
               (expected_mask_t){true, UINT64_C(0x00ff00ff00ff00ff)});
    check_mask(&variants[0], 64, 0, 1, 60, 0, 1,
               (expected_mask_t){true, UINT64_C(0xaaaaaaaaaaaaaaaa)});
    check_mask(&variants[0], 64, 1, 0, 62, 0, 1,
               (expected_mask_t){true, UINT64_C(0x7fffffffffffffff)});
}

/**
 * Preserve unsigned high-bit formatting for caller-built and decoded operands.
 */
static void test_unsigned_format(void) {
    a64_insn_t instruction = {
        .opcode = A64_OPCODE_AND, .operand_count = 3,
        .operands = {
            {.kind = A64_OPERAND_REGISTER, .value.reg = {0, 64, A64_REG_GENERAL}},
            {.kind = A64_OPERAND_REGISTER, .value.reg = {1, 64, A64_REG_GENERAL}},
            {.kind = A64_OPERAND_BITMASK_IMMEDIATE, .value.bitmask = UINT64_C(0x8000000000000000)}
        }
    };
    FILE *out = tmpfile();
    char text[100];
    assert(out != NULL);
    assert(a64_fprint_insn(out, &instruction, NULL) == SUCCESS);
    rewind(out);
    assert(fgets(text, sizeof(text), out) != NULL);
    assert(strcmp(text, "and x0, x1, #0x8000000000000000\n") == 0);
    assert(fclose(out) == 0);

    out = fopen("/dev/full", "w");
    assert(out != NULL);
    assert(setvbuf(out, NULL, _IONBF, 0) == 0);
    /* An output failure remains a formatter error for mask instructions. */
    assert(a64_fprint_insn(out, &instruction, NULL) == FAILURE);
    fclose(out);
}

/**
 * Reject invalid recipes, fixed/overlapping fields, and non-read-only access.
 */
static void test_metadata(void) {
    const a64_operand_desc_t valid = {
        .kind = A64_OPERAND_BITMASK_IMMEDIATE, .access = A64_ACCESS_READ,
        .data.bitmask = {.n_lsb = 22, .immr_lsb = 16, .imms_lsb = 10,
                         .width_rule = A64_WIDTH_FROM_SF}
    };
    a64_operand_desc_t operand = valid;
    a64_decode_desc_t descriptor = {
        .mask = 0x7f800000, .value = 0x12000000, .opcode = A64_OPCODE_AND,
        .encoding = A64_ENCODING_AND_IMMEDIATE, .operand_descs = &operand, .operand_count = 1
    };
    a64_decode_node_t node = {
        .mask = 0x7f800000, .value = 0x12000000, .kind = A64_DECODE_NODE_LEAF,
        .data.leaf = {.descriptors = &descriptor, .descriptor_count = 1}
    };
    err_t error;
    uint32_t used = 0x1234;
    assert(a64_validate_decode_nodes(&node, 1, NULL) == SUCCESS);
    for (unsigned int index = 0; index < 9; index++) {
        operand = valid;
        switch (index) {
            case 0: operand.access = A64_ACCESS_WRITE; break;
            case 1: operand.data.bitmask.width_rule = A64_WIDTH_NONE; break;
            case 2: operand.data.bitmask.n_lsb = 32; break;
            case 3: operand.data.bitmask.immr_lsb = 27; break;
            case 4: operand.data.bitmask.imms_lsb = 27; break;
            case 5: operand.data.bitmask.imms_lsb = 16; break;
            case 6: operand.data.bitmask.n_lsb = 16; break;
            case 7: operand.data.bitmask.n_lsb = 31; break;
            case 8: operand.data.bitmask.n_lsb = 24; break;
        }
        err_clear(&error);
        assert(a64_validate_decode_nodes(&node, 1, &error) == FAILURE);
        assert(error.code == ERR_INTERNAL);
        assert(a64_validate_decode_nodes(&node, 1, NULL) == FAILURE);
    }
    assert(a64_validate_bitmask_immediate_desc(NULL, &used, NULL) == FAILURE);
    assert(used == 0x1234);
    assert(a64_validate_bitmask_immediate_desc(&valid.data.bitmask, NULL, NULL) == FAILURE);
    operand = valid;
    operand.data.bitmask.n_lsb = 31;
    assert(a64_validate_bitmask_immediate_desc(&operand.data.bitmask, &used, NULL) == FAILURE);
    assert(used == 0x1234);
    for (unsigned int width = A64_WIDTH_32; width <= A64_WIDTH_64; width++) {
        operand = valid;
        operand.data.bitmask.width_rule = (a64_width_rule_t)width;
        assert(a64_validate_decode_nodes(&node, 1, NULL) == SUCCESS);
    }
}

/**
 * Verify unsigned mask expansion, reserved words, roles, formatting and metadata.
 *
 * @return Zero after every assertion passes.
 */
int main(void) {
    test_all_selectors();
    test_unsigned_format();
    test_metadata();
    puts("A64 logical-immediate tests: PASSED");
    return 0;
}

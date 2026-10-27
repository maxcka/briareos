#include <assert.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/internal/a64.h"

/**
 * Check split-field/sign limits, all Rd values, PC/page boundaries, and wrapping.
 * Expected displacements are literal byte counts independent of decoder metadata.
 */
static void test_constructed_addresses(void) {
    static const struct {
        uint32_t bits;
        int64_t adr;
        int64_t adrp;
    } offsets[] = {
        {0x00000000, 0, 0},
        {0x20000000, 1, 4096},
        {0x40000000, 2, 8192},
        {0x60000000, 3, 12288},
        {0x00000020, 4, 16384},
        {0x60ffffe0, -1, -4096},
        {0x40ffffe0, -2, -8192},
        {0x20ffffe0, -3, -12288},
        {0x00ffffe0, -4, -16384},
        {0x00800000, -1048576, -INT64_C(4294967296)},
        {0x607fffe0, 1048575, INT64_C(4294963200)}
    };
    static const struct {
        uint64_t pc;
        uint64_t page;
    } addresses[] = {
        {0, 0}, {1, 0}, {0xfff, 0}, {0x1000, 0x1000},
        {0x1ffc, 0x1000}, {0x2000, 0x2000},
        {UINT64_C(0xfffffffffffffffc), UINT64_C(0xfffffffffffff000)},
        {UINT64_MAX, UINT64_C(0xfffffffffffff000)}
    };
    a64_insn_t insn;
    err_t err;

    for (unsigned int page_relative = 0; page_relative < 2; page_relative++) {
        for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
            int64_t displacement = page_relative ? offsets[i].adrp : offsets[i].adr;
            for (size_t j = 0; j < sizeof(addresses) / sizeof(addresses[0]); j++) {
                uint64_t base = page_relative ? addresses[j].page : addresses[j].pc;
                uint64_t expected = base + (uint64_t)displacement;
                for (unsigned int rd = 0; rd < 32; rd++) {
                    uint32_t word = (page_relative ? 0x90000000 : 0x10000000) |
                                    offsets[i].bits | rd;
                    const a64_operand_t *operand = &insn.operands[1];

                    err_clear(&err);
                    assert(a64_decode(word, addresses[j].pc, &insn, &err) == SUCCESS);
                    assert(err.code == ERR_SUCCESS);
                    assert(insn.raw == word && insn.address == addresses[j].pc);
                    assert(insn.opcode == (page_relative ? A64_OPCODE_ADRP : A64_OPCODE_ADR));
                    assert(insn.encoding == (page_relative ? A64_ENCODING_ADRP : A64_ENCODING_ADR));
                    assert(insn.attributes == A64_ATTR_NONE);
                    assert(insn.operand_count == 2);
                    assert(insn.operands[0].kind == A64_OPERAND_REGISTER);
                    assert(insn.operands[0].access == A64_ACCESS_WRITE);
                    assert(insn.operands[0].value.reg.number == rd);
                    assert(insn.operands[0].value.reg.width == 64);
                    assert(insn.operands[0].value.reg.kind ==
                           (rd == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
                    assert(operand->kind == A64_OPERAND_ADDRESS);
                    assert(operand->access == A64_ACCESS_READ);
                    assert(operand->value.address.displacement == displacement);
                    assert(operand->value.address.address == expected);
                    assert(a64_decode(word, addresses[j].pc, &insn, NULL) == SUCCESS);
                }
            }
        }
    }
}

/**
 * Walk each signed immediate bit so permuted immhi/immlo bits cannot pass.
 */
static void test_address_bits(void) {
    a64_insn_t insn;

    for (unsigned int page_relative = 0; page_relative < 2; page_relative++) {
        int64_t scale = page_relative ? 4096 : 1;
        for (unsigned int bit = 0; bit < 21; bit++) {
            for (unsigned int negative = 0; negative < 2; negative++) {
                int64_t units = INT64_C(1) << bit;
                uint32_t encoded;
                uint32_t word;

                if (bit == 20 && !negative)
                    continue; /* The top bit has only negative significance. */
                if (negative)
                    units = -units;
                encoded = (uint32_t)((uint64_t)units & UINT64_C(0x1fffff));
                word = (page_relative ? 0x90000000 : 0x10000000) |
                       ((encoded & 3U) << 29) | ((encoded >> 2) << 5);
                assert(a64_decode(word, 0, &insn, NULL) == SUCCESS);
                assert(insn.operands[1].value.address.displacement == units * scale);
                assert(insn.operands[1].value.address.address == (uint64_t)(units * scale));
            }
        }
    }
}

/**
 * Keep PC/page-base differences and modulo-2^64 target spelling observable.
 */
static void test_address_formatting(void) {
    static const struct {
        uint32_t word;
        uint64_t pc;
        const char *text;
    } cases[] = {
        {0x30000000, 0xfff, "adr x0, 0x1000\n"},
        {0xb0000000, 0xfff, "adrp x0, 0x1000\n"},
        {0x90000000, 0xfff, "adrp x0, 0x0\n"},
        {0x90000000, 0x1000, "adrp x0, 0x1000\n"},
        {0x30000000, UINT64_MAX, "adr x0, 0x0\n"},
        {0xb000001f, UINT64_MAX, "adrp xzr, 0x0\n"},
        {0x70ffffe0, 0, "adr x0, 0xffffffffffffffff\n"},
        {0xf0ffffe0, 0, "adrp x0, 0xfffffffffffff000\n"}
    };
    a64_insn_t insn;
    char text[128];

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        FILE *out = tmpfile();

        assert(out != NULL);
        assert(a64_decode(cases[i].word, cases[i].pc, &insn, NULL) == SUCCESS);
        assert(a64_fprint_insn(out, &insn, NULL) == SUCCESS);
        rewind(out);
        assert(fgets(text, sizeof(text), out) != NULL);
        assert(strcmp(text, cases[i].text) == 0);
        assert(fclose(out) == 0);
    }

    /* A formatter consumes the resolved value supplied by its caller. */
    insn = (a64_insn_t){
        .opcode = A64_OPCODE_ADRP, .encoding = A64_ENCODING_ADRP,
        .operand_count = 2,
        .operands = {
            {.kind = A64_OPERAND_REGISTER, .access = A64_ACCESS_WRITE,
             .value.reg = {.number = 2, .width = 64, .kind = A64_REG_GENERAL}},
            {.kind = A64_OPERAND_ADDRESS, .access = A64_ACCESS_READ,
             .value.address = {.displacement = -4096, .address = 0x12345000}}
        }
    };
    FILE *out = tmpfile();
    assert(out != NULL);
    assert(a64_fprint_insn(out, &insn, NULL) == SUCCESS);
    rewind(out);
    assert(fgets(text, sizeof(text), out) != NULL);
    assert(strcmp(text, "adrp x2, 0x12345000\n") == 0);
    assert(fclose(out) == 0);
}

/**
 * Keep adjacent immediate arithmetic, logical, and literal-load families distinct.
 */
static void test_address_neighbors(void) {
    static const uint32_t unsupported[] = {0x18000000, 0x93c00000};
    a64_insn_t insn;
    a64_insn_t before;
    err_t err;

    assert(a64_decode(0x11000000, 0, &insn, NULL) == SUCCESS);
    assert(insn.opcode == A64_OPCODE_ADD);
    assert(insn.encoding == A64_ENCODING_ADD_IMMEDIATE);
    assert(a64_decode(0x12000000, 0, &insn, NULL) == SUCCESS);
    assert(insn.opcode == A64_OPCODE_AND);
    assert(insn.encoding == A64_ENCODING_AND_IMMEDIATE);
    memset(&insn, 0xa5, sizeof(insn));
    memcpy(&before, &insn, sizeof(before));
    for (size_t i = 0; i < sizeof(unsupported) / sizeof(unsupported[0]); i++) {
        err_clear(&err);
        assert(a64_decode(unsupported[i], 0, &insn, &err) == FAILURE);
        assert(err.code == ERR_UNSUPP);
        assert(memcmp(&insn, &before, sizeof(insn)) == 0);
        assert(a64_decode(unsupported[i], 0, &insn, NULL) == FAILURE);
        assert(memcmp(&insn, &before, sizeof(insn)) == 0);
    }
}

/**
 * Validate address metadata against internal and surrounding fixed-field rules.
 * Both validators must reject bad counts, overlaps, bounds, scales, and bases.
 */
static void test_address_metadata(void) {
    const a64_operand_desc_t valid = {
        .kind = A64_OPERAND_ADDRESS,
        .access = A64_ACCESS_READ,
        .data.address = {
            .fields = {{.lsb = 29, .width = 2}, {.lsb = 5, .width = 19}},
            .field_count = 2,
            .left_shift = 12,
            .base = A64_ADDRESS_BASE_PAGE
        }
    };
    a64_operand_desc_t operand;
    a64_decode_desc_t descriptor = {
        .mask = 0x9f000000, .value = 0x90000000,
        .opcode = A64_OPCODE_ADRP, .encoding = A64_ENCODING_ADRP,
        .operand_descs = &operand, .operand_count = 1
    };
    a64_decode_node_t node = {
        .mask = 0x9f000000, .value = 0x90000000,
        .kind = A64_DECODE_NODE_LEAF,
        .data.leaf = {.descriptors = &descriptor, .descriptor_count = 1}
    };
    err_t err;

    operand = valid;
    assert(a64_validate_decode_nodes(&node, 1, NULL) == SUCCESS);
    operand.data.address.field_count = 4;
    operand.data.address.fields[0].width = 1;
    operand.data.address.fields[1].width = 1;
    operand.data.address.fields[2].lsb = 7;
    operand.data.address.fields[2].width = 1;
    operand.data.address.fields[3].lsb = 9;
    operand.data.address.fields[3].width = 1;
    assert(a64_validate_decode_nodes(&node, 1, NULL) == SUCCESS);
    operand = valid;
    operand.data.address.left_shift = 42; /* 21 + 42 = 63-bit output limit. */
    assert(a64_validate_decode_nodes(&node, 1, NULL) == SUCCESS);
    for (unsigned int i = 0; i < 10; i++) {
        operand = valid;
        switch (i) {
            case 0: operand.data.address.field_count = 0; break;
            case 1: operand.data.address.field_count = A64_MAX_ADDRESS_FIELDS + 1; break;
            case 2: operand.data.address.fields[0].width = 0; break;
            case 3: operand.data.address.fields[0].width = 4; break;
            case 4: operand.data.address.fields[1].lsb = 29; break;
            case 5:
                operand.data.address.fields[1].lsb = 29;
                operand.data.address.fields[1].width = 1;
                break;
            case 6: operand.data.address.left_shift = 43; break;
            case 7: operand.data.address.base = (a64_address_base_t)99; break;
            case 8: operand.access = A64_ACCESS_WRITE; break;
            case 9:
                operand.data.address.fields[0].lsb = 31;
                operand.data.address.fields[0].width = 1;
                break;
        }
        err_clear(&err);
        assert(a64_validate_decode_nodes(&node, 1, &err) == FAILURE);
        assert(err.code == ERR_INTERNAL);
        assert(a64_validate_decode_nodes(&node, 1, NULL) == FAILURE);
    }

    a64_operand_desc_t operands[2] = {
        {.kind = A64_OPERAND_REGISTER, .access = A64_ACCESS_WRITE,
         .data.reg = {.lsb = 0, .width = 5, .width_rule = A64_WIDTH_64,
                      .reg31_rule = A64_REG31_ZERO}},
        valid
    };
    descriptor.operand_descs = operands;
    descriptor.operand_count = 2;
    assert(a64_validate_decode_nodes(&node, 1, NULL) == SUCCESS);
    operands[1].data.address.fields[1].lsb = 0;
    err_clear(&err);
    assert(a64_validate_decode_nodes(&node, 1, &err) == FAILURE);
    assert(err.code == ERR_INTERNAL);
    assert(strstr(err.msg, "overlapping operand fields") != NULL);
}

/**
 * Run address construction, formatting, and descriptor-validation checks.
 *
 * @return Zero when all assertions pass.
 */
int main(void) {
    test_constructed_addresses();
    test_address_bits();
    test_address_formatting();
    test_address_neighbors();
    test_address_metadata();
    puts("A64 ADR/ADRP address construction: PASSED");
    return 0;
}

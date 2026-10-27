/* Integer pair rules follow the local Arm reference, LDP 440–442 / STP 762–764. */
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
    bool load;
    size_t permitted_register_tuples;
    uint8_t width;
} pair_variant_t;

static const pair_variant_t variants[] = {
    {0xa9400000, A64_ENCODING_LDP_IMMEDIATE_SIGNED_OFFSET_64, A64_MEMORY_OFFSET, true, 31744, 64},
    {0xa9000000, A64_ENCODING_STP_IMMEDIATE_SIGNED_OFFSET_64, A64_MEMORY_OFFSET, false, 32768, 64},
    {0xa9c00000, A64_ENCODING_LDP_IMMEDIATE_PRE_INDEX_64, A64_MEMORY_PRE_INDEX, true, 29822, 64},
    {0xa9800000, A64_ENCODING_STP_IMMEDIATE_PRE_INDEX_64, A64_MEMORY_PRE_INDEX, false, 30815, 64},
    {0xa8c00000, A64_ENCODING_LDP_IMMEDIATE_POST_INDEX_64, A64_MEMORY_POST_INDEX, true, 29822, 64},
    {0xa8800000, A64_ENCODING_STP_IMMEDIATE_POST_INDEX_64, A64_MEMORY_POST_INDEX, false, 30815, 64},
    {0x29400000, A64_ENCODING_LDP_IMMEDIATE_SIGNED_OFFSET_32, A64_MEMORY_OFFSET, true, 31744, 32},
    {0x29000000, A64_ENCODING_STP_IMMEDIATE_SIGNED_OFFSET_32, A64_MEMORY_OFFSET, false, 32768, 32},
    {0x29c00000, A64_ENCODING_LDP_IMMEDIATE_PRE_INDEX_32, A64_MEMORY_PRE_INDEX, true, 29822, 32},
    {0x29800000, A64_ENCODING_STP_IMMEDIATE_PRE_INDEX_32, A64_MEMORY_PRE_INDEX, false, 30815, 32},
    {0x28c00000, A64_ENCODING_LDP_IMMEDIATE_POST_INDEX_32, A64_MEMORY_POST_INDEX, true, 29822, 32},
    {0x28800000, A64_ENCODING_STP_IMMEDIATE_POST_INDEX_32, A64_MEMORY_POST_INDEX, false, 30815, 32}
};

/**
 * Check a pair instruction's complete operand contract, or its overlap error.
 *
 * @param variant Expected encoding, addressing mode, and operation direction.
 * @param offset Signed byte displacement, scaled by the transfer width in bytes.
 * @param first First transfer register, where 31 means WZR/XZR.
 * @param second Second transfer register, where 31 means WZR/XZR.
 * @param base Address base register, where 31 means SP.
 * @return True for a successful decode, false for an expected overlap rejection.
 */
static bool check_pair(const pair_variant_t *variant, int32_t offset,
                        uint32_t first, uint32_t second, uint32_t base) {
    uint32_t imm7 = (uint32_t)(offset / (variant->width / 8)) & UINT32_C(0x7f);
    uint32_t word = variant->word | (imm7 << 15) | (second << 10) | (base << 5) | first;
    bool writeback = variant->mode != A64_MEMORY_OFFSET;
    bool duplicate_targets = variant->load && first == second;
    bool writeback_overlap = writeback && base != 31 && (base == first || base == second);
    a64_insn_t insn;
    a64_insn_t snapshot;
    err_t err;

    err_clear(&err);
    if (duplicate_targets || writeback_overlap) {
        memset(&insn, 0xa5, sizeof(insn));
        memcpy(&snapshot, &insn, sizeof(snapshot));
        assert(a64_decode(word, 0x4000, &insn, &err) == FAILURE);
        assert(err.code == ERR_A64_UNPREDICTABLE);
        assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
        assert(a64_decode(word, 0x4000, &insn, NULL) == FAILURE);
        assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
        return false;
    }
    assert(a64_decode(word, 0x4000, &insn, &err) == SUCCESS);
    assert(err.code == ERR_SUCCESS);
    assert(insn.raw == word && insn.address == 0x4000);
    assert(insn.opcode == (variant->load ? A64_OPCODE_LDP : A64_OPCODE_STP));
    assert(insn.encoding == variant->encoding);
    assert(insn.attributes == (variant->load ? A64_ATTR_LOAD : A64_ATTR_STORE));
    assert(insn.operand_count == 3);
    for (size_t i = 0; i < 2; i++) {
        uint32_t number = i == 0 ? first : second;
        const a64_operand_t *operand = &insn.operands[i];
        assert(operand->kind == A64_OPERAND_REGISTER);
        assert(operand->access == (variant->load ? A64_ACCESS_WRITE : A64_ACCESS_READ));
        assert(operand->value.reg.number == number);
        assert(operand->value.reg.width == variant->width);
        assert(operand->value.reg.kind == (number == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
    }
    assert(insn.operands[2].kind == A64_OPERAND_MEMORY);
    assert(insn.operands[2].access == (variant->load ? A64_ACCESS_READ : A64_ACCESS_WRITE));
    const a64_memory_t *memory = &insn.operands[2].value.memory;
    assert(memory->mode == variant->mode);
    assert(memory->access_width == 2 * variant->width);
    assert(memory->base_access == (writeback ? A64_ACCESS_READ_WRITE : A64_ACCESS_READ));
    assert(memory->base.number == base && memory->base.width == 64);
    assert(memory->base.kind == (base == 31 ? A64_REG_SP : A64_REG_GENERAL));
    assert(memory->offset.kind == A64_MEMORY_OFFSET_IMMEDIATE);
    assert(memory->offset.value.immediate == offset);
    return true;
}

/**
 * Check all imm7 values and all 32^3 register tuples at five signed boundaries.
 */
static void test_pair_fields_and_constraints(void) {
    static const uint32_t registers[][3] = {
        {0, 1, 2}, {29, 30, 31}, {31, 0, 31}, {0, 31, 31},
        {31, 31, 31}, {0, 0, 0}, {0, 1, 0}, {0, 1, 1}
    };
    static const int32_t fields[] = {-64, -1, 0, 1, 63};

    for (size_t v = 0; v < sizeof(variants) / sizeof(variants[0]); v++) {
        int32_t scale = variants[v].width / 8;
        for (int32_t field = -64; field <= 63; field++) {
            for (size_t i = 0; i < sizeof(registers) / sizeof(registers[0]); i++)
                check_pair(&variants[v], field * scale, registers[i][0], registers[i][1], registers[i][2]);
        }
        for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
            size_t successes = 0;
            for (uint32_t first = 0; first < 32; first++) {
                for (uint32_t second = 0; second < 32; second++) {
                    for (uint32_t base = 0; base < 32; base++) {
                        if (check_pair(&variants[v], fields[i] * scale, first, second, base))
                            successes++;
                    }
                }
            }
            /* Independent combinatorial counts pin duplicate-ZR and base rules. */
            assert(successes == variants[v].permitted_register_tuples);
        }
        a64_insn_t insn;
        uint32_t word = variants[v].word | (31U << 5) | 31U;
        assert(a64_decode(word, 0, &insn, NULL) == SUCCESS); /* XZR, X0, SP. */
    }
}

/**
 * Check zero-offset punctuation, SP stack spelling, and caller-built pairs.
 */
static void test_pair_formatting(void) {
    static const struct {
        uint32_t word;
        const char *text;
    } cases[] = {
        {0xa94007e0, "ldp x0, x1, [sp]\n"},
        {0xa9007fff, "stp xzr, xzr, [sp]\n"},
        {0xa9600440, "ldp x0, x1, [x2, #-0x200]\n"},
        {0xa91f8440, "stp x0, x1, [x2, #0x1f8]\n"},
        {0xa9bf7bfd, "stp x29, x30, [sp, #-0x10]!\n"},
        {0xa8c17bfd, "ldp x29, x30, [sp], #0x10\n"},
        {0xa9c007e0, "ldp x0, x1, [sp, #0x0]!\n"},
        {0xa8807fff, "stp xzr, xzr, [sp], #0x0\n"},
        {0x294007e0, "ldp w0, w1, [sp]\n"},
        {0x29007fff, "stp wzr, wzr, [sp]\n"},
        {0x29600440, "ldp w0, w1, [x2, #-0x100]\n"},
        {0x291f8440, "stp w0, w1, [x2, #0xfc]\n"},
        {0x29c007e0, "ldp w0, w1, [sp, #0x0]!\n"},
        {0x28807fff, "stp wzr, wzr, [sp], #0x0\n"}
    };
    char actual[128];
    a64_insn_t insn;

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        FILE *out = tmpfile();
        assert(out != NULL);
        assert(a64_decode(cases[i].word, 0, &insn, NULL) == SUCCESS);
        assert(a64_fprint_insn(out, &insn, NULL) == SUCCESS);
        rewind(out);
        assert(fgets(actual, sizeof(actual), out) != NULL);
        assert(strcmp(actual, cases[i].text) == 0);
        assert(fclose(out) == 0);
    }

    /* Construct a pair independently of decoding to verify ordered operands
     * and writeback punctuation from the public model. */
    insn = (a64_insn_t){
        .opcode = A64_OPCODE_STP, .operand_count = 3,
        .operands = {
            {.kind = A64_OPERAND_REGISTER,
             .value.reg = {.number = 29, .width = 64, .kind = A64_REG_GENERAL}},
            {.kind = A64_OPERAND_REGISTER,
             .value.reg = {.number = 30, .width = 64, .kind = A64_REG_GENERAL}},
            {.kind = A64_OPERAND_MEMORY, .value.memory = {
                .base = {.number = 31, .width = 64, .kind = A64_REG_SP},
                .base_access = A64_ACCESS_READ_WRITE, .access_width = 128,
                .mode = A64_MEMORY_PRE_INDEX,
                .offset = {.kind = A64_MEMORY_OFFSET_IMMEDIATE, .value.immediate = -16}}}
        }
    };
    FILE *out = tmpfile();
    assert(out != NULL);
    assert(a64_fprint_insn(out, &insn, NULL) == SUCCESS);
    rewind(out);
    assert(fgets(actual, sizeof(actual), out) != NULL);
    assert(strcmp(actual, "stp x29, x30, [sp, #-0x10]!\n") == 0);
    assert(fclose(out) == 0);
}

/**
 * Reject SIMD, signed-load, non-temporal, and reserved-opc pair neighbors.
 */
static void test_pair_neighbors(void) {
    static const uint32_t words[] = {
        0x69400440,             /* LDPSW. */
        0x2d400440, 0x2d000440, /* Unsupported SIMD S pairs. */
        0xa8400440, 0xa8000440, /* LDNP/STNP. */
        0xe9400440, 0xe9000440  /* Unsupported opc=11. */
    };
    a64_insn_t insn;
    a64_insn_t snapshot;
    err_t err;

    memset(&insn, 0xa5, sizeof(insn));
    memcpy(&snapshot, &insn, sizeof(snapshot));
    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        err_clear(&err);
        assert(a64_decode(words[i], 0, &insn, &err) == FAILURE);
        assert(err.code == ERR_UNSUPP);
        assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
        assert(a64_decode(words[i], 0, &insn, NULL) == FAILURE);
        assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
    }
}

/**
 * Run integer pair offset/role, overlap, formatting, and neighbor checks.
 *
 * @return Zero when all assertions pass.
 */
int main(void) {
    test_pair_fields_and_constraints();
    test_pair_formatting();
    test_pair_neighbors();
    puts("A64 integer pair tests: PASSED");
    return 0;
}

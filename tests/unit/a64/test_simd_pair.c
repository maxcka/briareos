/* Local Arm LDP/STP (SIMD&FP), pages 1353–1355 and 1635–1637. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/a64.h"

typedef struct {
    uint32_t word;
    a64_encoding_t encoding;
    unsigned int width;
    bool load;
} pair_case_t;

static const pair_case_t cases[] = {
    {0x6d400000, A64_ENCODING_LDP_SIMD_SIGNED_OFFSET_64, 64, true},
    {0x6d000000, A64_ENCODING_STP_SIMD_SIGNED_OFFSET_64, 64, false},
    {0xad400000, A64_ENCODING_LDP_SIMD_SIGNED_OFFSET_128, 128, true},
    {0xad000000, A64_ENCODING_STP_SIMD_SIGNED_OFFSET_128, 128, false}
};

/**
 * Check one independent pair case, including duplicate-load rejection.
 *
 * @param variant Fixed width and load/store operation from the Arm diagram.
 * @param first First V-bank transfer number.
 * @param second Second V-bank transfer number; equal stores are permitted.
 * @param base GPR base number; even equal numbers cannot alias V-bank transfers.
 * @param immediate Signed imm7 before scaling by individual transfer bytes.
 */
static void check_pair(const pair_case_t *variant, unsigned int first,
                        unsigned int second, unsigned int base, int immediate) {
    uint32_t word = variant->word | (((uint32_t)immediate & 127) << 15) |
                    (second << 10) | (base << 5) | first;
    a64_insn_t insn;
    err_t error;
    err_clear(&error);
    if (variant->load && first == second) {
        a64_insn_t snapshot;
        memset(&insn, 0xa5, sizeof(insn));
        memcpy(&snapshot, &insn, sizeof(snapshot));
        assert(a64_decode(word, 0, &insn, &error) == FAILURE);
        assert(error.code == ERR_A64_UNPREDICTABLE);
        assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
        assert(a64_decode(word, 0, &insn, NULL) == FAILURE);
        assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
        return;
    }
    assert(a64_decode(word, 0x4000, &insn, &error) == SUCCESS);
    assert(error.code == ERR_SUCCESS && insn.raw == word && insn.address == 0x4000);
    assert(insn.encoding == variant->encoding);
    assert(insn.opcode == (variant->load ? A64_OPCODE_LDP : A64_OPCODE_STP));
    assert(insn.attributes == (variant->load ? A64_ATTR_LOAD : A64_ATTR_STORE));
    assert(insn.operand_count == 3);
    for (unsigned int index = 0; index < 2; index++) {
        const a64_operand_t *operand = &insn.operands[index];
        assert(operand->kind == A64_OPERAND_SIMD_REGISTER);
        assert(operand->access == (variant->load ? A64_ACCESS_WRITE : A64_ACCESS_READ));
        const a64_simd_reg_t *reg = &operand->value.simd_reg;
        assert(reg->number == (index ? second : first));
        assert(reg->width == variant->width && reg->element_width == variant->width);
        assert(reg->view == A64_SIMD_SCALAR && reg->lane_count == 1);
    }
    assert(insn.operands[2].kind == A64_OPERAND_MEMORY);
    assert(insn.operands[2].access == (variant->load ? A64_ACCESS_READ : A64_ACCESS_WRITE));
    const a64_memory_t *memory = &insn.operands[2].value.memory;
    assert(memory->access_width == variant->width * 2);
    assert(memory->mode == A64_MEMORY_OFFSET && memory->base_access == A64_ACCESS_READ);
    assert(memory->base.number == base && memory->base.width == 64);
    assert(memory->base.kind == (base == 31 ? A64_REG_SP : A64_REG_GENERAL));
    assert(memory->offset.kind == A64_MEMORY_OFFSET_IMMEDIATE);
    assert(memory->offset.value.immediate == (int64_t)immediate * (variant->width / 8));
}

/** Exercise all signed offsets and register tuples at independent boundaries. */
static void test_fields(void) {
    const unsigned int tuples[][3] = {{0, 1, 2}, {30, 31, 31}, {31, 0, 31},
                                      {5, 6, 5}, {5, 5, 5}, {31, 31, 31}};
    const int boundaries[] = {-64, -1, 0, 1, 63};
    for (size_t variant = 0; variant < sizeof(cases) / sizeof(cases[0]); variant++) {
        for (int immediate = -64; immediate <= 63; immediate++) {
            for (size_t t = 0; t < sizeof(tuples) / sizeof(tuples[0]); t++)
                check_pair(&cases[variant], tuples[t][0], tuples[t][1], tuples[t][2], immediate);
        }
        for (size_t b = 0; b < sizeof(boundaries) / sizeof(boundaries[0]); b++) {
            for (unsigned int first = 0; first < 32; first++) {
                for (unsigned int second = 0; second < 32; second++) {
                    for (unsigned int base = 0; base < 32; base++)
                        check_pair(&cases[variant], first, second, base, boundaries[b]);
                }
            }
        }
        a64_insn_t insn;
        assert(a64_decode(cases[variant].word | 0x7e0, 0, &insn, NULL) == SUCCESS);
    }
}

/** Keep S, indexed, non-temporal, and reserved pair forms unsupported. */
static void test_neighbors(void) {
    const uint32_t words[] = {0x2d400440, 0x2d000440, 0xadc00440, 0xacc00440,
                              0x6dc00440, 0x6cc00440, 0x6c400440, 0xed400440};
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
 * Run the independent SIMD contract checks.
 *
 * @return Zero after pair widths, register roles, scale limits, and errors pass.
 */
int main(void) {
    test_fields();
    test_neighbors();
    puts("A64 D/Q pair tests: PASSED");
    return 0;
}

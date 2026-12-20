#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "a64/a64.h"

/**
 * Verify the base-only memory operand for a 32-bit load or store.
 * @param operand Decoded memory operand.
 * @param base Encoded Rn, with 31 selecting SP.
 * @param access Expected load or store access.
 */
static void expect_base(const a64_operand_t *operand, unsigned base, a64_access_t access) {
    assert(operand->kind == A64_OPERAND_MEMORY && operand->access == access);
    const a64_memory_t *mem = &operand->value.memory;
    assert(mem->base.number == base && mem->base.width == 64);
    assert(mem->base.kind == (base == 31 ? A64_REG_SP : A64_REG_GENERAL));
    assert(mem->base_access == A64_ACCESS_READ && mem->access_width == 32);
    assert(mem->mode == A64_MEMORY_OFFSET && mem->offset.kind == A64_MEMORY_OFFSET_NONE);
}

/**
 * Verify a W transfer or status operand.
 * @param operand Decoded register operand.
 * @param number Encoded register number, with 31 selecting WZR.
 * @param access Expected register access.
 */
static void expect_w(const a64_operand_t *operand, unsigned number, a64_access_t access) {
    assert(operand->kind == A64_OPERAND_REGISTER && operand->access == access);
    assert(operand->value.reg.number == number && operand->value.reg.width == 32);
    assert(operand->value.reg.kind == (number == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
}

/** Check LDAXR and STLR operands and the LDAXR WZR acquire exception. */
static void test_load_acquire_and_store_release(void) {
    for (unsigned base = 0; base < 32; base++) {
        for (unsigned data = 0; data < 32; data++) {
            uint32_t fields = (base << 5) | data;
            a64_insn_t insn;
            /* Rs and Rt2 are ignored. Check both endpoint bit patterns. */
            const uint32_t ignored[] = {0, 0x001f7c00};
            for (size_t i = 0; i < sizeof(ignored) / sizeof(ignored[0]); i++) {
                assert(a64_decode(0x88408000 | fields | ignored[i], 0, &insn, NULL) == SUCCESS);
                assert(insn.opcode == A64_OPCODE_LDAXR && insn.encoding == A64_ENCODING_LDAXR_32);
                uint32_t attrs = A64_ATTR_LOAD | A64_ATTR_EXCLUSIVE;
                if (data != 31)
                    attrs |= A64_ATTR_ACQUIRE;
                assert(insn.operand_count == 2 && insn.attributes == attrs);
                expect_w(&insn.operands[0], data, A64_ACCESS_WRITE);
                expect_base(&insn.operands[1], base, A64_ACCESS_READ);

                assert(a64_decode(0x88808000 | fields | ignored[i], 0, &insn, NULL) == SUCCESS);
                assert(insn.opcode == A64_OPCODE_STLR && insn.encoding == A64_ENCODING_STLR_32);
                assert(insn.operand_count == 2 && insn.attributes == (A64_ATTR_STORE | A64_ATTR_RELEASE));
                expect_w(&insn.operands[0], data, A64_ACCESS_READ);
                expect_base(&insn.operands[1], base, A64_ACCESS_WRITE);
            }
        }
    }
}

/** Verify both overlap rules and all distinct status, data, and base roles. */
static void test_store_exclusive(void) {
    a64_insn_t before;
    memset(&before, 0xa5, sizeof(before));
    for (unsigned status = 0; status < 32; status++) {
        for (unsigned data = 0; data < 32; data++) {
            for (unsigned base = 0; base < 32; base++) {
                uint32_t word = 0x88007c00 | (status << 16) | (base << 5) | data;
                a64_insn_t insn;
                memcpy(&insn, &before, sizeof(insn));
                err_t err = {0};
                if (status == data || (base != 31 && status == base)) {
                    assert(a64_decode(word, 0, &insn, &err) == FAILURE);
                    assert(err.code == ERR_A64_UNPREDICTABLE);
                    assert(memcmp(&insn, &before, sizeof(insn)) == 0);
                    continue;
                }
                assert(a64_decode(word, 0, &insn, &err) == SUCCESS);
                assert(insn.opcode == A64_OPCODE_STXR && insn.encoding == A64_ENCODING_STXR_32);
                assert(insn.operand_count == 3 && insn.attributes == (A64_ATTR_STORE | A64_ATTR_EXCLUSIVE));
                expect_w(&insn.operands[0], status, A64_ACCESS_WRITE);
                expect_w(&insn.operands[1], data, A64_ACCESS_READ);
                expect_base(&insn.operands[2], base, A64_ACCESS_WRITE);
            }
        }
    }
}

/** Keep other sizes and neighboring exclusive/ordered operations outside the slice. */
static void test_unsupported_neighbors(void) {
    const uint32_t words[] = {0xc85ffc02, 0xc8027c01, 0xc89ffc1f, 0x485ffc02,
                              0x885f7c02, 0x8802fc01, 0x88dffc02};
    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        a64_insn_t insn;
        err_t err = {0};
        assert(a64_decode(words[i], 0, &insn, &err) == FAILURE);
        assert(err.code == ERR_UNSUPP);
    }
}

/** @return Zero after all exclusive/ordered memory checks pass. */
int main(void) {
    test_load_acquire_and_store_release();
    test_store_exclusive();
    test_unsupported_neighbors();
    puts("A64 exclusive and ordered memory tests: PASSED");
    return 0;
}

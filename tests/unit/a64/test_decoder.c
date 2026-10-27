#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/a64.h"

static void test_add_immediate(void) {
    a64_insn_t insn;
    err_t err;

    /* add x0, x1, #42 */
    err_clear(&err);
    assert(a64_decode(UINT32_C(0x9100a820), UINT64_C(0x4000), &insn,
                      &err) == SUCCESS);
    assert(err.code == ERR_SUCCESS);
    assert(insn.raw == UINT32_C(0x9100a820));
    assert(insn.address == UINT64_C(0x4000));
    assert(insn.opcode == A64_OPCODE_ADD);
    assert(insn.encoding == A64_ENCODING_ADD_IMMEDIATE);
    assert(insn.operand_count == 3);

    assert(insn.operands[0].kind == A64_OPERAND_REGISTER);
    assert(insn.operands[0].access == A64_ACCESS_WRITE);
    assert(insn.operands[0].value.reg.number == 0);
    assert(insn.operands[0].value.reg.width == 64);
    assert(insn.operands[0].value.reg.kind == A64_REG_GENERAL);

    assert(insn.operands[1].kind == A64_OPERAND_REGISTER);
    assert(insn.operands[1].access == A64_ACCESS_READ);
    assert(insn.operands[1].value.reg.number == 1);
    assert(insn.operands[1].value.reg.width == 64);

    assert(insn.operands[2].kind == A64_OPERAND_IMMEDIATE);
    assert(insn.operands[2].value.imm == 42);
}

static void test_shifted_subs_immediate(void) {
    a64_insn_t insn;
    err_t err;

    /* subs w3, w4, #1, lsl #12 */
    err_clear(&err);
    assert(a64_decode(UINT32_C(0x71400483), 0, &insn, &err) == SUCCESS);
    assert(insn.opcode == A64_OPCODE_SUBS);
    assert(insn.encoding == A64_ENCODING_SUBS_IMMEDIATE);
    assert(insn.attributes == A64_ATTR_SETS_FLAGS);
    assert(insn.operands[0].value.reg.number == 3);
    assert(insn.operands[0].value.reg.width == 32);
    assert(insn.operands[1].value.reg.number == 4);
    assert(insn.operands[1].value.reg.width == 32);
    assert(insn.operands[2].value.imm == 4096);
}

static void test_register_31_rules(void) {
    a64_insn_t insn;
    err_t err;

    err_clear(&err);

    /* sub sp, sp, #32 */
    assert(a64_decode(UINT32_C(0xd10083ff), 0, &insn, &err) == SUCCESS);
    assert(insn.opcode == A64_OPCODE_SUB);
    assert(insn.operands[0].value.reg.kind == A64_REG_SP);
    assert(insn.operands[1].value.reg.kind == A64_REG_SP);

    /* adds xzr, sp, #1 */
    assert(a64_decode(UINT32_C(0xb10007ff), 0, &insn, &err) == SUCCESS);
    assert(insn.opcode == A64_OPCODE_ADDS);
    assert(insn.operands[0].value.reg.kind == A64_REG_ZERO);
    assert(insn.operands[1].value.reg.kind == A64_REG_SP);
}

static void test_direct_branches(void) {
    a64_insn_t insn;
    err_t err;

    /* b from 0x4000 to 0x401c: imm26 7 is scaled to 28 bytes. */
    err_clear(&err);
    assert(a64_decode(UINT32_C(0x14000007), UINT64_C(0x4000), &insn,
                      &err) == SUCCESS);
    assert(insn.opcode == A64_OPCODE_B);
    assert(insn.encoding == A64_ENCODING_B_IMMEDIATE);
    assert(insn.attributes == A64_ATTR_BRANCH);
    assert(insn.operand_count == 1);
    assert(insn.operands[0].kind == A64_OPERAND_BRANCH_TARGET);
    assert(insn.operands[0].access == A64_ACCESS_READ);
    assert(insn.operands[0].value.branch_target.displacement == 28);
    assert(insn.operands[0].value.branch_target.address == UINT64_C(0x401c));

    /* bl from 0x4004 back to 0x4000 exercises signed imm26 decoding. */
    err_clear(&err);
    assert(a64_decode(UINT32_C(0x97ffffff), UINT64_C(0x4004), &insn,
                      &err) == SUCCESS);
    assert(insn.opcode == A64_OPCODE_BL);
    assert(insn.encoding == A64_ENCODING_BL_IMMEDIATE);
    assert(insn.attributes == (A64_ATTR_BRANCH | A64_ATTR_CALL));
    assert(insn.operands[0].value.branch_target.displacement == -4);
    assert(insn.operands[0].value.branch_target.address == UINT64_C(0x4000));
}

static void test_conditional_branch(void) {
    a64_insn_t insn;
    err_t err;

    /* b.eq from 0x4008 to 0x401c: imm19 5 is scaled to 20 bytes. */
    err_clear(&err);
    assert(a64_decode(UINT32_C(0x540000a0), UINT64_C(0x4008), &insn,
                      &err) == SUCCESS);
    assert(insn.opcode == A64_OPCODE_B);
    assert(insn.encoding == A64_ENCODING_B_CONDITIONAL);
    assert(insn.attributes == (A64_ATTR_BRANCH | A64_ATTR_CONDITIONAL));
    assert(insn.operand_count == 2);
    assert(insn.operands[0].kind == A64_OPERAND_BRANCH_TARGET);
    assert(insn.operands[0].value.branch_target.displacement == 20);
    assert(insn.operands[0].value.branch_target.address == UINT64_C(0x401c));
    assert(insn.operands[1].kind == A64_OPERAND_CONDITION);
    assert(insn.operands[1].value.condition == A64_CONDITION_EQ);
}

static void test_ldr_str_immediate_unsigned_offset(void) {
    a64_insn_t insn;
    err_t err;

    /* ldr x0, [x1, #24]: imm12 3 is scaled by the eight-byte access. */
    err_clear(&err);
    assert(a64_decode(UINT32_C(0xf9400c20), 0, &insn, &err) == SUCCESS);
    assert(insn.opcode == A64_OPCODE_LDR);
    assert(insn.encoding ==
           A64_ENCODING_LDR_IMMEDIATE_UNSIGNED_OFFSET_64);
    assert(insn.attributes == A64_ATTR_LOAD);
    assert(insn.operand_count == 2);
    assert(insn.operands[0].kind == A64_OPERAND_REGISTER);
    assert(insn.operands[0].access == A64_ACCESS_WRITE);
    assert(insn.operands[0].value.reg.number == 0);
    assert(insn.operands[0].value.reg.width == 64);
    assert(insn.operands[1].kind == A64_OPERAND_MEMORY);
    assert(insn.operands[1].access == A64_ACCESS_READ);
    assert(insn.operands[1].value.memory.base.number == 1);
    assert(insn.operands[1].value.memory.base.width == 64);
    assert(insn.operands[1].value.memory.base_access == A64_ACCESS_READ);
    assert(insn.operands[1].value.memory.offset.kind ==
           A64_MEMORY_OFFSET_IMMEDIATE);
    assert(insn.operands[1].value.memory.offset.value.immediate == 24);
    assert(insn.operands[1].value.memory.access_width == 64);
    assert(insn.operands[1].value.memory.mode == A64_MEMORY_OFFSET);

    /* str w2, [sp, #12]: memory is written and imm12 is scaled by four. */
    err_clear(&err);
    assert(a64_decode(UINT32_C(0xb9000fe2), 0, &insn, &err) == SUCCESS);
    assert(insn.opcode == A64_OPCODE_STR);
    assert(insn.encoding ==
           A64_ENCODING_STR_IMMEDIATE_UNSIGNED_OFFSET_32);
    assert(insn.attributes == A64_ATTR_STORE);
    assert(insn.operands[0].access == A64_ACCESS_READ);
    assert(insn.operands[0].value.reg.number == 2);
    assert(insn.operands[0].value.reg.width == 32);
    assert(insn.operands[1].access == A64_ACCESS_WRITE);
    assert(insn.operands[1].value.memory.base.kind == A64_REG_SP);
    assert(insn.operands[1].value.memory.offset.value.immediate == 12);
    assert(insn.operands[1].value.memory.access_width == 32);

    /* Maximum unsigned offsets prove scaling at both transfer widths. */
    assert(a64_decode(UINT32_C(0xb97ffc83), 0, &insn, &err) == SUCCESS);
    assert(insn.encoding ==
           A64_ENCODING_LDR_IMMEDIATE_UNSIGNED_OFFSET_32);
    assert(insn.operands[1].value.memory.offset.value.immediate == 16380);

    assert(a64_decode(UINT32_C(0xf93ffcc5), 0, &insn, &err) == SUCCESS);
    assert(insn.encoding ==
           A64_ENCODING_STR_IMMEDIATE_UNSIGNED_OFFSET_64);
    assert(insn.operands[1].value.memory.offset.value.immediate == 32760);
}

static void test_ldr_immediate_indexed(void) {
    a64_insn_t insn;
    a64_insn_t expected;
    err_t err;

    /* ldr x0, [x1, #8]!: imm9 is applied before the memory access. */
    err_clear(&err);
    assert(a64_decode(UINT32_C(0xf8408c20), 0, &insn, &err) == SUCCESS);
    assert(insn.encoding == A64_ENCODING_LDR_IMMEDIATE_PRE_INDEX_64);
    assert(insn.operands[1].value.memory.mode == A64_MEMORY_PRE_INDEX);
    assert(insn.operands[1].value.memory.base.number == 1);
    assert(insn.operands[1].value.memory.base_access ==
           A64_ACCESS_READ_WRITE);
    assert(insn.operands[1].value.memory.offset.kind ==
           A64_MEMORY_OFFSET_IMMEDIATE);
    assert(insn.operands[1].value.memory.offset.value.immediate == 8);

    /* ldr x3, [x4], #-16: signed imm9 is applied after the memory access. */
    err_clear(&err);
    assert(a64_decode(UINT32_C(0xf85f0483), 0, &insn, &err) == SUCCESS);
    assert(insn.encoding == A64_ENCODING_LDR_IMMEDIATE_POST_INDEX_64);
    assert(insn.operands[1].value.memory.mode == A64_MEMORY_POST_INDEX);
    assert(insn.operands[1].value.memory.base.number == 4);
    assert(insn.operands[1].value.memory.offset.value.immediate == -16);

    /* LDR writeback with Rn == Rt is CONSTRAINED UNPREDICTABLE. */
    memset(&insn, 0xa5, sizeof(insn));
    memset(&expected, 0xa5, sizeof(expected));
    err_clear(&err);
    assert(a64_decode(UINT32_C(0xf8408c00), 0, &insn, &err) == FAILURE);
    assert(err.code == ERR_A64_UNPREDICTABLE);
    assert(memcmp(&insn, &expected, sizeof(insn)) == 0);
}

static void test_ldr_register_offset(void) {
    a64_insn_t insn;
    err_t err;

    /* ldr x5, [x6, x7]: the omitted scale is represented as LSL #0. */
    err_clear(&err);
    assert(a64_decode(UINT32_C(0xf86768c5), 0, &insn, &err) == SUCCESS);
    assert(insn.encoding == A64_ENCODING_LDR_REGISTER_OFFSET_64);
    assert(insn.operands[1].value.memory.mode == A64_MEMORY_OFFSET);
    assert(insn.operands[1].value.memory.base.number == 6);
    assert(insn.operands[1].value.memory.base_access == A64_ACCESS_READ);
    assert(insn.operands[1].value.memory.offset.kind ==
           A64_MEMORY_OFFSET_REGISTER);
    assert(insn.operands[1].value.memory.offset.value.reg.reg.number == 7);
    assert(insn.operands[1].value.memory.offset.value.reg.reg.width == 64);
    assert(insn.operands[1].value.memory.offset.value.reg.extend ==
           A64_EXTEND_LSL);
    assert(insn.operands[1].value.memory.offset.value.reg.shift == 0);

    /* ldr x8, [x9, x10, lsl #3]: S selects scaling by the access size. */
    err_clear(&err);
    assert(a64_decode(UINT32_C(0xf86a7928), 0, &insn, &err) == SUCCESS);
    assert(insn.operands[1].value.memory.offset.value.reg.reg.number == 10);
    assert(insn.operands[1].value.memory.offset.value.reg.shift == 3);
}

static void test_unsupported_and_bad_argument(void) {
    a64_insn_t insn;
    a64_insn_t expected;
    err_t err;

    /* A failed decode must not expose a partially populated instruction. */
    memset(&insn, 0xa5, sizeof(insn));
    memset(&expected, 0xa5, sizeof(expected));

    /* EXTR enters Data Processing -- Immediate, but its family is unsupported. */
    err_clear(&err);
    assert(a64_decode(UINT32_C(0x93c00000), 0, &insn, &err) == FAILURE);
    assert(err.code == ERR_UNSUPP);
    assert(memcmp(&insn, &expected, sizeof(insn)) == 0);

    /* SVC is valid A64, but outside this decoder slice. */
    err_clear(&err);
    assert(a64_decode(UINT32_C(0xd4000001), 0, &insn, &err) == FAILURE);
    assert(err.code == ERR_UNSUPP);
    assert(memcmp(&insn, &expected, sizeof(insn)) == 0);

    /* Signed LDRSB remains outside the zero-extending narrow slice. */
    err_clear(&err);
    assert(a64_decode(UINT32_C(0x39800000), 0, &insn, &err) == FAILURE);
    assert(err.code == ERR_UNSUPP);
    assert(memcmp(&insn, &expected, sizeof(insn)) == 0);

    /* The bit-4 conditional-branch form must not overmatch B.cond. */
    err_clear(&err);
    assert(a64_decode(UINT32_C(0x54000010), 0, &insn, &err) == FAILURE);
    assert(err.code == ERR_UNSUPP);
    assert(memcmp(&insn, &expected, sizeof(insn)) == 0);

    err_clear(&err);
    assert(a64_decode(0, 0, NULL, &err) == FAILURE);
    assert(err.code == ERR_BAD_INPUT);

    /* Error details are optional, matching the rest of the project APIs. */
    assert(a64_decode(UINT32_C(0xd4000001), 0, &insn, NULL) == FAILURE);
    assert(memcmp(&insn, &expected, sizeof(insn)) == 0);
}

int main(void) {
    test_add_immediate();
    test_shifted_subs_immediate();
    test_register_31_rules();
    test_direct_branches();
    test_conditional_branch();
    test_ldr_str_immediate_unsigned_offset();
    test_ldr_immediate_indexed();
    test_ldr_register_offset();
    test_unsupported_and_bad_argument();

    printf("A64 decoder tests: PASSED\n");
    return 0;
}

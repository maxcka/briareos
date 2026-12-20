#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/a64.h"

/** Check each barrier selector, including rollback for out-of-scope variants. */
static void test_barriers(void) {
    const struct {
        uint32_t base;
        a64_opcode_t opcode;
    } cases[] = {
        {0xd50330df, A64_OPCODE_ISB},
        {0xd503309f, A64_OPCODE_DSB}
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        for (uint32_t option = 0; option < 16; option++) {
            a64_insn_t insn;
            a64_insn_t original;
            memset(&insn, 0x5a, sizeof(insn));
            memcpy(&original, &insn, sizeof(original));
            err_t err = {0};
            const uint32_t word = cases[i].base | (option << 8);
            if (option != 15 && (cases[i].opcode != A64_OPCODE_DSB || option != 11)) {
                assert(a64_decode(word, 0, &insn, &err) == FAILURE);
                assert(err.code == ERR_UNSUPP);
                assert(memcmp(&insn, &original, sizeof(insn)) == 0);
                continue;
            }
            assert(a64_decode(word, 0, &insn, NULL) == SUCCESS);
            assert(insn.opcode == cases[i].opcode && insn.operand_count == 1);
            assert(insn.operands[0].kind == A64_OPERAND_IMMEDIATE);
            assert(insn.operands[0].access == A64_ACCESS_READ);
            assert(insn.operands[0].value.imm == option);
        }
    }
}

/** Check the four independent SYS selectors and all encoded source registers. */
static void test_sys_selectors(void) {
    const struct {
        uint32_t base;
        uint8_t op1;
        uint8_t crn;
        uint8_t crm;
        uint8_t op2;
    } cases[] = {
        {0xd5080000, 0, 0, 0, 0},
        {0xd50b7a20, 3, 7, 10, 1}, /* DC CVAC */
        {0xd50e8700, 6, 8, 7, 0},  /* TLBI ALLE3 when Rt is 31 */
        {0xd50fffe0, 7, 15, 15, 7}
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        for (uint32_t rt = 0; rt < 32; rt++) {
            a64_insn_t insn;
            assert(a64_decode(cases[i].base | rt, 0, &insn, NULL) == SUCCESS);
            assert(insn.opcode == A64_OPCODE_SYS && insn.encoding == A64_ENCODING_SYS);
            assert(insn.operand_count == 5 && insn.attributes == A64_ATTR_NONE);
            const a64_operand_t *op = insn.operands;
            assert(op[0].kind == A64_OPERAND_IMMEDIATE && op[0].value.imm == cases[i].op1);
            assert(op[1].kind == A64_OPERAND_CONTROL_REGISTER && op[1].value.control_reg == cases[i].crn);
            assert(op[2].kind == A64_OPERAND_CONTROL_REGISTER && op[2].value.control_reg == cases[i].crm);
            assert(op[3].kind == A64_OPERAND_IMMEDIATE && op[3].value.imm == cases[i].op2);
            assert(op[4].kind == A64_OPERAND_REGISTER && op[4].value.reg.width == 64);
            assert(op[4].value.reg.number == rt);
            assert(op[4].value.reg.kind == (rt == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
            for (size_t operand = 0; operand < insn.operand_count; operand++)
                assert(op[operand].access == A64_ACCESS_READ);
        }
    }
    a64_insn_t insn;
    err_t err = {0};
    assert(a64_decode(0xd52b7a20, 0, &insn, &err) == FAILURE); /* SYSL */
    assert(err.code == ERR_UNSUPP);
}

/** Check malformed caller-built barriers and SYS operands. */
static void test_invalid_operands(void) {
    FILE *out = tmpfile();
    assert(out != NULL);
    a64_insn_t insn;
    err_t err = {0};

    assert(a64_decode(0xd5033fdf, 0, &insn, NULL) == SUCCESS);
    insn.operands[0].value.imm = 11;
    assert(a64_fprint_insn(out, &insn, &err) == FAILURE && err.code == ERR_BAD_INPUT);

    assert(a64_decode(0xd50e871f, 0, &insn, NULL) == SUCCESS);
    insn.operands[4].value.reg.kind = A64_REG_SP;
    assert(a64_fprint_insn(out, &insn, &err) == FAILURE && err.code == ERR_BAD_INPUT);
    insn.operands[4].value.reg.kind = A64_REG_ZERO;
    insn.operands[2].value.control_reg = 16;
    assert(a64_fprint_insn(out, &insn, &err) == FAILURE && err.code == ERR_BAD_INPUT);

    assert(fclose(out) == 0);
}

/**
 * Verify structured decoding and error handling for barriers and SYS.
 * @return Zero after all assertions pass.
 */
int main(void) {
    test_barriers();
    test_sys_selectors();
    test_invalid_operands();
    puts("A64 barrier and system-operation tests: PASSED");
    return 0;
}

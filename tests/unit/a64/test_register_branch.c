#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/a64.h"

/**
 * Check every source register, opcode, access role, and exact branch spelling.
 */
static void test_register_branches(void) {
    static const struct {
        uint32_t word;
        a64_opcode_t opcode;
        a64_encoding_t encoding;
        uint32_t attributes;
        const char *mnemonic;
    } cases[] = {
        {0xd61f0000, A64_OPCODE_BR, A64_ENCODING_BR_REGISTER,
         A64_ATTR_BRANCH, "br"},
        {0xd63f0000, A64_OPCODE_BLR, A64_ENCODING_BLR_REGISTER,
         A64_ATTR_BRANCH | A64_ATTR_CALL, "blr"},
        {0xd65f0000, A64_OPCODE_RET, A64_ENCODING_RET_REGISTER,
         A64_ATTR_BRANCH, "ret"}
    };
    a64_insn_t insn;
    char expected[64];
    char actual[64];

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        for (unsigned int rn = 0; rn < 32; rn++) {
            uint32_t word = cases[i].word | (rn << 5);
            FILE *out = tmpfile();
            const a64_operand_t *operand = &insn.operands[0];

            assert(out != NULL);
            assert(a64_decode(word, UINT64_MAX, &insn, NULL) == SUCCESS);
            assert(insn.raw == word && insn.address == UINT64_MAX);
            assert(insn.opcode == cases[i].opcode);
            assert(insn.encoding == cases[i].encoding);
            assert(insn.attributes == cases[i].attributes);
            assert(insn.operand_count == 1);
            assert(operand->kind == A64_OPERAND_REGISTER);
            assert(operand->access == A64_ACCESS_READ);
            assert(operand->value.reg.number == rn);
            assert(operand->value.reg.width == 64);
            assert(operand->value.reg.kind ==
                   (rn == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
            if (cases[i].opcode == A64_OPCODE_RET && rn == 30)
                snprintf(expected, sizeof(expected), "ret\n");
            else if (rn == 31)
                snprintf(expected, sizeof(expected), "%s xzr\n", cases[i].mnemonic);
            else
                snprintf(expected, sizeof(expected), "%s x%u\n", cases[i].mnemonic, rn);
            assert(a64_fprint_insn(out, &insn, NULL) == SUCCESS);
            rewind(out);
            assert(fgets(actual, sizeof(actual), out) != NULL);
            assert(strcmp(actual, expected) == 0);
            assert(fclose(out) == 0);
        }
    }
}

/**
 * Reject reserved fixed-bit combinations and unsupported authenticated returns.
 * Failed decoding must leave every byte of the caller's output unchanged.
 */
static void test_unsupported_neighbors(void) {
    static const uint32_t words[] = {
        0xd61f0001, 0xd63f0400, 0xd65f0800, 0xd61e0000,
        0xd67f0000, 0xd69f03c0, 0xd65f0bff, 0xd71f0800
    };
    a64_insn_t insn;
    a64_insn_t before;
    err_t err;

    memset(&insn, 0xa5, sizeof(insn));
    memcpy(&before, &insn, sizeof(before));
    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        err_clear(&err);
        assert(a64_decode(words[i], 0, &insn, &err) == FAILURE);
        assert(err.code == ERR_UNSUPP);
        assert(memcmp(&insn, &before, sizeof(insn)) == 0);
        assert(a64_decode(words[i], 0, &insn, NULL) == FAILURE);
        assert(memcmp(&insn, &before, sizeof(insn)) == 0);
    }
}

/**
 * Prevent malformed caller-built RET operands from becoming the default alias.
 */
static void test_invalid_ret(void) {
    a64_insn_t valid;
    a64_insn_t insn;
    err_t err;
    FILE *out = tmpfile();

    assert(out != NULL);
    assert(a64_decode(0xd65f03c0, 0, &valid, NULL) == SUCCESS);
    for (unsigned int i = 0; i < 6; i++) {
        insn = valid;
        switch (i) {
            case 0: insn.operand_count = 0; break;
            case 1: insn.operand_count = 2; break;
            case 2: insn.operands[0].kind = A64_OPERAND_IMMEDIATE; break;
            case 3: insn.operands[0].value.reg.width = 32; break;
            case 4: insn.operands[0].value.reg.kind = A64_REG_SP; break;
            case 5: insn.operands[0].value.reg.number = 31; break;
        }
        err_clear(&err);
        assert(a64_fprint_insn(out, &insn, &err) == FAILURE);
        assert(err.code == ERR_BAD_INPUT);
        assert(ftell(out) == 0);
    }
    assert(fclose(out) == 0);
}

/**
 * Run register-branch contract, reserved-neighbor, and formatter checks.
 *
 * @return Zero when all assertions pass.
 */
int main(void) {
    test_register_branches();
    test_unsupported_neighbors();
    test_invalid_ret();
    puts("A64 register branches: PASSED");
    return 0;
}

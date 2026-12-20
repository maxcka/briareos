/* Local Arm reference pages 892 and 899: UMADDL and UMULH. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/a64.h"

/**
 * Check register identity, width in bits, and access for a long or high product.
 *
 * @param instruction Caller-owned successful decode to inspect.
 * @param numbers Expected registers in assembly order (Rd, Rn, Rm, then Ra).
 * @param count Three for UMULH, four for UMADDL or SMADDL.
 */
static void check_operands(const a64_insn_t *instruction,
                           const unsigned int *numbers, unsigned int count) {
    assert(instruction->operand_count == count);
    assert(instruction->attributes == A64_ATTR_NONE);
    for (unsigned int index = 0; index < count; index++) {
        const a64_operand_t *operand = &instruction->operands[index];
        unsigned int width = count == 4 && (index == 1 || index == 2) ? 32 : 64;
        assert(operand->kind == A64_OPERAND_REGISTER);
        assert(operand->access == (index == 0 ? A64_ACCESS_WRITE : A64_ACCESS_READ));
        assert(operand->value.reg.number == numbers[index]);
        assert(operand->value.reg.width == width);
        assert(operand->value.reg.kind == (numbers[index] == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
    }
}

/**
 * Exhaust long multiply-add register tuples and UMULH's ignored Ra field.
 *
 * UMULH's parenthesized Ra bits are architecturally ignored, not another
 * operand or a required value. All 32 values must decode identically except
 * for the retained raw word. Ordinary register overlap is legal throughout.
 */
static void test_registers(void) {
    for (unsigned int rd = 0; rd < 32; rd++) {
        for (unsigned int rn = 0; rn < 32; rn++) {
            for (unsigned int rm = 0; rm < 32; rm++) {
                for (unsigned int ra = 0; ra < 32; ra++) {
                    unsigned int numbers[] = {rd, rn, rm, ra};
                    uint32_t fields = rd | (rn << 5) | (rm << 16) | (ra << 10);
                    a64_insn_t instruction;
                    err_t error;
                    err_clear(&error);
                    assert(a64_decode(0x9ba00000 | fields, 0x4000, &instruction, &error) == SUCCESS);
                    assert(error.code == ERR_SUCCESS);
                    assert(instruction.raw == (0x9ba00000 | fields) && instruction.address == 0x4000);
                    assert(instruction.opcode == A64_OPCODE_UMADDL);
                    assert(instruction.encoding == A64_ENCODING_UMADDL);
                    check_operands(&instruction, numbers, 4);
                    assert(a64_decode(0x9b200000 | fields, 0, &instruction, NULL) == SUCCESS);
                    assert(instruction.opcode == A64_OPCODE_SMADDL && instruction.encoding == A64_ENCODING_SMADDL);
                    check_operands(&instruction, numbers, 4);
                    assert(a64_decode(0x9bc00000 | fields, 0, &instruction, NULL) == SUCCESS);
                    assert(instruction.raw == (0x9bc00000 | fields));
                    assert(instruction.opcode == A64_OPCODE_UMULH);
                    assert(instruction.encoding == A64_ENCODING_UMULH);
                    check_operands(&instruction, numbers, 3);
                }
            }
        }
    }
}

/**
 * Check exact base spellings independently of the generated expected strings.
 */
static void test_text(void) {
    const uint32_t words[] = {0x9ba27c20, 0x9bc27c20};
    const char *expected[] = {"umaddl x0, w1, w2, xzr\n", "umulh x0, x1, x2\n"};
    for (unsigned int index = 0; index < 2; index++) {
        a64_insn_t instruction;
        char text[96];
        FILE *out = tmpfile();
        assert(out != NULL);
        assert(a64_decode(words[index], 0, &instruction, NULL) == SUCCESS);
        assert(a64_fprint_insn(out, &instruction, NULL) == SUCCESS);
        rewind(out);
        assert(fgets(text, sizeof(text), out) != NULL);
        assert(strcmp(text, expected[index]) == 0);
        assert(fclose(out) == 0);
    }
}

/**
 * Reject subtract-long, W-width, and reserved neighbors transactionally.
 */
static void test_neighbors(void) {
    const uint32_t words[] = {
        0x9b208000, 0x9b400000, 0x9ba08000, 0x9bc08000, 0x1ba00000, 0x1bc07c00, 0x9be00000
    };
    a64_insn_t instruction, snapshot;
    memset(&instruction, 0xa5, sizeof(instruction));
    memcpy(&snapshot, &instruction, sizeof(snapshot));
    for (size_t index = 0; index < sizeof(words) / sizeof(words[0]); index++) {
        err_t error;
        err_clear(&error);
        assert(a64_decode(words[index], 0, &instruction, &error) == FAILURE);
        assert(error.code == ERR_UNSUPP);
        assert(memcmp(&instruction, &snapshot, sizeof(instruction)) == 0);
        assert(a64_decode(words[index], 0, &instruction, NULL) == FAILURE);
        assert(memcmp(&instruction, &snapshot, sizeof(instruction)) == 0);
    }
}

/**
 * Verify mixed-width long products, high products, ignored fields, and errors.
 *
 * @return Zero after all assertions pass.
 */
int main(void) {
    test_registers();
    test_text();
    test_neighbors();
    puts("A64 UMADDL/SMADDL/UMULH tests: PASSED");
    return 0;
}

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/a64.h"

/**
 * Verify exact NOP decoding/formatting and reject malformed caller-built NOPs.
 *
 * @return Zero after all assertions pass.
 */
int main(void) {
    const uint32_t nop = UINT32_C(0xd503201f);
    a64_insn_t instruction;
    a64_insn_t snapshot;
    err_t error;
    char text[32];
    FILE *out = tmpfile();

    assert(out != NULL);
    err_clear(&error);
    assert(a64_decode(nop, UINT64_MAX - 3, &instruction, &error) == SUCCESS);
    assert(error.code == ERR_SUCCESS);
    assert(instruction.raw == nop && instruction.address == UINT64_MAX - 3);
    assert(instruction.opcode == A64_OPCODE_NOP);
    assert(instruction.encoding == A64_ENCODING_NOP);
    assert(instruction.attributes == A64_ATTR_NONE && instruction.operand_count == 0);
    assert(a64_fprint_insn(out, &instruction, NULL) == SUCCESS);
    rewind(out);
    assert(fgets(text, sizeof(text), out) != NULL && strcmp(text, "nop\n") == 0);
    assert(fclose(out) == 0);

    /* The seven-bit HINT immediate is CRm:op2 at 11:5. Only zero is NOP;
     * other architectural hints must not inherit this descriptor. */
    for (uint32_t hint = 1; hint < 128; hint++) {
        const uint32_t word = nop | (hint << 5);
        if (hint == 2 || hint == 3 || hint == 4 || hint == 5 || hint == 7 || hint == 0x11) {
            assert(a64_decode(word, 0, &instruction, NULL) == SUCCESS);
            assert(instruction.opcode == A64_OPCODE_HINT && instruction.operand_count == 1);
            assert(instruction.operands[0].kind == A64_OPERAND_IMMEDIATE);
            assert(instruction.operands[0].access == A64_ACCESS_READ);
            assert(instruction.operands[0].value.imm == hint);
            continue;
        }
        memset(&instruction, 0xa5, sizeof(instruction));
        memcpy(&snapshot, &instruction, sizeof(snapshot));
        err_clear(&error);
        assert(a64_decode(word, 0, &instruction, &error) == FAILURE);
        assert(error.code == ERR_UNSUPP);
        assert(memcmp(&instruction, &snapshot, sizeof(instruction)) == 0);
        assert(a64_decode(word, 0, &instruction, NULL) == FAILURE);
        assert(memcmp(&instruction, &snapshot, sizeof(instruction)) == 0);
    }
    for (unsigned int bit = 0; bit < 32; bit++) {
        if (a64_decode(nop ^ (UINT32_C(1) << bit), 0, &instruction, NULL) == SUCCESS)
            assert(instruction.opcode != A64_OPCODE_NOP);
    }
    instruction = (a64_insn_t){.opcode = A64_OPCODE_NOP};
    out = tmpfile();
    assert(out != NULL);
    assert(a64_fprint_insn(out, &instruction, NULL) == SUCCESS);
    instruction.operand_count = 1;
    err_clear(&error);
    assert(a64_fprint_insn(out, &instruction, &error) == FAILURE);
    assert(error.code == ERR_BAD_INPUT);
    assert(fclose(out) == 0);
    puts("A64 exact NOP tests: PASSED");
    return 0;
}

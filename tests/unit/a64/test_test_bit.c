/* TBZ/TBNZ split fields: local Arm instruction reference pages 860–861. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/a64.h"
#include "a64/internal/a64.h"

/**
 * Verify a test-bit branch against independent bit/offset/register expectations.
 *
 * @param nonzero Select TBNZ instead of TBZ.
 * @param bit Full bit index, 0..63; its high bit also selects register width.
 * @param field Signed imm14 before scaling by four bytes.
 * @param target Tested register number, where 31 means ZR.
 * @param address Instruction virtual byte address, including wrap boundaries.
 */
static void check_branch(unsigned int nonzero, unsigned int bit, int32_t field,
                          unsigned int target, uint64_t address) {
    uint32_t word = (nonzero ? UINT32_C(0x37000000) : UINT32_C(0x36000000)) |
                    ((bit >> 5) << 31) | ((bit & 31) << 19) |
                    (((uint32_t)field & 0x3fffU) << 5) | target;
    int64_t delta = (int64_t)field * 4;
    uint64_t expected = delta < 0 ? address - (uint64_t)(-delta) : address + (uint64_t)delta;
    a64_insn_t instruction;
    err_t error;
    err_clear(&error);
    assert(a64_decode(word, address, &instruction, &error) == SUCCESS);
    assert(error.code == ERR_SUCCESS);
    assert(instruction.raw == word && instruction.address == address);
    assert(instruction.opcode == (nonzero ? A64_OPCODE_TBNZ : A64_OPCODE_TBZ));
    assert(instruction.encoding == (nonzero ? A64_ENCODING_TBNZ : A64_ENCODING_TBZ));
    assert(instruction.attributes == (A64_ATTR_BRANCH | A64_ATTR_CONDITIONAL));
    assert(instruction.operand_count == 3);
    const a64_operand_t *reg = &instruction.operands[0];
    assert(reg->kind == A64_OPERAND_REGISTER && reg->access == A64_ACCESS_READ);
    assert(reg->value.reg.number == target && reg->value.reg.width == (bit < 32 ? 32 : 64));
    assert(reg->value.reg.kind == (target == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
    assert(instruction.operands[1].kind == A64_OPERAND_IMMEDIATE);
    assert(instruction.operands[1].access == A64_ACCESS_READ);
    assert(instruction.operands[1].value.imm == (int64_t)bit);
    assert(instruction.operands[2].kind == A64_OPERAND_BRANCH_TARGET);
    assert(instruction.operands[2].access == A64_ACCESS_READ);
    assert(instruction.operands[2].value.branch_target.displacement == delta);
    assert(instruction.operands[2].value.branch_target.address == expected);
}

/**
 * Sweep every bit/register at branch boundaries and every imm14 at split edges.
 */
static void test_fields(void) {
    static const int32_t fields[] = {-8192, -1, 0, 1, 8191};
    static const uint64_t addresses[] = {0, 0x4000, 0x10000, UINT64_MAX - 3};
    static const unsigned int bits[] = {0, 31, 32, 63};
    for (unsigned int nonzero = 0; nonzero < 2; nonzero++) {
        for (unsigned int bit = 0; bit < 64; bit++) {
            for (unsigned int target = 0; target < 32; target++) {
                for (size_t field = 0; field < sizeof(fields) / sizeof(fields[0]); field++) {
                    for (size_t pc = 0; pc < sizeof(addresses) / sizeof(addresses[0]); pc++)
                        check_branch(nonzero, bit, fields[field], target, addresses[pc]);
                }
            }
        }
        for (size_t index = 0; index < sizeof(bits) / sizeof(bits[0]); index++) {
            for (int32_t field = -8192; field <= 8191; field++)
                check_branch(nonzero, bits[index], field, 31, 0x4000);
        }
        a64_insn_t instruction;
        assert(a64_decode(nonzero ? 0xb700001f : 0xb600001f, 0, &instruction, NULL) == SUCCESS);
    }
}

/**
 * Exercise the hook's metadata contract and preserve its output on failure.
 */
static void test_hook_and_format(void) {
    a64_insn_t valid = {
        .opcode = A64_OPCODE_TBZ, .operand_count = 3,
        .operands = {
            {.kind = A64_OPERAND_REGISTER, .value.reg = {3, 64, A64_REG_GENERAL}},
            {.kind = A64_OPERAND_IMMEDIATE, .value.imm = 31},
            {.kind = A64_OPERAND_BRANCH_TARGET, .value.branch_target.address = 0}
        }
    };
    a64_insn_t instruction = valid, snapshot;
    err_t error;
    assert(a64_complete_test_bit(0xb6000000, &instruction, NULL) == SUCCESS);
    assert(instruction.operands[1].value.imm == 63);
    FILE *out = tmpfile();
    char text[96];
    assert(out != NULL);
    assert(a64_fprint_insn(out, &instruction, NULL) == SUCCESS);
    rewind(out);
    assert(fgets(text, sizeof(text), out) != NULL);
    assert(strcmp(text, "tbz x3, #0x3f, 0x0\n") == 0);
    assert(fclose(out) == 0);
    for (unsigned int failure = 0; failure < 6; failure++) {
        instruction = valid;
        switch (failure) {
            case 0: instruction.operand_count = 2; break;
            case 1: instruction.operands[0].value.reg.width = 32; break;
            case 2: instruction.operands[1].kind = A64_OPERAND_ADDRESS; break;
            case 3: instruction.operands[1].value.imm = -1; break;
            case 4: instruction.operands[1].value.imm = 32; break;
            case 5: instruction.operands[2].kind = A64_OPERAND_IMMEDIATE; break;
        }
        memcpy(&snapshot, &instruction, sizeof(snapshot));
        err_clear(&error);
        assert(a64_complete_test_bit(0xb6000000, &instruction, &error) == FAILURE);
        assert(error.code == ERR_INTERNAL);
        assert(memcmp(&instruction, &snapshot, sizeof(instruction)) == 0);
    }
    assert(a64_complete_test_bit(0xb6000000, NULL, NULL) == FAILURE);
    assert(a64_decode(0x34000000, 0, &instruction, NULL) == SUCCESS);
    assert(instruction.opcode == A64_OPCODE_CBZ);
}

/**
 * Verify test-bit field construction, conditional targets, and hook contracts.
 *
 * @return Zero after all assertions pass.
 */
int main(void) {
    test_fields();
    test_hook_and_format();
    puts("A64 test-bit branch tests: PASSED");
    return 0;
}

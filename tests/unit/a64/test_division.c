/* Local Arm reference: SDIV (quotient) page 656; UDIV (quotient) page 891. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/a64.h"

/**
 * Exhaust division register tuples, including ZR divisors and ordinary overlap.
 *
 * The decoder records operation and operands; it never reads register values
 * or divides. ZR therefore does not trigger a decode failure. W destinations
 * retain their 32-bit identity even though architectural writes clear X[63:32].
 */
static void test_registers(void) {
    const uint32_t words[] = {0x1ac00c00, 0x1ac00800};
    const a64_opcode_t opcodes[] = {A64_OPCODE_SDIV, A64_OPCODE_UDIV};
    const a64_encoding_t encodings[] = {A64_ENCODING_SDIV, A64_ENCODING_UDIV};
    for (unsigned int variant = 0; variant < 2; variant++) {
        for (unsigned int sf = 0; sf < 2; sf++) {
            for (unsigned int rd = 0; rd < 32; rd++) {
                for (unsigned int rn = 0; rn < 32; rn++) {
                    for (unsigned int rm = 0; rm < 32; rm++) {
                        uint32_t word = words[variant] | (sf << 31) | rd | (rn << 5) | (rm << 16);
                        const unsigned int numbers[] = {rd, rn, rm};
                        a64_insn_t instruction;
                        err_t error;
                        err_clear(&error);
                        assert(a64_decode(word, 0x4000, &instruction, &error) == SUCCESS);
                        assert(error.code == ERR_SUCCESS);
                        assert(instruction.raw == word && instruction.address == 0x4000);
                        assert(instruction.opcode == opcodes[variant]);
                        assert(instruction.encoding == encodings[variant]);
                        assert(instruction.attributes == A64_ATTR_NONE && instruction.operand_count == 3);
                        for (unsigned int index = 0; index < 3; index++) {
                            const a64_operand_t *operand = &instruction.operands[index];
                            assert(operand->kind == A64_OPERAND_REGISTER);
                            assert(operand->access == (index == 0 ? A64_ACCESS_WRITE : A64_ACCESS_READ));
                            assert(operand->value.reg.number == numbers[index]);
                            assert(operand->value.reg.width == (sf ? 64 : 32));
                            assert(operand->value.reg.kind == (numbers[index] == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
                        }
                    }
                }
            }
            a64_insn_t instruction;
            assert(a64_decode(words[variant] | (sf << 31), 0, &instruction, NULL) == SUCCESS);
        }
    }
}

/**
 * Require exact W/X text and transactional rejection of neighboring operations.
 */
static void test_text_and_neighbors(void) {
    const uint32_t words[] = {0x1adf0c20, 0x9adf0820};
    const char *expected[] = {"sdiv w0, w1, wzr\n", "udiv x0, x1, xzr\n"};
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
    const uint32_t neighbors[] = {0x1ac00000, 0x1ac00400, 0x1ac01000, 0x1ac02000, 0x3ac00800, 0x5ac00c00};
    a64_insn_t instruction, snapshot;
    memset(&instruction, 0xa5, sizeof(instruction));
    memcpy(&snapshot, &instruction, sizeof(snapshot));
    for (size_t index = 0; index < sizeof(neighbors) / sizeof(neighbors[0]); index++) {
        err_t error;
        err_clear(&error);
        assert(a64_decode(neighbors[index], 0, &instruction, &error) == FAILURE);
        assert(error.code == ERR_UNSUPP);
        assert(memcmp(&instruction, &snapshot, sizeof(instruction)) == 0);
        assert(a64_decode(neighbors[index], 0, &instruction, NULL) == FAILURE);
        assert(memcmp(&instruction, &snapshot, sizeof(instruction)) == 0);
    }
}

/**
 * Verify signed/unsigned division metadata, both widths, text, and rollback.
 *
 * @return Zero after all assertions pass.
 */
int main(void) {
    test_registers();
    test_text_and_neighbors();
    puts("A64 SDIV/UDIV tests: PASSED");
    return 0;
}

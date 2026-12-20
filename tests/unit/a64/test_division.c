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
    const struct {
        uint32_t word;
        a64_opcode_t opcode;
        a64_encoding_t encoding;
        unsigned int first_sf;
    } cases[] = {
        {0x1ac00c00, A64_OPCODE_SDIV, A64_ENCODING_SDIV, 0},
        {0x1ac00800, A64_OPCODE_UDIV, A64_ENCODING_UDIV, 0},
        {0x1ac02000, A64_OPCODE_LSLV, A64_ENCODING_LSLV, 0},
        {0x1ac02400, A64_OPCODE_LSRV, A64_ENCODING_LSRV_64, 1}
    };
    for (size_t variant = 0; variant < sizeof(cases) / sizeof(cases[0]); variant++) {
        for (unsigned int sf = cases[variant].first_sf; sf < 2; sf++) {
            for (unsigned int rd = 0; rd < 32; rd++) {
                for (unsigned int rn = 0; rn < 32; rn++) {
                    for (unsigned int rm = 0; rm < 32; rm++) {
                        uint32_t word = cases[variant].word | (sf << 31) | rd | (rn << 5) | (rm << 16);
                        const unsigned int numbers[] = {rd, rn, rm};
                        a64_insn_t instruction;
                        err_t error;
                        err_clear(&error);
                        assert(a64_decode(word, 0x4000, &instruction, &error) == SUCCESS);
                        assert(error.code == ERR_SUCCESS);
                        assert(instruction.raw == word && instruction.address == 0x4000);
                        assert(instruction.opcode == cases[variant].opcode);
                        assert(instruction.encoding == cases[variant].encoding);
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
            assert(a64_decode(cases[variant].word | (sf << 31), 0, &instruction, NULL) == SUCCESS);
        }
    }
}

/** Check the one-source CLZ and RBIT forms across all register pairs. */
static void test_one_source(void) {
    const struct {
        uint32_t word;
        a64_opcode_t opcode;
        a64_encoding_t encoding;
        uint8_t width;
    } cases[] = {
        {0x5ac01000, A64_OPCODE_CLZ, A64_ENCODING_CLZ, 32},
        {0xdac01000, A64_OPCODE_CLZ, A64_ENCODING_CLZ, 64},
        {0xdac00000, A64_OPCODE_RBIT, A64_ENCODING_RBIT_64, 64}
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        for (uint32_t rd = 0; rd < 32; rd++) {
            for (uint32_t rn = 0; rn < 32; rn++) {
                a64_insn_t insn;
                assert(a64_decode(cases[i].word | (rn << 5) | rd, 0, &insn, NULL) == SUCCESS);
                assert(insn.opcode == cases[i].opcode && insn.encoding == cases[i].encoding);
                assert(insn.operand_count == 2 && insn.attributes == A64_ATTR_NONE);
                const uint32_t numbers[] = {rd, rn};
                for (size_t j = 0; j < 2; j++) {
                    const a64_operand_t *op = &insn.operands[j];
                    assert(op->kind == A64_OPERAND_REGISTER);
                    assert(op->access == (j == 0 ? A64_ACCESS_WRITE : A64_ACCESS_READ));
                    assert(op->value.reg.width == cases[i].width && op->value.reg.number == numbers[j]);
                    assert(op->value.reg.kind == (numbers[j] == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
                }
            }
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
    const uint32_t neighbors[] = {0x1ac00000, 0x1ac00400, 0x1ac01000, 0x1ac02400, 0x1ac02800,
                                  0x3ac00800, 0x5ac00c00, 0x5ac00000, 0x5ac11000};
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
    test_one_source();
    test_text_and_neighbors();
    puts("A64 division, variable shifts and bit operations: PASSED");
    return 0;
}

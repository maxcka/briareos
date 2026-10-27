/* Bitfields retain encoded limits; expected validity is independent of tables. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/a64.h"

typedef struct {
    uint32_t word;
    a64_opcode_t opcode;
    a64_encoding_t encoding;
    a64_access_t access;
} bitfield_variant_t;

static const bitfield_variant_t variants[] = {
    {0x13000000, A64_OPCODE_SBFM, A64_ENCODING_SBFM, A64_ACCESS_WRITE},
    {0x33000000, A64_OPCODE_BFM, A64_ENCODING_BFM, A64_ACCESS_READ_WRITE},
    {0x53000000, A64_OPCODE_UBFM, A64_ENCODING_UBFM, A64_ACCESS_WRITE}
};

/**
 * Check one bitfield's selector validity, typed fields, and partial-write access.
 *
 * @param variant Expected operation, encoding, and destination access.
 * @param sf W/X width selector.
 * @param n Encoded N bit, required to equal sf.
 * @param rotate Encoded right-rotation count in bits.
 * @param bound Encoded upper bit bound; full-width bounds are valid.
 * @param rd Destination register number; 31 denotes ZR.
 * @param rn Source register number; 31 denotes ZR.
 */
static void check_bitfield(const bitfield_variant_t *variant, unsigned int sf,
                           unsigned int n, unsigned int rotate, unsigned int bound,
                           unsigned int rd, unsigned int rn) {
    unsigned int width = sf ? 64 : 32;
    uint32_t word = variant->word | (sf << 31) | (n << 22) |
                    (rotate << 16) | (bound << 10) | (rn << 5) | rd;
    a64_insn_t instruction, snapshot;
    err_t error;
    err_clear(&error);
    if (sf != n || rotate >= width || bound >= width) {
        memset(&instruction, 0xa5, sizeof(instruction));
        memcpy(&snapshot, &instruction, sizeof(snapshot));
        assert(a64_decode(word, 0x4000, &instruction, &error) == FAILURE);
        assert(error.code == ERR_A64_UNALLOCATED);
        assert(memcmp(&instruction, &snapshot, sizeof(instruction)) == 0);
        assert(a64_decode(word, 0x4000, &instruction, NULL) == FAILURE);
        assert(memcmp(&instruction, &snapshot, sizeof(instruction)) == 0);
        return;
    }
    assert(a64_decode(word, 0x4000, &instruction, &error) == SUCCESS);
    assert(error.code == ERR_SUCCESS);
    assert(instruction.raw == word && instruction.address == 0x4000);
    assert(instruction.opcode == variant->opcode && instruction.encoding == variant->encoding);
    assert(instruction.attributes == A64_ATTR_NONE && instruction.operand_count == 4);
    for (unsigned int index = 0; index < 2; index++) {
        const a64_operand_t *operand = &instruction.operands[index];
        unsigned int number = index == 0 ? rd : rn;
        assert(operand->kind == A64_OPERAND_REGISTER);
        assert(operand->access == (index == 0 ? variant->access : A64_ACCESS_READ));
        assert(operand->value.reg.number == number && operand->value.reg.width == width);
        assert(operand->value.reg.kind == (number == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
    }
    for (unsigned int index = 2; index < 4; index++) {
        assert(instruction.operands[index].kind == A64_OPERAND_IMMEDIATE);
        assert(instruction.operands[index].access == A64_ACCESS_READ);
        assert(instruction.operands[index].value.imm == (int64_t)(index == 2 ? rotate : bound));
    }
}

/**
 * Exhaust sf/N/immr/imms and test all register pairs at wrap/full-width bounds.
 */
static void test_fields(void) {
    static const unsigned int pairs[][2] = {{0, 1}, {30, 29}, {0, 31}, {31, 0}, {31, 31}, {5, 5}};
    for (size_t variant = 0; variant < sizeof(variants) / sizeof(variants[0]); variant++) {
        for (unsigned int sf = 0; sf < 2; sf++) {
            for (unsigned int n = 0; n < 2; n++) {
                for (unsigned int r = 0; r < 64; r++) {
                    for (unsigned int s = 0; s < 64; s++) {
                        for (size_t pair = 0; pair < sizeof(pairs) / sizeof(pairs[0]); pair++)
                            check_bitfield(&variants[variant], sf, n, r, s, pairs[pair][0], pairs[pair][1]);
                    }
                }
            }
            for (unsigned int rd = 0; rd < 32; rd++) {
                for (unsigned int rn = 0; rn < 32; rn++) {
                    check_bitfield(&variants[variant], sf, sf, 0, sf ? 63 : 31, rd, rn);
                    check_bitfield(&variants[variant], sf, sf, sf ? 63 : 31, 0, rd, rn);
                }
            }
            a64_insn_t instruction;
            assert(a64_decode(variants[variant].word | (sf << 31) | (sf << 22),
                              0, &instruction, NULL) == SUCCESS);
        }
    }
}

/**
 * Check caller-built base text and unsupported adjacent families with rollback.
 */
static void test_format_and_neighbors(void) {
    a64_insn_t instruction = {
        .opcode = A64_OPCODE_BFM, .operand_count = 4,
        .operands = {
            {.kind = A64_OPERAND_REGISTER, .value.reg = {0, 32, A64_REG_GENERAL}},
            {.kind = A64_OPERAND_REGISTER, .value.reg = {31, 32, A64_REG_ZERO}},
            {.kind = A64_OPERAND_IMMEDIATE, .value.imm = 31},
            {.kind = A64_OPERAND_IMMEDIATE, .value.imm = 0}
        }
    };
    FILE *out = tmpfile();
    char text[96];
    assert(out != NULL);
    assert(a64_fprint_insn(out, &instruction, NULL) == SUCCESS);
    rewind(out);
    assert(fgets(text, sizeof(text), out) != NULL);
    assert(strcmp(text, "bfm w0, wzr, #0x1f, #0x0\n") == 0);
    assert(fclose(out) == 0);
    const uint32_t neighbors[] = {0x13800000, 0x73000000}; /* EXTR / unsupported opc=11. */
    a64_insn_t snapshot;
    err_t error;
    memset(&instruction, 0xa5, sizeof(instruction));
    memcpy(&snapshot, &instruction, sizeof(snapshot));
    for (size_t index = 0; index < sizeof(neighbors) / sizeof(neighbors[0]); index++) {
        err_clear(&error);
        assert(a64_decode(neighbors[index], 0, &instruction, &error) == FAILURE);
        assert(error.code == ERR_UNSUPP);
        assert(memcmp(&instruction, &snapshot, sizeof(instruction)) == 0);
    }
}

/**
 * Verify encoded bitfields without evaluating register contents or move masks.
 *
 * @return Zero after all assertions pass.
 */
int main(void) {
    test_fields();
    test_format_and_neighbors();
    puts("A64 bitfield tests: PASSED");
    return 0;
}

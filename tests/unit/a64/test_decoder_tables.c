/*
 * Validate production decoder tables against explicit architectural cases and
 * the JSON example strings. Production links committed generated C into liba64;
 * no second decoder or handwritten table set remains after the parity migration.
 *
 * The boundary expectations are independent of emitted metadata. The separate
 * JSON/objdump test checks the authored strings against an external disassembler,
 * and CLI integration checks the complete loader/decode/format path.
 * Instructions are decoded and formatted here, never executed on an AArch64 CPU.
 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/internal/generated/a64_tables.h"
#include "generated_vectors.h"

/*
 * generated_vectors.h contains expectations copied from the JSON by the
 * emitter. They are not observations from objdump or calculated decoder output.
 * These cases check that decoding plus formatting agrees with the authored
 * examples. A wrong expectation can still pass if the implementation shares it.
 * test_objdump_examples.py separately checks every JSON word/address/assembly
 * tuple against objdump, providing an independent control for these expectations.
 */
static void test_examples(void) {
    assert(a64_generated_vector_count == 2131);
    for (size_t i = 0; i < a64_generated_vector_count; i++) {
        const a64_generated_vector_t *vector = &a64_generated_vectors[i];
        a64_insn_t insn;
        err_t err;
        char text[256];
        FILE *out = tmpfile();

        assert(out != NULL);
        err_clear(&err);
        assert(a64_decode(vector->word, vector->address, &insn, &err) == SUCCESS);
        assert(insn.opcode == vector->opcode);
        assert(insn.encoding == vector->encoding);
        assert(a64_fprint_insn(out, &insn, &err) == SUCCESS);
        /* tmpfile() captures formatter output. Rewind before reading it, then
         * remove only the required trailing newline: operands must match exactly. */
        rewind(out);
        assert(fgets(text, sizeof(text), out) != NULL);
        assert(strlen(text) == strlen(vector->assembly) + 1);
        assert(text[strlen(text) - 1] == '\n');
        text[strlen(text) - 1] = '\0';
        assert(strcmp(text, vector->assembly) == 0);
        assert(fclose(out) == 0);
    }
}

/**
 * Check immediate arithmetic across widths, scaling, flags, and register 31.
 *
 * Concrete ADD/ADDS/SUB/SUBS word layouts supply the input; expected operand
 * roles and scaled integer values do not come from the generated recipes.
 */
static void test_immediate_arithmetic(void) {
    const a64_opcode_t opcodes[] = {A64_OPCODE_ADD, A64_OPCODE_ADDS,
                                    A64_OPCODE_SUB, A64_OPCODE_SUBS};
    const a64_encoding_t encodings[] = {A64_ENCODING_ADD_IMMEDIATE, A64_ENCODING_ADDS_IMMEDIATE,
                                        A64_ENCODING_SUB_IMMEDIATE, A64_ENCODING_SUBS_IMMEDIATE};
    const uint32_t registers[][2] = {{0, 1}, {30, 30}, {31, 0}, {0, 31}, {31, 31}};
    const uint32_t immediates[] = {0, 1, 4095};
    for (uint32_t variant = 0; variant < 4; variant++) {
        bool flags = (variant & 1) != 0;
        for (uint32_t sf = 0; sf < 2; sf++) {
            for (uint32_t sh = 0; sh < 2; sh++) {
                for (size_t pair = 0; pair < sizeof(registers) / sizeof(registers[0]); pair++) {
                    uint32_t rd = registers[pair][0];
                    uint32_t rn = registers[pair][1];
                    for (size_t i = 0; i < sizeof(immediates) / sizeof(immediates[0]); i++) {
                        uint32_t word = UINT32_C(0x11000000) | (variant << 29) | (sf << 31) |
                                        (sh << 22) | (immediates[i] << 10) | (rn << 5) | rd;
                        a64_insn_t insn;
                        err_t err;
                        err_clear(&err);
                        assert(a64_decode(word, UINT64_C(0x4000), &insn, &err) == SUCCESS);
                        assert(err.code == ERR_SUCCESS);
                        assert(insn.raw == word && insn.address == UINT64_C(0x4000));
                        assert(insn.opcode == opcodes[variant]);
                        assert(insn.encoding == encodings[variant]);
                        assert(insn.attributes == (flags ? A64_ATTR_SETS_FLAGS : A64_ATTR_NONE));
                        assert(insn.operand_count == 3);
                        assert(insn.operands[0].kind == A64_OPERAND_REGISTER);
                        assert(insn.operands[0].access == A64_ACCESS_WRITE);
                        assert(insn.operands[0].value.reg.number == rd);
                        assert(insn.operands[0].value.reg.width == (sf ? 64 : 32));
                        a64_reg_kind_t destination_kind = A64_REG_GENERAL;
                        if (rd == 31)
                            destination_kind = flags ? A64_REG_ZERO : A64_REG_SP;
                        assert(insn.operands[0].value.reg.kind == destination_kind);
                        assert(insn.operands[1].kind == A64_OPERAND_REGISTER);
                        assert(insn.operands[1].access == A64_ACCESS_READ);
                        assert(insn.operands[1].value.reg.number == rn);
                        assert(insn.operands[1].value.reg.width == (sf ? 64 : 32));
                        assert(insn.operands[1].value.reg.kind == (rn == 31 ? A64_REG_SP : A64_REG_GENERAL));
                        assert(insn.operands[2].kind == A64_OPERAND_IMMEDIATE);
                        assert(insn.operands[2].access == A64_ACCESS_READ);
                        assert(insn.operands[2].value.imm == (int64_t)immediates[i] * (sh ? 4096 : 1));
                    }
                }
            }
        }
    }
}

/**
 * Check B/BL's signed byte displacement and call metadata in the production decoder.
 *
 * Explicit imm26/displacement pairs cover zero, either sign, and the full
 * signed range. Addresses at either end of uint64_t test target wraparound.
 * Check each result against these explicit expected values and attributes.
 */
static void test_direct_branch_boundaries(void) {
    const struct {
        uint32_t imm26;
        int64_t displacement;
    } cases[] = {
        {UINT32_C(0x02000000), -INT64_C(134217728)},
        {UINT32_C(0x03ffffff), -INT64_C(4)},
        {UINT32_C(0x00000000), INT64_C(0)},
        {UINT32_C(0x00000001), INT64_C(4)},
        {UINT32_C(0x00000007), INT64_C(28)},
        {UINT32_C(0x01234567), INT64_C(76354972)},
        {UINT32_C(0x01ffffff), INT64_C(134217724)}
    };
    const uint64_t addresses[] = {0, UINT64_C(0x4000), UINT64_MAX - 3};
    const struct {
        uint32_t base;
        a64_opcode_t opcode;
        a64_encoding_t encoding;
        uint32_t attributes;
    } variants[] = {
        {UINT32_C(0x14000000), A64_OPCODE_B, A64_ENCODING_B_IMMEDIATE,
         A64_ATTR_BRANCH},
        {UINT32_C(0x94000000), A64_OPCODE_BL, A64_ENCODING_BL_IMMEDIATE,
         A64_ATTR_BRANCH | A64_ATTR_CALL}
    };

    for (size_t variant = 0; variant < sizeof(variants) / sizeof(variants[0]); variant++) {
        for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
            uint32_t word = variants[variant].base | cases[i].imm26;
            for (size_t j = 0; j < sizeof(addresses) / sizeof(addresses[0]); j++) {
                a64_insn_t insn;
                err_t err;
                err_clear(&err);
                assert(a64_decode(word, addresses[j], &insn, &err) == SUCCESS);
                assert(err.code == ERR_SUCCESS);
                assert(insn.raw == word);
                assert(insn.address == addresses[j]);
                assert(insn.opcode == variants[variant].opcode);
                assert(insn.encoding == variants[variant].encoding);
                assert(insn.attributes == variants[variant].attributes);
                assert(insn.operand_count == 1);
                assert(insn.operands[0].kind == A64_OPERAND_BRANCH_TARGET);
                assert(insn.operands[0].access == A64_ACCESS_READ);
                assert(insn.operands[0].value.branch_target.displacement == cases[i].displacement);
                assert(insn.operands[0].value.branch_target.address ==
                       addresses[j] + (uint64_t)cases[i].displacement);
            }
        }
    }
}

/**
 * Check all B.cond selectors, signed imm19 boundaries, and condition spelling.
 *
 * The production decoder must preserve target-then-condition operand order. The formatter
 * moves the condition into the mnemonic suffix, including AL and NV. Addresses
 * at the uint64_t limits exercise wrapped targets without executing a branch.
 */
static void test_conditional_branches(void) {
    const struct {
        uint32_t imm19;
        int64_t displacement;
    } cases[] = {
        {UINT32_C(0x40000), -INT64_C(1048576)},
        {UINT32_C(0x7ffff), -INT64_C(4)},
        {UINT32_C(0x00000), INT64_C(0)},
        {UINT32_C(0x00001), INT64_C(4)},
        {UINT32_C(0x3ffff), INT64_C(1048572)}
    };
    const uint64_t addresses[] = {0, UINT64_C(0x4000), UINT64_MAX - 3};
    const char *const conditions[] = {
        "eq", "ne", "cs", "cc", "mi", "pl", "vs", "vc",
        "hi", "ls", "ge", "lt", "gt", "le", "al", "nv"
    };

    for (uint32_t condition = 0; condition < 16; condition++) {
        for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
            uint32_t word = UINT32_C(0x54000000) | (cases[i].imm19 << 5) | condition;
            for (size_t j = 0; j < sizeof(addresses) / sizeof(addresses[0]); j++) {
                a64_insn_t insn;
                err_t err;
                err_clear(&err);
                assert(a64_decode(word, addresses[j], &insn, &err) == SUCCESS);
                assert(err.code == ERR_SUCCESS);
                assert(insn.raw == word && insn.address == addresses[j]);
                assert(insn.opcode == A64_OPCODE_B);
                assert(insn.encoding == A64_ENCODING_B_CONDITIONAL);
                assert(insn.attributes == (A64_ATTR_BRANCH | A64_ATTR_CONDITIONAL));
                assert(insn.operand_count == 2);
                assert(insn.operands[0].kind == A64_OPERAND_BRANCH_TARGET);
                assert(insn.operands[0].access == A64_ACCESS_READ);
                assert(insn.operands[0].value.branch_target.displacement == cases[i].displacement);
                assert(insn.operands[0].value.branch_target.address ==
                       addresses[j] + (uint64_t)cases[i].displacement);
                assert(insn.operands[1].kind == A64_OPERAND_CONDITION);
                assert(insn.operands[1].access == A64_ACCESS_READ);
                assert(insn.operands[1].value.condition == (a64_condition_t)condition);

                // One target per condition is enough to check suffix spelling
                // and the absence of a redundant condition operand in text.
                if (i == 2 && j == 1) {
                    char text[128];
                    char expected[128];
                    FILE *out = tmpfile();
                    assert(out != NULL);
                    assert(a64_fprint_insn(out, &insn, &err) == SUCCESS);
                    rewind(out);
                    assert(fgets(text, sizeof(text), out) != NULL);
                    snprintf(expected, sizeof(expected), "b.%s 0x4000\n", conditions[condition]);
                    assert(strcmp(text, expected) == 0);
                    assert(fclose(out) == 0);
                }
            }
        }
    }

    // Bit 4 selects a different encoding. B.cond must not overmatch it.
    for (uint32_t condition = 0; condition < 16; condition++) {
        uint32_t word = UINT32_C(0x54000010) | condition;
        a64_insn_t insn, snapshot;
        err_t err;
        memset(&insn, 0xa5, sizeof(insn));
        memcpy(&snapshot, &insn, sizeof(insn));
        err_clear(&err);
        assert(a64_decode(word, 0, &insn, &err) == FAILURE);
        assert(err.code == ERR_UNSUPP);
        assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
    }
}

/**
 * Check width, access, register-31 roles, and scaled byte offsets independently.
 *
 * Zero/small/maximum offsets and five Rt/Rn pairs give 60 cases in production.
 * The base is always 64-bit even for W transfers. Neither loads nor stores
 * write back to the base in this addressing mode.
 */
static void test_unsigned_offset_boundaries(void) {
    const struct {
        uint32_t base;
        a64_encoding_t encoding;
        bool load;
        uint8_t width;
    } variants[] = {
        {UINT32_C(0xb9000000), A64_ENCODING_STR_IMMEDIATE_UNSIGNED_OFFSET_32, false, 32},
        {UINT32_C(0xb9400000), A64_ENCODING_LDR_IMMEDIATE_UNSIGNED_OFFSET_32, true, 32},
        {UINT32_C(0xf9000000), A64_ENCODING_STR_IMMEDIATE_UNSIGNED_OFFSET_64, false, 64},
        {UINT32_C(0xf9400000), A64_ENCODING_LDR_IMMEDIATE_UNSIGNED_OFFSET_64, true, 64}
    };
    const uint32_t immediates[] = {0, 1, 4095};
    const uint32_t registers[][2] = {{0, 1}, {30, 30}, {31, 0}, {0, 31}, {31, 31}};
    for (size_t variant = 0; variant < sizeof(variants) / sizeof(variants[0]); variant++) {
        for (size_t i = 0; i < sizeof(immediates) / sizeof(immediates[0]); i++) {
            for (size_t pair = 0; pair < sizeof(registers) / sizeof(registers[0]); pair++) {
                uint32_t rt = registers[pair][0];
                uint32_t rn = registers[pair][1];
                uint32_t word = variants[variant].base | (immediates[i] << 10) | (rn << 5) | rt;
                a64_insn_t insn;
                err_t err;
                bool load = variants[variant].load;
                err_clear(&err);
                assert(a64_decode(word, UINT64_C(0x4000), &insn, &err) == SUCCESS);
                assert(err.code == ERR_SUCCESS);
                assert(insn.raw == word && insn.address == UINT64_C(0x4000));
                assert(insn.opcode == (load ? A64_OPCODE_LDR : A64_OPCODE_STR));
                assert(insn.encoding == variants[variant].encoding);
                assert(insn.attributes == (load ? A64_ATTR_LOAD : A64_ATTR_STORE));
                assert(insn.operand_count == 2);
                assert(insn.operands[0].kind == A64_OPERAND_REGISTER);
                assert(insn.operands[0].access == (load ? A64_ACCESS_WRITE : A64_ACCESS_READ));
                assert(insn.operands[0].value.reg.number == rt);
                assert(insn.operands[0].value.reg.width == variants[variant].width);
                assert(insn.operands[0].value.reg.kind == (rt == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
                assert(insn.operands[1].kind == A64_OPERAND_MEMORY);
                assert(insn.operands[1].access == (load ? A64_ACCESS_READ : A64_ACCESS_WRITE));
                const a64_memory_t *memory = &insn.operands[1].value.memory;
                assert(memory->base.number == rn);
                assert(memory->base.width == 64);
                assert(memory->base.kind == (rn == 31 ? A64_REG_SP : A64_REG_GENERAL));
                assert(memory->base_access == A64_ACCESS_READ);
                assert(memory->mode == A64_MEMORY_OFFSET);
                assert(memory->access_width == variants[variant].width);
                assert(memory->offset.kind == A64_MEMORY_OFFSET_IMMEDIATE);
                assert(memory->offset.value.immediate ==
                       (int64_t)immediates[i] * (variants[variant].width / 8));
            }
        }
    }

    // SIMD and prefetch remain outside current production coverage.
    const uint32_t unsupported[] = {UINT32_C(0x3d400000),
                                    UINT32_C(0xf9800000)};
    for (size_t i = 0; i < sizeof(unsupported) / sizeof(unsupported[0]); i++) {
        a64_insn_t insn, snapshot;
        err_t err;
        memset(&insn, 0xa5, sizeof(insn));
        memcpy(&snapshot, &insn, sizeof(insn));
        err_clear(&err);
        assert(a64_decode(unsupported[i], 0, &insn, &err) == FAILURE);
        assert(err.code == ERR_UNSUPP);
        assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
    }
}

/**
 * Check signed offsets, writeback metadata, and the shared overlap rule.
 *
 * Fifty permitted cases in production cover both modes, offset boundaries,
 * ordinary registers, and SP/ZR. Every ordinary Rn == Rt is then rejected
 * at five offsets in each mode, preserving every byte of the caller's output.
 */
static void test_indexed_ldr_boundaries(void) {
    const struct {
        uint32_t base;
        a64_encoding_t encoding;
        a64_memory_mode_t mode;
    } variants[] = {
        {UINT32_C(0xf8400400), A64_ENCODING_LDR_IMMEDIATE_POST_INDEX_64, A64_MEMORY_POST_INDEX},
        {UINT32_C(0xf8400c00), A64_ENCODING_LDR_IMMEDIATE_PRE_INDEX_64, A64_MEMORY_PRE_INDEX}
    };
    const int32_t offsets[] = {-256, -1, 0, 1, 255};
    const uint32_t registers[][2] = {{0, 1}, {30, 29}, {31, 0}, {0, 31}, {31, 31}};
    for (size_t mode = 0; mode < sizeof(variants) / sizeof(variants[0]); mode++) {
        for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
            uint32_t encoded = ((uint32_t)offsets[i] & UINT32_C(0x1ff)) << 12;
            for (size_t pair = 0; pair < sizeof(registers) / sizeof(registers[0]); pair++) {
                uint32_t rt = registers[pair][0];
                uint32_t rn = registers[pair][1];
                uint32_t word = variants[mode].base | encoded | (rn << 5) | rt;
                a64_insn_t insn;
                err_t err;
                err_clear(&err);
                assert(a64_decode(word, UINT64_C(0x4000), &insn, &err) == SUCCESS);
                assert(err.code == ERR_SUCCESS);
                assert(insn.raw == word && insn.address == UINT64_C(0x4000));
                assert(insn.opcode == A64_OPCODE_LDR);
                assert(insn.encoding == variants[mode].encoding);
                assert(insn.attributes == A64_ATTR_LOAD);
                assert(insn.operand_count == 2);
                assert(insn.operands[0].kind == A64_OPERAND_REGISTER);
                assert(insn.operands[0].access == A64_ACCESS_WRITE);
                assert(insn.operands[0].value.reg.number == rt);
                assert(insn.operands[0].value.reg.width == 64);
                assert(insn.operands[0].value.reg.kind == (rt == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
                assert(insn.operands[1].kind == A64_OPERAND_MEMORY);
                assert(insn.operands[1].access == A64_ACCESS_READ);
                const a64_memory_t *memory = &insn.operands[1].value.memory;
                assert(memory->mode == variants[mode].mode);
                assert(memory->base.number == rn);
                assert(memory->base.width == 64);
                assert(memory->base.kind == (rn == 31 ? A64_REG_SP : A64_REG_GENERAL));
                assert(memory->base_access == A64_ACCESS_READ_WRITE);
                assert(memory->access_width == 64);
                assert(memory->offset.kind == A64_MEMORY_OFFSET_IMMEDIATE);
                assert(memory->offset.value.immediate == offsets[i]);
            }
            for (uint32_t reg = 0; reg < 31; reg++) {
                uint32_t word = variants[mode].base | encoded | (reg << 5) | reg;
                a64_insn_t insn, snapshot;
                err_t err;
                memset(&insn, 0xa5, sizeof(insn));
                memcpy(&snapshot, &insn, sizeof(insn));
                err_clear(&err);
                assert(a64_decode(word, 0, &insn, &err) == FAILURE);
                assert(err.code == ERR_A64_UNPREDICTABLE);
                assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
            }
        }
    }
    // The public decoder contract permits callers to omit error details.
    a64_insn_t insn, snapshot;
    memset(&insn, 0xa5, sizeof(insn));
    memcpy(&snapshot, &insn, sizeof(insn));
    assert(a64_decode(UINT32_C(0xf8400c00), 0, &insn, NULL) == FAILURE);
    assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
}

/**
 * Check index/base roles and scaling without relying on reference agreement.
 *
 * Twelve cases in production cover both scale values and ordinary/31 register
 * positions. All roles can use number 31: Rt/Rm are ZR, Rn is SP. Unlike the
 * indexed load forms, equal ordinary register numbers are permitted here.
 */
static void test_register_offset_values(void) {
    const uint32_t registers[][3] = {
        {0, 1, 2}, {30, 30, 30}, {31, 0, 1}, {0, 31, 1}, {0, 1, 31}, {31, 31, 31}
    };
    for (size_t tuple = 0; tuple < sizeof(registers) / sizeof(registers[0]); tuple++) {
        uint32_t rt = registers[tuple][0];
        uint32_t rn = registers[tuple][1];
        uint32_t rm = registers[tuple][2];
        for (uint32_t scale = 0; scale < 2; scale++) {
            uint32_t word = UINT32_C(0xf8606800) | (rm << 16) |
                            (scale << 12) | (rn << 5) | rt;
            a64_insn_t insn;
            err_t err;
            err_clear(&err);
            assert(a64_decode(word, UINT64_C(0x4000), &insn, &err) == SUCCESS);
            assert(err.code == ERR_SUCCESS);
            assert(insn.raw == word && insn.address == UINT64_C(0x4000));
            assert(insn.opcode == A64_OPCODE_LDR);
            assert(insn.encoding == A64_ENCODING_LDR_REGISTER_OFFSET_64);
            assert(insn.attributes == A64_ATTR_LOAD);
            assert(insn.operand_count == 2);
            assert(insn.operands[0].kind == A64_OPERAND_REGISTER);
            assert(insn.operands[0].access == A64_ACCESS_WRITE);
            assert(insn.operands[0].value.reg.number == rt);
            assert(insn.operands[0].value.reg.width == 64);
            assert(insn.operands[0].value.reg.kind == (rt == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
            assert(insn.operands[1].kind == A64_OPERAND_MEMORY);
            assert(insn.operands[1].access == A64_ACCESS_READ);
            const a64_memory_t *memory = &insn.operands[1].value.memory;
            assert(memory->base.number == rn);
            assert(memory->base.width == 64);
            assert(memory->base.kind == (rn == 31 ? A64_REG_SP : A64_REG_GENERAL));
            assert(memory->mode == A64_MEMORY_OFFSET);
            assert(memory->base_access == A64_ACCESS_READ);
            assert(memory->access_width == 64);
            assert(memory->offset.kind == A64_MEMORY_OFFSET_REGISTER);
            const a64_memory_register_offset_t *offset = &memory->offset.value.reg;
            assert(offset->reg.number == rm);
            assert(offset->reg.width == 64);
            assert(offset->reg.kind == (rm == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
            assert(offset->extend == A64_EXTEND_LSL);
            assert(offset->shift == (scale ? 3 : 0));
        }
    }

    // Allocated extension selectors are 010/011/110/111.
    // Reserved selectors must not match any supported descriptor.
    for (uint32_t option = 0; option < 8; option++) {
        if ((option & 2) != 0)
            continue;
        for (uint32_t scale = 0; scale < 2; scale++) {
            uint32_t word = UINT32_C(0xf8600800) | (option << 13) | (scale << 12);
            a64_insn_t insn, snapshot;
            err_t err;
            memset(&insn, 0xa5, sizeof(insn));
            memcpy(&snapshot, &insn, sizeof(insn));
            err_clear(&err);
            assert(a64_decode(word, 0, &insn, &err) == FAILURE);
            assert(err.code == ERR_UNSUPP);
            assert(memcmp(&insn, &snapshot, sizeof(insn)) == 0);
        }
    }
}

/** Validate production metadata, then check values, errors, and exact strings. */
int main(void) {
    err_t err;

    err_clear(&err);
    assert(a64_validate_decode_tables(&err) == SUCCESS);
    assert(err.code == ERR_SUCCESS);
    assert(a64_decode_root_node_count == 6);
    test_immediate_arithmetic();
    test_direct_branch_boundaries();
    test_conditional_branches();
    test_unsigned_offset_boundaries();
    test_indexed_ldr_boundaries();
    test_register_offset_values();
    test_examples();
    printf("A64 production tables: PASSED (%zu examples and independent boundary checks)\n",
           a64_generated_vector_count);
    return 0;
}

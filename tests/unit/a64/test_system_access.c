#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "a64/internal/a64.h"

/** Check selector extraction for both directions independently of access permissions. */
static void test_register_transfers(void) {
    const struct {
        uint32_t mrs;
        uint32_t msr;
        a64_system_register_t expected;
    } cases[] = {
        {0xd53ec000, 0xd51ec000, {3, 6, 12, 0, 0}}, /* VBAR_EL3 */
        {0xd5384200, 0xd5184200, {3, 0, 4, 2, 0}},  /* SPSel */
        {0xd5300240, 0xd5100240, {2, 0, 0, 2, 2}},   /* MDSCR_EL1 */
        {0xd5380760, 0xd5180760, {3, 0, 0, 7, 3}}, /* ID_AA64MMFR3_EL1 */
        {0xd5300000, 0xd5100000, {2, 0, 0, 0, 0}},
        {0xd53fffe0, 0xd51fffe0, {3, 7, 15, 15, 7}}
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        for (unsigned rt = 0; rt < 32; rt++) {
            for (unsigned write = 0; write < 2; write++) {
                uint32_t word = (write ? cases[i].msr : cases[i].mrs) | rt;
                a64_insn_t insn;
                assert(a64_decode(word, 0x1000, &insn, NULL) == SUCCESS);
                assert(insn.opcode == (write ? A64_OPCODE_MSR : A64_OPCODE_MRS));
                assert(insn.encoding == (write ? A64_ENCODING_MSR_REGISTER : A64_ENCODING_MRS_REGISTER));
                assert(insn.operand_count == 2 && insn.attributes == A64_ATTR_NONE);
                const a64_operand_t *system = &insn.operands[write ? 0 : 1];
                const a64_operand_t *gpr = &insn.operands[write ? 1 : 0];
                assert(system->kind == A64_OPERAND_SYSTEM_REGISTER);
                assert(system->access == (write ? A64_ACCESS_WRITE : A64_ACCESS_READ));
                const a64_system_register_t *reg = &system->value.system_reg;
                const a64_system_register_t *expected = &cases[i].expected;
                assert(reg->op0 == expected->op0 && reg->op1 == expected->op1);
                assert(reg->crn == expected->crn && reg->crm == expected->crm);
                assert(reg->op2 == expected->op2);
                assert(gpr->kind == A64_OPERAND_REGISTER);
                assert(gpr->access == (write ? A64_ACCESS_READ : A64_ACCESS_WRITE));
                assert(gpr->value.reg.number == rt && gpr->value.reg.width == 64);
                assert(gpr->value.reg.kind == (rt == 31 ? A64_REG_ZERO : A64_REG_GENERAL));
            }
        }
    }
}

/** Check name lookup against assembled register writes and reject malformed selectors. */
static void test_system_register_lookup(void) {
    const struct {
        const char *name;
        const char *selector;
        const char *expected_name;
        uint32_t word;
    } cases[] = {
        {"VBAR_EL3", "S3_6_C12_C0_0", "vbar_el3", 0xd51ec000},
        {"ScR_EL3", "s3_6_c1_c1_0", "scr_el3", 0xd51e1112},
        {"SCTLR_EL3", "s3_6_c1_c0_0", "sctlr_el3", 0xd51e1000},
        {"SPSR_EL3", "s3_6_c4_c0_0", "spsr_el3", 0xd51e4010},
        {"SPSel", "s3_0_c4_c2_0", "spsel", 0xd5184200},
        {"ELR_EL3", "s3_6_c4_c0_1", "elr_el3", 0xd51e4031},
        {"MDSCR_EL1", "s2_0_c0_c2_2", "mdscr_el1", 0xd5100240},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        a64_insn_t insn;
        assert(a64_decode(cases[i].word, 0, &insn, NULL) == SUCCESS);
        const a64_system_register_t *expected = &insn.operands[0].value.system_reg;
        const char *inputs[] = {cases[i].name, cases[i].selector};
        for (size_t j = 0; j < sizeof(inputs) / sizeof(inputs[0]); j++) {
            a64_system_register_t reg;
            assert(a64_parse_system_register(inputs[j], &reg));
            assert(reg.op0 == expected->op0 && reg.op1 == expected->op1);
            assert(reg.crn == expected->crn && reg.crm == expected->crm && reg.op2 == expected->op2);
            const char *name = a64_system_register_name(&reg);
            assert(name != NULL && strcmp(name, cases[i].expected_name) == 0);
        }
    }

    a64_system_register_t reg;
    assert(a64_parse_system_register("s3_7_c15_c15_7", &reg));
    assert(a64_system_register_name(&reg) == NULL);
    const char *bad[] = {NULL, "", "not_a_register", "VBAR_EL", "s1_7_c15_c15_7", "s3_8_c15_c15_7",
                         "s3_7_c16_c15_7", "s3_7_c15_c16_7", "s3_7_c15_c15_8",
                         "s3_7_c15_c15_7_", "s3_7_c15_c15_", "s3_7_c-1_c15_7",
                         "s3_7_c+1_c15_7", "s3_7_c 1_c15_7", "s3_7_c9999999999_c15_7"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        assert(!a64_parse_system_register(bad[i], &reg));
        assert(reg.op0 == 3 && reg.op1 == 7 && reg.crn == 15 && reg.crm == 15 && reg.op2 == 7);
    }
    assert(!a64_parse_system_register("vbar_el3", NULL));
    assert(a64_system_register_name(NULL) == NULL);
    reg.op0 = 1;
    assert(a64_system_register_name(&reg) == NULL);
}

/** Check immediate MSR destination identity, access and unsigned literal ranges. */
static void test_pstate_immediates(void) {
    const struct {
        uint32_t base;
        unsigned max_immediate;
        a64_encoding_t encoding;
        a64_pstate_field_t field;
        a64_access_t access;
    } cases[] = {
        {0xd50040bf, 1, A64_ENCODING_MSR_IMMEDIATE_SPSEL, A64_PSTATE_SPSEL, A64_ACCESS_WRITE},
        {0xd50340ff, 15, A64_ENCODING_MSR_IMMEDIATE_DAIFCLR, A64_PSTATE_DAIFCLR, A64_ACCESS_READ_WRITE}
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        for (unsigned imm = 0; imm <= cases[i].max_immediate; imm++) {
            a64_insn_t insn;
            assert(a64_decode(cases[i].base | (imm << 8), 0x1000, &insn, NULL) == SUCCESS);
            assert(insn.opcode == A64_OPCODE_MSR && insn.encoding == cases[i].encoding);
            assert(insn.operand_count == 2 && insn.attributes == A64_ATTR_NONE);
            assert(insn.operands[0].kind == A64_OPERAND_PSTATE_FIELD);
            assert(insn.operands[0].access == cases[i].access);
            assert(insn.operands[0].value.pstate_field == cases[i].field);
            assert(insn.operands[1].kind == A64_OPERAND_IMMEDIATE);
            assert(insn.operands[1].access == A64_ACCESS_READ && insn.operands[1].value.imm == imm);
        }
    }
}

/** Check adjacent unsupported encodings and that a failed decode preserves its output. */
static void test_unsupported_neighbors(void) {
    const uint32_t words[] = {
        0xd52b7a20, /* SYSL */
        0xd50344df, /* MSR DAIFSet, #4 */
        0xd50042bf, /* SPSel selector with high CRm bits */
        0xd50040be  /* Rt must be 31 on immediate MSR */
    };
    a64_insn_t insn;
    a64_insn_t original;
    memset(&insn, 0x5a, sizeof(insn));
    memcpy(&original, &insn, sizeof(original));

    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        err_t err = {0};
        assert(a64_decode(words[i], 0x1000, &insn, &err) == FAILURE);
        assert(err.code == ERR_UNSUPP);
        assert(memcmp(&insn, &original, sizeof(insn)) == 0);
    }
}

/** Check that invalid caller-built selector values fail formatting. */
static void test_invalid_operands(void) {
    FILE *stream = tmpfile();
    assert(stream != NULL);
    a64_insn_t insn;
    err_t err = {0};

    assert(a64_decode(0xd51ec000, 0x1000, &insn, NULL) == SUCCESS);
    insn.operands[0].value.system_reg.op0 = 1;
    assert(a64_fprint_insn(stream, &insn, &err) == FAILURE);
    assert(err.code == ERR_BAD_INPUT);

    assert(a64_decode(0xd50344ff, 0x1000, &insn, NULL) == SUCCESS);
    insn.operands[0].value.pstate_field = A64_PSTATE_INVALID;
    assert(a64_fprint_insn(stream, &insn, &err) == FAILURE);
    assert(err.code == ERR_BAD_INPUT);
    assert(fclose(stream) == 0);
}

/**
 * Verify structured system-access decoding and failure handling.
 *
 * @return Zero after all assertions pass.
 */
int main(void) {
    test_register_transfers();
    test_system_register_lookup();
    test_pstate_immediates();
    test_unsupported_neighbors();
    test_invalid_operands();
    puts("A64 system-access tests: PASSED");
    return 0;
}

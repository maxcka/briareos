#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "a64/flow.h"

/**
 * Decode a fixture word and classify the resulting instruction.
 *
 * @param word Literal A64 instruction word.
 * @param address Aligned virtual byte address to supply to the decoder.
 * @return The classification, after requiring both operations to succeed.
 */
static a64_flow_t classify(uint32_t word, uint64_t address) {
    a64_insn_t insn;
    a64_flow_t flow;

    assert(a64_decode(word, address, &insn, NULL) == SUCCESS);
    assert(a64_classify_flow(&insn, &flow, NULL) == SUCCESS);
    return flow;
}

/**
 * Verify a rejected input leaves the caller's entire classification intact.
 *
 * @param insn Instruction to classify, or NULL to exercise argument checks.
 * @param code Expected error code.
 */
static void expect_failure(const a64_insn_t *insn, err_code_t code) {
    a64_flow_t flow;
    unsigned char before[sizeof(flow)];
    err_t err = {0};

    memset(&flow, 0xa5, sizeof(flow));
    memcpy(before, &flow, sizeof(before));
    assert(a64_classify_flow(insn, &flow, &err) == FAILURE);
    assert(err.code == code);
    assert(memcmp(&flow, before, sizeof(flow)) == 0);
}

/** Verify the target addresses, fallthroughs and link effects of direct forms. */
static void test_direct_flow(void) {
    static const struct {
        uint32_t word;
        a64_flow_kind_t kind;
        uint64_t target;
    } cases[] = {
        {0x14000004, A64_FLOW_DIRECT_BRANCH, 0x1010},      /* b .+16 */
        {0x94000000, A64_FLOW_DIRECT_CALL, 0x1000},        /* bl . */
        {0x97ffffff, A64_FLOW_DIRECT_CALL, 0x0ffc},        /* bl .-4 */
        {0x54000080, A64_FLOW_CONDITIONAL_BRANCH, 0x1010}, /* b.eq .+16 */
        {0x5400008e, A64_FLOW_DIRECT_BRANCH, 0x1010},      /* b.al .+16 */
        {0x5400008f, A64_FLOW_DIRECT_BRANCH, 0x1010},      /* b.nv .+16 */
        {0x34000083, A64_FLOW_CONDITIONAL_BRANCH, 0x1010}, /* cbz w3, .+16 */
        {0xb5ffffe4, A64_FLOW_CONDITIONAL_BRANCH, 0x0ffc}, /* cbnz x4, .-4 */
        {0xb6400085, A64_FLOW_CONDITIONAL_BRANCH, 0x1010}, /* tbz x5, #40, .+16 */
        {0x371fffe6, A64_FLOW_CONDITIONAL_BRANCH, 0x0ffc}, /* tbnz w6, #3, .-4 */
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        a64_flow_t flow = classify(cases[i].word, 0x1000);
        assert(flow.kind == cases[i].kind);
        assert(flow.target.address == cases[i].target);
        if (flow.kind == A64_FLOW_CONDITIONAL_BRANCH)
            assert(flow.fallthrough == 0x1004);

        if (flow.kind == A64_FLOW_DIRECT_CALL) {
            assert(flow.link.return_address == 0x1004);
            assert(flow.link.reg.number == 30 && flow.link.reg.width == 64);
            assert(flow.link.reg.kind == A64_REG_GENERAL);
        }
    }
}

/** Verify that indirect branches, calls, and returns preserve their registers. */
static void test_register_flow(void) {
    static const struct {
        uint32_t word;
        a64_flow_kind_t kind;
        unsigned int number;
        a64_reg_kind_t reg_kind;
    } cases[] = {
        {0xd61f0120, A64_FLOW_INDIRECT_BRANCH, 9, A64_REG_GENERAL}, /* br x9 */
        {0xd61f03e0, A64_FLOW_INDIRECT_BRANCH, 31, A64_REG_ZERO},   /* br xzr */
        {0xd63f03c0, A64_FLOW_INDIRECT_CALL, 30, A64_REG_GENERAL}, /* blr x30 */
        {0xd65f03c0, A64_FLOW_RETURN, 30, A64_REG_GENERAL},        /* ret */
        {0xd65f00e0, A64_FLOW_RETURN, 7, A64_REG_GENERAL},         /* ret x7 */
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        a64_flow_t flow = classify(cases[i].word, 0x1000);
        assert(flow.kind == cases[i].kind);
        assert(flow.target.reg.number == cases[i].number);
        assert(flow.target.reg.kind == cases[i].reg_kind && flow.target.reg.width == 64);
        if (flow.kind == A64_FLOW_INDIRECT_CALL) {
            assert(flow.link.return_address == 0x1004);
            assert(flow.link.reg.number == 30 && flow.link.reg.width == 64);
            assert(flow.link.reg.kind == A64_REG_GENERAL);
        }
    }
}

/** Check exact operandless ERET and its unresolved exception-return flow. */
static void test_exception_return(void) {
    const uint32_t eret = 0xd69f03e0;
    a64_insn_t insn;
    a64_flow_t flow;
    assert(a64_decode(eret, 0x1000, &insn, NULL) == SUCCESS);
    assert(insn.opcode == A64_OPCODE_ERET && insn.encoding == A64_ENCODING_ERET);
    assert(insn.operand_count == 0 && insn.attributes == A64_ATTR_BRANCH);
    assert(a64_classify_flow(&insn, &flow, NULL) == SUCCESS);
    assert(flow.kind == A64_FLOW_EXCEPTION_RETURN);

    insn.operand_count = 1;
    expect_failure(&insn, ERR_BAD_INPUT);
    insn.operand_count = 0;
    insn.encoding = A64_ENCODING_RET_REGISTER;
    expect_failure(&insn, ERR_BAD_INPUT);

    const uint32_t neighbors[] = {0xd69f0bff, 0xd69f0fff, 0xd6bf03e0, 0xd69f03e1};
    unsigned char before[sizeof(insn)];
    memcpy(before, &insn, sizeof(before));
    for (size_t i = 0; i < sizeof(neighbors) / sizeof(neighbors[0]); i++) {
        err_t err = {0};
        assert(a64_decode(neighbors[i], 0x1000, &insn, &err) == FAILURE);
        assert(err.code == ERR_UNSUPP);
        assert(memcmp(&insn, before, sizeof(insn)) == 0);
    }
}

/** Check the exception instructions' unsigned immediates and lack of fallthrough. */
static void test_exception_instructions(void) {
    static const struct {
        uint32_t word;
        uint16_t immediate;
        a64_opcode_t opcode;
        a64_encoding_t encoding;
    } cases[] = {
        {0x00000000, 0x0000, A64_OPCODE_UDF, A64_ENCODING_UDF},
        {0x00001234, 0x1234, A64_OPCODE_UDF, A64_ENCODING_UDF},
        {0x0000ffff, 0xffff, A64_OPCODE_UDF, A64_ENCODING_UDF},
        {0xd4000003, 0x0000, A64_OPCODE_SMC, A64_ENCODING_SMC},
        {0xd4024683, 0x1234, A64_OPCODE_SMC, A64_ENCODING_SMC},
        {0xd41fffe3, 0xffff, A64_OPCODE_SMC, A64_ENCODING_SMC},
    };
    a64_insn_t insn;
    a64_flow_t flow;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        assert(a64_decode(cases[i].word, UINT64_MAX - 3, &insn, NULL) == SUCCESS);
        assert(insn.opcode == cases[i].opcode && insn.encoding == cases[i].encoding);
        assert(insn.operand_count == 1 && insn.operands[0].kind == A64_OPERAND_IMMEDIATE);
        assert(insn.operands[0].value.imm == cases[i].immediate);
        assert(a64_classify_flow(&insn, &flow, NULL) == SUCCESS);
        assert(flow.kind == A64_FLOW_EXCEPTION);
        insn.operand_count = 0;
        expect_failure(&insn, ERR_BAD_INPUT);
    }

    static const uint32_t neighbors[] = {0x00010000, 0x80000000, 0xd4000001, 0xd4000002};
    for (size_t i = 0; i < sizeof(neighbors) / sizeof(neighbors[0]); i++) {
        err_t err = {0};
        assert(a64_decode(neighbors[i], 0x1000, &insn, &err) == FAILURE);
        assert(err.code == ERR_UNSUPP);
    }
}

/** Check fallthrough even for data addresses, memory access, and flag reads. */
static void test_fallthrough(void) {
    static const uint32_t words[] = {
        0xd503201f, /* nop */
        0x91000400, /* add x0, x0, #1 */
        0xf9400020, /* ldr x0, [x1] */
        0x10000000, /* adr x0, . */
        0x9a820020, /* csel x0, x1, x2, eq */
    };

    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        a64_flow_t flow = classify(words[i], 0);
        assert(flow.kind == A64_FLOW_FALLTHROUGH && flow.fallthrough == 4);
    }
}

/** Check the last aligned addresses and the decoder's resolved direct targets. */
static void test_address_boundaries(void) {
    const uint64_t last_word = UINT64_MAX - 3;
    a64_flow_t flow = classify(0xd503201f, last_word - 4);
    assert(flow.kind == A64_FLOW_FALLTHROUGH && flow.fallthrough == last_word);
    flow = classify(0x94000000, last_word - 4);
    assert(flow.target.address == last_word - 4 && flow.link.return_address == last_word);
    flow = classify(0x14000001, last_word); /* b .+4 wraps to address zero. */
    assert(flow.kind == A64_FLOW_DIRECT_BRANCH && flow.target.address == 0);
    flow = classify(0x17ffffff, 0); /* b .-4 wraps in the opposite direction. */
    assert(flow.kind == A64_FLOW_DIRECT_BRANCH && flow.target.address == last_word);
    flow = classify(0x5400000f, last_word); /* b.nv . has no sequential edge. */
    assert(flow.kind == A64_FLOW_DIRECT_BRANCH && flow.target.address == last_word);
    assert(classify(0xd65f03c0, last_word).kind == A64_FLOW_RETURN);
    assert(classify(0xd69f03e0, last_word).kind == A64_FLOW_EXCEPTION_RETURN);

    static const uint32_t needs_next[] = {0xd503201f, 0x54000000, 0x94000000, 0xd63f03c0};
    for (size_t i = 0; i < sizeof(needs_next) / sizeof(needs_next[0]); i++) {
        a64_insn_t insn;
        assert(a64_decode(needs_next[i], last_word, &insn, NULL) == SUCCESS);
        expect_failure(&insn, ERR_BAD_INPUT);
    }
}

/** Reject invalid records and control transfers without a supported classification. */
static void test_invalid_input(void) {
    a64_insn_t insn = {0};
    err_t err = {0};

    expect_failure(NULL, ERR_BAD_INPUT);
    assert(a64_decode(0xd4000001, 0x1000, &insn, &err) == FAILURE); /* svc #0 */
    assert(err.code == ERR_UNSUPP);
    expect_failure(&insn, ERR_BAD_INPUT);

    assert(a64_decode(0xd503201f, 0x1001, &insn, NULL) == SUCCESS);
    expect_failure(&insn, ERR_BAD_INPUT);
    insn.address = 0x1000;
    assert(a64_classify_flow(&insn, NULL, &err) == FAILURE && err.code == ERR_BAD_INPUT);

    /* A future decoded transfer needs explicit handling before it may be followed. */
    insn.attributes = A64_ATTR_BRANCH;
    expect_failure(&insn, ERR_UNSUPP);

    assert(a64_decode(0x54000080, 0x1000, &insn, NULL) == SUCCESS);
    insn.operands[1].kind = A64_OPERAND_IMMEDIATE;
    expect_failure(&insn, ERR_BAD_INPUT);

    assert(a64_decode(0x34000083, 0x1000, &insn, NULL) == SUCCESS);
    insn.operand_count = 1;
    expect_failure(&insn, ERR_BAD_INPUT);
    insn.operand_count = A64_MAX_OPERANDS + 1;
    expect_failure(&insn, ERR_BAD_INPUT);

    assert(a64_decode(0xd65f03c0, 0x1000, &insn, NULL) == SUCCESS);
    insn.operands[0].value.reg.width = 32;
    expect_failure(&insn, ERR_BAD_INPUT);
}

/** @return Zero after the classifier's control-flow and failure contracts pass. */
int main(void) {
    test_direct_flow();
    test_register_flow();
    test_exception_return();
    test_exception_instructions();
    test_fallthrough();
    test_address_boundaries();
    test_invalid_input();
    puts("A64 control-flow classification: PASSED");
    return 0;
}

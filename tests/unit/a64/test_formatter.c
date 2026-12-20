#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/a64.h"

static void assert_format(uint32_t word, const char *expected) {
    char actual[128];
    a64_insn_t insn;
    err_t err;
    FILE *out;

    err_clear(&err);
    assert(a64_decode(word, UINT64_C(0x4000), &insn, &err) == SUCCESS);

    out = tmpfile();
    assert(out != NULL);
    assert(a64_fprint_insn(out, &insn, &err) == SUCCESS);

    /* Repositioning an update stream makes the preceding writes readable. */
    rewind(out);
    assert(fgets(actual, sizeof(actual), out) != NULL);
    assert(strcmp(actual, expected) == 0);
    assert(fclose(out) == 0);
}

static void test_current_instruction_forms(void) {
    assert_format(UINT32_C(0x9100a820), "add x0, x1, #0x2a\n");
    assert_format(UINT32_C(0x71400483), "subs w3, w4, #0x1000\n");
    assert_format(UINT32_C(0xd10083ff), "sub sp, sp, #0x20\n");
    assert_format(UINT32_C(0xb10007ff), "adds xzr, sp, #0x1\n");
}

static void test_branch_forms(void) {
    assert_format(UINT32_C(0x14000007), "b 0x401c\n");
    assert_format(UINT32_C(0x97ffffff), "bl 0x3ffc\n");
    assert_format(UINT32_C(0x540000a0), "b.eq 0x4014\n");
    assert_format(UINT32_C(0xd69f03e0), "eret\n");
}

static void test_load_store_forms(void) {
    assert_format(UINT32_C(0xf9400c20), "ldr x0, [x1, #0x18]\n");
    assert_format(UINT32_C(0xb9000fe2), "str w2, [sp, #0xc]\n");
    assert_format(UINT32_C(0xf940001f), "ldr xzr, [x0]\n");
    assert_format(UINT32_C(0xf8408c20), "ldr x0, [x1, #0x8]!\n");
    assert_format(UINT32_C(0xf85f0483), "ldr x3, [x4], #-0x10\n");
    assert_format(UINT32_C(0xf86768c5), "ldr x5, [x6, x7]\n");
    assert_format(UINT32_C(0xf86a7928),
                  "ldr x8, [x9, x10, lsl #3]\n");
}

static void test_bad_arguments(void) {
    a64_insn_t insn = {0};
    err_t err;
    FILE *out;

    err_clear(&err);
    assert(a64_fprint_insn(NULL, &insn, &err) == FAILURE);
    assert(err.code == ERR_BAD_INPUT);

    out = tmpfile();
    assert(out != NULL);

    err_clear(&err);
    assert(a64_fprint_insn(out, NULL, &err) == FAILURE);
    assert(err.code == ERR_BAD_INPUT);

    insn.opcode = A64_OPCODE_INVALID;
    err_clear(&err);
    assert(a64_fprint_insn(out, &insn, &err) == FAILURE);
    assert(err.code == ERR_BAD_INPUT);

    insn.opcode = A64_OPCODE_ERET;
    insn.operand_count = 1;
    err_clear(&err);
    assert(a64_fprint_insn(out, &insn, &err) == FAILURE);
    assert(err.code == ERR_BAD_INPUT);
    assert(fclose(out) == 0);
}

int main(void) {
    test_current_instruction_forms();
    test_branch_forms();
    test_load_store_forms();
    test_bad_arguments();

    printf("A64 formatter tests: PASSED\n");
    return 0;
}

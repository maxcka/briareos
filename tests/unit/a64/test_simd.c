/* SIMD view invariants, independent of generated descriptors and instruction IDs. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/internal/a64.h"

_Static_assert(A64_OPERAND_EXTENDED_REGISTER == 10, "preserve existing operand IDs");
_Static_assert(A64_OPERAND_SIMD_REGISTER == 11, "append SIMD operand ID");

/**
 * Sweep all register numbers/locations and scalar/vector view arrangements.
 *
 * V31 is ordinary in every view. View width and element count are explicit;
 * no GPR sf bit or SP/ZR rule participates in extraction.
 */
static void test_views(void) {
    for (unsigned int view = 0; view < 2; view++) {
        for (unsigned int width = 8; width <= 128; width *= 2) {
            for (unsigned int element = 8; element <= 128; element *= 2) {
                if (!a64_simd_shape_valid(view, width, element))
                    continue;
                for (unsigned int lsb = 0; lsb <= 27; lsb++) {
                    const a64_simd_register_desc_t desc = {lsb, 5, view, width, element};
                    for (unsigned int number = 0; number < 32; number++) {
                        a64_simd_reg_t result;
                        err_t error;
                        err_clear(&error);
                        assert(a64_decode_simd_register(&desc, number << lsb, &result, &error) == SUCCESS);
                        assert(error.code == ERR_SUCCESS);
                        assert(result.number == number && result.width == width);
                        assert(result.view == view && result.element_width == element);
                        assert(result.lane_count == width / element);
                    }
                    a64_simd_reg_t result;
                    assert(a64_decode_simd_register(&desc, UINT32_MAX, &result, NULL) == SUCCESS);
                    assert(result.number == 31);
                }
            }
        }
    }
}

/**
 * Reject malformed recipes and retain every byte of output on failure.
 */
static void test_errors(void) {
    const a64_simd_register_desc_t valid = {0, 5, A64_SIMD_VECTOR, 128, 32};
    for (unsigned int invalid = 0; invalid < 9; invalid++) {
        a64_simd_register_desc_t desc = valid;
        switch (invalid) {
            case 0: desc.width = 4; break;
            case 1: desc.lsb = 28; break;
            case 2: desc.view = 2; break;
            case 3: desc.register_width = 32; break;
            case 4: desc.element_width = 0; break;
            case 5: desc.element_width = 24; break;
            case 6: desc.element_width = 128; break;
            case 7: desc.register_width = 64; desc.element_width = 64; break;
            case 8: desc.view = A64_SIMD_SCALAR; break; // Unequal scalar widths.
        }
        a64_simd_reg_t result, snapshot;
        memset(&result, 0xa5, sizeof(result));
        memcpy(&snapshot, &result, sizeof(snapshot));
        err_t error;
        err_clear(&error);
        assert(a64_decode_simd_register(&desc, 0, &result, &error) == FAILURE);
        assert(error.code == ERR_INTERNAL);
        assert(memcmp(&result, &snapshot, sizeof(result)) == 0);
        assert(a64_decode_simd_register(&desc, 0, &result, NULL) == FAILURE);
        assert(memcmp(&result, &snapshot, sizeof(result)) == 0);
        uint32_t used = 123;
        assert(a64_validate_simd_register_desc(&desc, &used, NULL) == FAILURE && used == 123);
    }
    assert(a64_decode_simd_register(&valid, 0, NULL, NULL) == FAILURE);
    assert(a64_validate_simd_register_desc(NULL, NULL, NULL) == FAILURE);
}

/**
 * Check exact caller-built scalar and arranged-vector text and invalid fields.
 */
static void test_format(void) {
    const struct {unsigned int width, element; a64_simd_view_t view; const char *text;} cases[] = {
        {8, 8, A64_SIMD_SCALAR, "ldr b31, [sp]\n"},
        {16, 16, A64_SIMD_SCALAR, "ldr h31, [sp]\n"},
        {32, 32, A64_SIMD_SCALAR, "ldr s31, [sp]\n"},
        {64, 64, A64_SIMD_SCALAR, "ldr d31, [sp]\n"},
        {128, 128, A64_SIMD_SCALAR, "ldr q31, [sp]\n"},
        {64, 8, A64_SIMD_VECTOR, "ldr v31.8b, [sp]\n"},
        {64, 16, A64_SIMD_VECTOR, "ldr v31.4h, [sp]\n"},
        {64, 32, A64_SIMD_VECTOR, "ldr v31.2s, [sp]\n"},
        {128, 8, A64_SIMD_VECTOR, "ldr v31.16b, [sp]\n"},
        {128, 16, A64_SIMD_VECTOR, "ldr v31.8h, [sp]\n"},
        {128, 32, A64_SIMD_VECTOR, "ldr v31.4s, [sp]\n"},
        {128, 64, A64_SIMD_VECTOR, "ldr v31.2d, [sp]\n"}
    };
    /* The formatter renders typed operands, independently of instruction arity
     * or encoding validation. Arranged transfer text is a synthetic view test. */
    for (size_t index = 0; index < sizeof(cases) / sizeof(cases[0]); index++) {
        a64_insn_t instruction = {
            .opcode = A64_OPCODE_LDR, .operand_count = 2,
            .operands = {
                {.kind = A64_OPERAND_SIMD_REGISTER, .value.simd_reg = {
                    31, cases[index].width, cases[index].element,
                    cases[index].width / cases[index].element, cases[index].view}},
                {.kind = A64_OPERAND_MEMORY, .value.memory = {
                    .base = {31, 64, A64_REG_SP}, .base_access = A64_ACCESS_READ,
                    .mode = A64_MEMORY_OFFSET, .offset.kind = A64_MEMORY_OFFSET_IMMEDIATE}}
            }
        };
        FILE *out = tmpfile();
        char text[96];
        assert(out != NULL);
        assert(a64_fprint_insn(out, &instruction, NULL) == SUCCESS);
        rewind(out);
        assert(fgets(text, sizeof(text), out) != NULL);
        assert(strcmp(text, cases[index].text) == 0);
        instruction.operands[0].value.simd_reg.number = 32;
        assert(a64_fprint_insn(out, &instruction, NULL) == FAILURE);
        instruction.operands[0].value.simd_reg.number = 31;
        instruction.operands[0].value.simd_reg.lane_count++;
        assert(a64_fprint_insn(out, &instruction, NULL) == FAILURE);
        instruction.operands[0].value.simd_reg.element_width = 0;
        assert(a64_fprint_insn(out, &instruction, NULL) == FAILURE);
        instruction.operands[0].value.simd_reg.view = (a64_simd_view_t)-1;
        assert(a64_fprint_insn(out, &instruction, NULL) == FAILURE);
        assert(fclose(out) == 0);
    }
}

/**
 * Validate a Q-pair-shaped table and reject overlapping fields/invalid widths.
 *
 * The synthetic descriptor exercises metadata rather than production dispatch.
 * Memory describes 256 total bits, while each SIMD register remains 128 bits.
 */
static void test_table_metadata(void) {
    a64_operand_desc_t operands[] = {
        {.kind = A64_OPERAND_SIMD_REGISTER, .access = A64_ACCESS_WRITE,
         .data.simd_reg = {0, 5, A64_SIMD_SCALAR, 128, 128}},
        {.kind = A64_OPERAND_MEMORY, .access = A64_ACCESS_READ,
         .data.memory = {
             .base = {5, 5, A64_WIDTH_64, A64_REG31_SP},
             .base_access = A64_ACCESS_READ, .access_width = 256, .mode = A64_MEMORY_OFFSET,
             .offset = {.kind = A64_MEMORY_OFFSET_DESC_IMMEDIATE,
                        .data.immediate = {.lsb = 15, .width = 7, .sign_extend = true, .left_shift = 4}}}}
    };
    const a64_decode_desc_t descriptor = {
        .mask = 0xffc00000, .value = 0xad400000,
        .opcode = A64_OPCODE_LDP, .encoding = A64_ENCODING_LDP_IMMEDIATE_SIGNED_OFFSET_64,
        .operand_descs = operands, .operand_count = 2, .attributes = A64_ATTR_LOAD
    };
    const a64_decode_node_t node = {
        .mask = 0x3e000000, .value = 0x2c000000, .kind = A64_DECODE_NODE_LEAF,
        .data.leaf = {.descriptors = &descriptor, .descriptor_count = 1}
    };
    assert(a64_validate_decode_nodes(&node, 1, NULL) == SUCCESS);
    operands[1].data.memory.access_width = 255;
    assert(a64_validate_decode_nodes(&node, 1, NULL) == FAILURE);
    operands[1].data.memory.access_width = 256;
    operands[0].data.simd_reg.lsb = 5; // Overlaps the GPR base extraction.
    assert(a64_validate_decode_nodes(&node, 1, NULL) == FAILURE);
    operands[0].data.simd_reg.lsb = 24; // Extracts effective fixed bits.
    assert(a64_validate_decode_nodes(&node, 1, NULL) == FAILURE);
}

/**
 * Run the independent SIMD contract checks.
 *
 * @return Zero after independent view, extraction, formatting and rollback checks.
 */
int main(void) {
    test_table_metadata();
    test_views();
    test_errors();
    test_format();
    puts("A64 SIMD operand tests: PASSED");
    return 0;
}

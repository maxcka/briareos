#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "a64/internal/a64.h"

static void test_production_tables(void) {
    err_t err;

    err_clear(&err);
    assert(a64_validate_decode_tables(&err) == SUCCESS);
    assert(err.code == ERR_SUCCESS);
}

static void test_value_outside_mask(void) {
    const a64_decode_node_t nodes[] = {
        {
            .mask = UINT32_C(0x0000000f),
            .value = UINT32_C(0x00000010),
            .kind = A64_DECODE_NODE_LEAF
        }
    };
    err_t err;

    err_clear(&err);
    assert(a64_validate_decode_nodes(nodes, 1, &err) == FAILURE);
    assert(err.code == ERR_INTERNAL);
    assert(strstr(err.msg, "outside mask") != NULL);
}

static void test_overlapping_sibling_nodes(void) {
    const a64_decode_desc_t descriptor = {
        .mask = UINT32_C(0xff000000),
        .value = UINT32_C(0x11000000),
        .opcode = A64_OPCODE_ADD,
        .encoding = A64_ENCODING_ADD_IMMEDIATE
    };
    const a64_decode_node_t nodes[] = {
        {
            .mask = UINT32_C(0xf0000000),
            .value = UINT32_C(0x10000000),
            .kind = A64_DECODE_NODE_LEAF,
            .data.leaf = {
                .descriptors = &descriptor,
                .descriptor_count = 1
            }
        },
        {
            .mask = UINT32_C(0xf0000000),
            .value = UINT32_C(0x10000000),
            .kind = A64_DECODE_NODE_LEAF,
            .data.leaf = {
                .descriptors = &descriptor,
                .descriptor_count = 1
            }
        }
    };
    err_t err;

    err_clear(&err);
    assert(a64_validate_decode_nodes(nodes, 2, &err) == FAILURE);
    assert(err.code == ERR_INTERNAL);
    assert(strstr(err.msg, "overlap") != NULL);
}

static void test_unreachable_child(void) {
    const a64_decode_node_t child = {
        .mask = UINT32_C(0xf0000000),
        .value = UINT32_C(0x20000000),
        .kind = A64_DECODE_NODE_LEAF
    };
    const a64_decode_node_t root = {
        .mask = UINT32_C(0xf0000000),
        .value = UINT32_C(0x10000000),
        .kind = A64_DECODE_NODE_BRANCH,
        .data.branch = {
            .children = &child,
            .child_count = 1
        }
    };
    err_t err;

    err_clear(&err);
    assert(a64_validate_decode_nodes(&root, 1, &err) == FAILURE);
    assert(err.code == ERR_INTERNAL);
    assert(strstr(err.msg, "conflicts with its ancestors") != NULL);
}

static void test_overlapping_operand_fields(void) {
    const a64_operand_desc_t operands[] = {
        {
            .kind = A64_OPERAND_REGISTER,
            .access = A64_ACCESS_WRITE,
            .data.reg = {
                .lsb = 0,
                .width = 5,
                .width_rule = A64_WIDTH_64,
                .reg31_rule = A64_REG31_ZERO
            }
        },
        {
            .kind = A64_OPERAND_REGISTER,
            .access = A64_ACCESS_READ,
            .data.reg = {
                .lsb = 0,
                .width = 5,
                .width_rule = A64_WIDTH_64,
                .reg31_rule = A64_REG31_ZERO
            }
        }
    };
    const a64_decode_desc_t descriptor = {
        .mask = UINT32_C(0xff000000),
        .value = UINT32_C(0x11000000),
        .opcode = A64_OPCODE_ADD,
        .encoding = A64_ENCODING_ADD_IMMEDIATE,
        .operand_descs = operands,
        .operand_count = 2
    };
    const a64_decode_node_t node = {
        .mask = UINT32_C(0xff000000),
        .value = UINT32_C(0x11000000),
        .kind = A64_DECODE_NODE_LEAF,
        .data.leaf = {
            .descriptors = &descriptor,
            .descriptor_count = 1
        }
    };
    err_t err;

    err_clear(&err);
    assert(a64_validate_decode_nodes(&node, 1, &err) == FAILURE);
    assert(err.code == ERR_INTERNAL);
    assert(strstr(err.msg, "overlapping operand fields") != NULL);
}

/** Exercise structural errors in the new composite operand independently. */
static void test_shifted_register_metadata(void) {
    const a64_operand_desc_t valid = {
        .kind = A64_OPERAND_SHIFTED_REGISTER,
        .access = A64_ACCESS_READ,
        .data.shifted_reg = {
            .reg = {16, 5, A64_WIDTH_FROM_SF, A64_REG31_ZERO},
            .shift_lsb = 22, .shift_width = 2,
            .amount_lsb = 10, .amount_width = 6,
            .allowed_shifts = 7
        }
    };
    a64_operand_desc_t operand = valid;
    const a64_decode_desc_t descriptor = {
        .mask = UINT32_C(0x7f200000), .value = UINT32_C(0x0b000000),
        .opcode = A64_OPCODE_ADD, .encoding = A64_ENCODING_ADD_SHIFTED_REGISTER,
        .operand_descs = &operand, .operand_count = 1
    };
    const a64_decode_node_t node = {
        .mask = UINT32_C(0x1f200000), .value = UINT32_C(0x0b000000),
        .kind = A64_DECODE_NODE_LEAF,
        .data.leaf = {.descriptors = &descriptor, .descriptor_count = 1}
    };
    err_t err;
    err_clear(&err);
    assert(a64_validate_decode_nodes(&node, 1, &err) == SUCCESS);

    for (unsigned int invalid = 0; invalid < 11; invalid++) {
        operand = valid;
        a64_shifted_register_desc_t *shifted = &operand.data.shifted_reg;
        switch (invalid) {
            case 0: operand.access = A64_ACCESS_WRITE; break;
            case 1: shifted->shift_width = 1; break;
            case 2: shifted->amount_width = 5; break;
            case 3: shifted->allowed_shifts = 0; break;
            case 4: shifted->allowed_shifts = 0x10; break;
            case 5: shifted->shift_lsb = 31; break;
            case 6: shifted->shift_lsb = 16; break;
            case 7: shifted->amount_lsb = 16; break;
            case 8: shifted->amount_lsb = 21; break;
            case 9: shifted->reg.width = 4; break;
            case 10: shifted->amount_lsb = 24; break; // Extracts fixed opcode bits.
        }
        err_clear(&err);
        assert(a64_validate_decode_nodes(&node, 1, &err) == FAILURE);
        assert(err.code == ERR_INTERNAL);
    }
}

/**
 * Validate zero-scaled register offsets without weakening selector constraints.
 *
 * C metadata has no schema version. Its expanded amount range is 0..4, while
 * JSON v1–v6 enforce their original 1..4 range before generating C.
 */
static void test_zero_scaled_memory_metadata(void) {
    const a64_operand_desc_t valid = {
        .kind = A64_OPERAND_MEMORY, .access = A64_ACCESS_READ,
        .data.memory = {
            .base = {5, 5, A64_WIDTH_64, A64_REG31_SP},
            .base_access = A64_ACCESS_READ, .mode = A64_MEMORY_OFFSET,
            .access_width = 8,
            .offset = {
                .kind = A64_MEMORY_OFFSET_DESC_REGISTER,
                .data.reg = {
                    .reg = {16, 5, A64_WIDTH_32, A64_REG31_ZERO},
                    .extend = A64_EXTEND_UXTW,
                    .shift_mask = UINT32_C(0x00001000), .scaled_shift = 0
                }
            }
        }
    };
    a64_operand_desc_t operand = valid;
    const a64_decode_desc_t descriptor = {
        .mask = UINT32_C(0xffe0ec00), .value = UINT32_C(0x38604800),
        .opcode = A64_OPCODE_LDRB, .encoding = A64_ENCODING_LDRB_REGISTER_OFFSET_UXTW,
        .attributes = A64_ATTR_LOAD, .operand_descs = &operand, .operand_count = 1
    };
    const a64_decode_node_t node = {
        .mask = UINT32_C(0x3f200c00), .value = UINT32_C(0x38200800),
        .kind = A64_DECODE_NODE_LEAF,
        .data.leaf = {.descriptors = &descriptor, .descriptor_count = 1}
    };
    err_t error;
    for (unsigned int amount = 0; amount <= 4; amount++) {
        operand.data.memory.offset.data.reg.scaled_shift = amount;
        err_clear(&error);
        assert(a64_validate_decode_nodes(&node, 1, &error) == SUCCESS);
        assert(error.code == ERR_SUCCESS);
    }
    for (unsigned int invalid = 0; invalid < 8; invalid++) {
        operand = valid;
        a64_memory_register_offset_desc_t *offset = &operand.data.memory.offset.data.reg;
        switch (invalid) {
            case 0: offset->scaled_shift = 5; break;
            case 1: offset->shift_mask = 0; break;
            case 2: offset->shift_mask = 0x3000; break;
            case 3: offset->shift_mask = 1U << 16; break; // Index overlap.
            case 4: offset->shift_mask = 1U << 5; break; // Base overlap.
            case 5: offset->shift_mask = 1U << 24; break; // Fixed opcode bit.
            case 6: offset->extend = A64_EXTEND_NONE; break;
            case 7: operand.data.memory.mode = A64_MEMORY_POST_INDEX;
                    operand.data.memory.base_access = A64_ACCESS_READ_WRITE; break;
        }
        err_clear(&error);
        assert(a64_validate_decode_nodes(&node, 1, &error) == FAILURE);
        assert(error.code == ERR_INTERNAL);
        assert(a64_validate_decode_nodes(&node, 1, NULL) == FAILURE);
    }
}

int main(void) {
    test_zero_scaled_memory_metadata();
    test_production_tables();
    test_value_outside_mask();
    test_overlapping_sibling_nodes();
    test_unreachable_child();
    test_overlapping_operand_fields();
    test_shifted_register_metadata();

    printf("A64 table validation tests: PASSED\n");
    return 0;
}

/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Implements generic AArch64 dispatch and operand extraction, translating one
 * instruction word and address into a transactional typed instruction result.
 */

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "a64/a64.h"
#include "a64/internal/generated/a64_tables.h"

/* Common architectural fields used by the generic operand extractor. */
#define A64_SF_BIT              (UINT32_C(1) << 31)
#define A64_ENCODED_REGISTER_31 31

/**
 * Test the mask/value rule shared by dispatch nodes and leaf descriptors.
 */
static bool matches(uint32_t word, uint32_t mask, uint32_t value) {
    return (word & mask) == value;
}

/**
 * Extract one contiguous field after validating that it fits in the word.
 * Invalid field metadata is an internal table error, not bad instruction data.
 */
static int extract_field(uint32_t word, uint8_t lsb, uint8_t width,
                         uint32_t *value, err_t *err) {
    uint32_t mask;

    if (value == NULL || width == 0 || width > 32 || lsb >= 32 ||
        (unsigned int)lsb + width > 32) {
        err_set(err, ERR_INTERNAL,
                "invalid A64 field at bit %u with width %u", lsb, width);
        return FAILURE;
    }

    /* Shifting a 32-bit one by 32 is undefined, so handle that width directly. */
    mask = width == 32 ? UINT32_MAX : (UINT32_C(1) << width) - 1;
    *value = (word >> lsb) & mask;
    return SUCCESS;
}

/**
 * Decode one register field from an AArch64 instruction word.
 *
 * The descriptor locates the encoded register number, selects its 32- or
 * 64-bit width, and determines whether number 31 denotes SP or the zero
 * register. The result describes the register, not its runtime value.
 *
 * @param desc Register descriptor containing field location and interpretation
 *             rules from the decode table.
 * @param word Instruction word containing the encoded register field.
 * @param reg Caller-owned output receiving the register number, width in bits,
 *            and kind. May be partially written on failure.
 * @param err Error object populated on failure.
 * @return SUCCESS on completion, or FAILURE with ERR_INTERNAL for an invalid
 *         field location or unsupported register-width rule.
 */
static int decode_register(const a64_register_desc_t *desc, uint32_t word,
                           a64_reg_t *reg, err_t *err) {
    uint32_t raw_value;

    if (extract_field(word, desc->lsb, desc->width, &raw_value, err) !=
        SUCCESS) {
        return FAILURE;
    }

    reg->number = (uint8_t)raw_value;
    reg->kind = A64_REG_GENERAL;

    switch (desc->width_rule) {
        case A64_WIDTH_32:
            reg->width = 32;
            break;
        case A64_WIDTH_64:
            reg->width = 64;
            break;
        case A64_WIDTH_FROM_SF:
            reg->width = (word & A64_SF_BIT) != 0 ? 64 : 32;
            break;
        default:
            err_set(err, ERR_INTERNAL,
                    "unsupported A64 register-width rule %d",
                    desc->width_rule);
            return FAILURE;
    }

    /* The encoding family determines whether register field 31 is SP or ZR. */
    if (raw_value == A64_ENCODED_REGISTER_31) {
        if (desc->reg31_rule == A64_REG31_SP) {
            reg->kind = A64_REG_SP;
        } else if (desc->reg31_rule == A64_REG31_ZERO) {
            reg->kind = A64_REG_ZERO;
        }
    }

    return SUCCESS;
}

/**
 * Decode an integer field and apply declarative sign and scaling rules.
 * This common path handles ordinary immediates, branch displacements, and
 * memory offsets.
 */
static int decode_integer(const a64_immediate_desc_t *desc, uint32_t word,
                          int64_t *value, err_t *err) {
    uint32_t raw_value;
    uint8_t shift;
    int64_t factor;

    if (extract_field(word, desc->lsb, desc->width, &raw_value, err) !=
        SUCCESS) {
        return FAILURE;
    }

    *value = raw_value;
    if (desc->sign_extend &&
        (raw_value & (UINT32_C(1) << (desc->width - 1))) != 0) {
        *value -= INT64_C(1) << desc->width;
    }

    shift = desc->left_shift;
    if (desc->conditional_shift_mask != 0 &&
        (word & desc->conditional_shift_mask) != 0) {
        shift += desc->conditional_left_shift;
    }

    if (shift >= 63) {
        err_set(err, ERR_INTERNAL, "invalid A64 immediate shift %u", shift);
        return FAILURE;
    }

    /* Multiplication is defined for negative signed values; left shift is not. */
    factor = INT64_C(1) << shift;
    if ((*value > 0 && *value > INT64_MAX / factor) ||
        (*value < 0 && *value < INT64_MIN / factor)) {
        err_set(err, ERR_INTERNAL, "A64 immediate transformation overflow");
        return FAILURE;
    }
    *value *= factor;

    return SUCCESS;
}

/**
 * Decode a shifted source register, retaining the operation without executing it.
 *
 * @param desc Recipe locating the register, shift selector, and bit count.
 * @param word Encoded instruction word.
 * @param shifted Caller-owned output; may be partially written on failure.
 * @param err Error object populated on failure; may be NULL.
 * @return SUCCESS, or FAILURE with ERR_INTERNAL for malformed metadata or
 *         ERR_A64_UNALLOCATED for a reserved selector/amount combination.
 */
static int decode_shifted_register(const a64_shifted_register_desc_t *desc,
                                   uint32_t word,
                                   a64_shifted_register_t *shifted, err_t *err) {
    uint32_t shift;
    uint32_t amount;

    if (desc->shift_width != 2 || desc->amount_width != 6 ||
        desc->allowed_shifts == 0 || (desc->allowed_shifts & ~0x0fU) != 0) {
        err_set(err, ERR_INTERNAL, "invalid A64 shifted-register recipe");
        return FAILURE;
    }
    if (decode_register(&desc->reg, word, &shifted->reg, err) != SUCCESS ||
        extract_field(word, desc->shift_lsb, desc->shift_width,
                      &shift, err) != SUCCESS ||
        extract_field(word, desc->amount_lsb, desc->amount_width,
                      &amount, err) != SUCCESS) {
        return FAILURE;
    }

    /* ADD/SUB excludes ROR; logical recipes allow all four selectors. Every
     * W-register form reserves amounts 32..63, independent of operation. */
    if ((desc->allowed_shifts & (1U << shift)) == 0 || amount >= shifted->reg.width) {
        err_set(err, ERR_A64_UNALLOCATED,
                "reserved A64 shift %u amount %u for a %u-bit register",
                shift, amount, shifted->reg.width);
        return FAILURE;
    }
    shifted->shift = (a64_shift_t)shift;
    shifted->amount = (uint8_t)amount;
    return SUCCESS;
}

/**
 * Extract a register, fixed extension, and following left-shift bit count.
 *
 * @param desc Read-only source register/extension/amount recipe.
 * @param word Raw instruction containing the register, amount, and optional sf.
 * @param decoded Caller-owned operand output, written only on success.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE with ERR_INTERNAL for metadata errors or
 *         ERR_A64_UNALLOCATED for shift amounts 5..7.
 */
static int decode_extended_register(const a64_extended_register_desc_t *desc,
                                    uint32_t word, a64_extended_register_t *decoded,
                                    err_t *err) {
    uint32_t used, amount;
    a64_extended_register_t result;

    if (a64_validate_extended_register_desc(desc, &used, err) != SUCCESS ||
        extract_field(word, desc->amount_lsb, desc->amount_width, &amount, err) != SUCCESS)
        return FAILURE;
    if (amount > 4) {
        err_set(err, ERR_A64_UNALLOCATED, "extended-register shift %u exceeds four bits", amount);
        return FAILURE;
    }
    if (decode_register(&desc->reg, word, &result.reg, err) != SUCCESS)
        return FAILURE;
    result.extend = desc->extend;
    result.amount = (uint8_t)amount;
    *decoded = result;
    return SUCCESS;
}

/**
 * Decode the tagged address-offset recipe nested inside a memory operand.
 * Immediate offsets reuse integer transformations; register offsets retain
 * the index register, architectural extend operation, and selected shift.
 */
static int decode_memory_offset(
    const a64_memory_offset_desc_t *desc,
    uint32_t word,
    a64_memory_offset_t *offset,
    err_t *err) {
    switch (desc->kind) {
        case A64_MEMORY_OFFSET_DESC_NONE:
            offset->kind = A64_MEMORY_OFFSET_NONE;
            return SUCCESS;

        case A64_MEMORY_OFFSET_DESC_IMMEDIATE:
            offset->kind = A64_MEMORY_OFFSET_IMMEDIATE;
            return decode_integer(&desc->data.immediate, word,
                                  &offset->value.immediate, err);

        case A64_MEMORY_OFFSET_DESC_REGISTER:
            offset->kind = A64_MEMORY_OFFSET_REGISTER;
            if (decode_register(&desc->data.reg.reg, word,
                                &offset->value.reg.reg, err) != SUCCESS) {
                return FAILURE;
            }
            /* Byte transfers use scaled_shift=0 for either encoded S value. */
            offset->value.reg.extend = desc->data.reg.extend;
            offset->value.reg.shift =
                (word & desc->data.reg.shift_mask) != 0
                    ? desc->data.reg.scaled_shift
                    : 0;
            return SUCCESS;

        default:
            err_set(err, ERR_INTERNAL,
                    "unsupported A64 memory-offset recipe %d", desc->kind);
            return FAILURE;
    }
}

/**
 * Extract an unsigned literal and its separately encoded LSL bit count.
 *
 * @param desc Recipe locating the literal, shift selector, and selector scale.
 * @param word Raw instruction word.
 * @param decoded Caller-owned operand output; written only on success.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE with ERR_INTERNAL for invalid field/scale metadata.
 */
static int decode_shifted_immediate(const a64_shifted_immediate_desc_t *desc,
                                    uint32_t word,
                                    a64_shifted_immediate_t *decoded, err_t *err) {
    uint32_t immediate;
    uint32_t selector;

    if (desc->shift_width == 0 || desc->shift_width > 6 ||
        desc->shift_scale == 0 || desc->shift_scale > 63 ||
        ((UINT32_C(1) << desc->shift_width) - 1) * desc->shift_scale > 63) {
        err_set(err, ERR_INTERNAL, "invalid A64 shifted-immediate scale");
        return FAILURE;
    }
    if (extract_field(word, desc->immediate_lsb, desc->immediate_width,
                      &immediate, err) != SUCCESS ||
        extract_field(word, desc->shift_lsb, desc->shift_width,
                      &selector, err) != SUCCESS) {
        return FAILURE;
    }
    decoded->immediate = immediate;
    decoded->shift = (uint8_t)(selector * desc->shift_scale);
    return SUCCESS;
}

/**
 * Decode a signed split immediate into a constructed virtual address.
 *
 * Fields are concatenated least-significant part first. Sign extension precedes
 * multiplication by the byte scale, avoiding a left shift of a negative value.
 *
 * @param desc Address recipe selecting source fields, scale, and PC/page base.
 * @param word Raw 32-bit instruction.
 * @param address Instruction virtual address in bytes.
 * @param decoded Caller-owned output; written only on success.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE with ERR_INTERNAL for invalid metadata.
 */
static int decode_address(const a64_address_desc_t *desc, uint32_t word,
                          uint64_t address, a64_address_t *decoded, err_t *err) {
    uint64_t raw = 0;
    uint64_t base;
    unsigned int width = 0;
    int64_t displacement;

    if (desc->field_count == 0 || desc->field_count > A64_MAX_ADDRESS_FIELDS) {
        err_set(err, ERR_INTERNAL, "invalid A64 address field count");
        return FAILURE;
    }
    for (unsigned int i = 0; i < desc->field_count; i++) {
        uint32_t part;

        if (width + desc->fields[i].width > 32) {
            err_set(err, ERR_INTERNAL, "combined A64 address field exceeds 32 bits");
            return FAILURE;
        }
        if (extract_field(word, desc->fields[i].lsb, desc->fields[i].width,
                          &part, err) != SUCCESS) {
            return FAILURE;
        }
        raw |= (uint64_t)part << width;
        width += desc->fields[i].width;
    }
    if (width + desc->left_shift > 63) {
        err_set(err, ERR_INTERNAL, "A64 address displacement exceeds 63 bits");
        return FAILURE;
    }
    displacement = (int64_t)raw;
    if ((raw & (UINT64_C(1) << (width - 1))) != 0)
        displacement -= INT64_C(1) << width;
    displacement *= INT64_C(1) << desc->left_shift;

    if (desc->base == A64_ADDRESS_BASE_INSTRUCTION) {
        base = address;
    } else if (desc->base == A64_ADDRESS_BASE_PAGE) {
        base = address & ~UINT64_C(0xfff);
    } else {
        err_set(err, ERR_INTERNAL, "invalid A64 address base");
        return FAILURE;
    }
    decoded->displacement = displacement;
    decoded->address = base + (uint64_t)displacement;
    return SUCCESS;
}

/**
 * Expand a logical-immediate selector into an unsigned rotated/repeated mask.
 *
 * @param desc Read-only N/immr/imms positions and register-width rule.
 * @param word Raw instruction containing the selectors and optional sf bit.
 * @param decoded Caller-owned unsigned mask output, written only on success.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE with ERR_INTERNAL for metadata errors or
 *         ERR_A64_UNALLOCATED for reserved logical-immediate selectors.
 */
static int decode_bitmask_immediate(const a64_bitmask_immediate_desc_t *desc,
                                    uint32_t word, uint64_t *decoded, err_t *err) {
    uint32_t used, n, immr, imms;
    uint32_t size_selector;
    unsigned int width, length = 0, element_size, ones, rotation;
    uint64_t element, element_mask, result = 0;

    if (a64_validate_bitmask_immediate_desc(desc, &used, err) != SUCCESS ||
        extract_field(word, desc->n_lsb, 1, &n, err) != SUCCESS ||
        extract_field(word, desc->immr_lsb, 6, &immr, err) != SUCCESS ||
        extract_field(word, desc->imms_lsb, 6, &imms, err) != SUCCESS) {
        return FAILURE;
    }
    width = desc->width_rule == A64_WIDTH_32 ? 32 : 64;
    if (desc->width_rule == A64_WIDTH_FROM_SF)
        width = (word & A64_SF_BIT) != 0 ? 64 : 32;

    /* DecodeBitMasks finds the element size from N:NOT(imms). Its highest
     * set bit is log2(size); selector values 0/1 cannot describe size >= 2. */
    size_selector = (n << 6) | ((~imms) & 0x3fU);
    if ((width == 32 && n != 0) || size_selector < 2)
        goto unallocated;
    for (uint32_t remaining = size_selector; remaining > 1; remaining >>= 1)
        length++;
    element_size = 1U << length;
    ones = (imms & (element_size - 1)) + 1;
    rotation = immr & (element_size - 1);
    if (element_size > width || ones == element_size)
        goto unallocated;

    /* All-ones elements are reserved, so ones <= 63 even for a 64-bit
     * element. Handle size 64 and rotation zero explicitly to avoid C shifts
     * by the storage width. Every intermediate stays unsigned. */
    element = (UINT64_C(1) << ones) - 1;
    element_mask = element_size == 64 ? UINT64_MAX : (UINT64_C(1) << element_size) - 1;
    if (rotation != 0)
        element = ((element >> rotation) | (element << (element_size - rotation))) & element_mask;
    for (unsigned int position = 0; position < width; position += element_size)
        result |= element << position;
    *decoded = result;
    return SUCCESS;

unallocated:
    err_set(err, ERR_A64_UNALLOCATED, "reserved %u-bit logical immediate N=%u immr=%u imms=%u",
            width, n, immr, imms);
    return FAILURE;
}

/**
 * Extract a SIMD register with its view and derived element/lane counts.
 *
 * @param desc Read-only number-field and fixed-view recipe.
 * @param word Raw instruction word; extraction does not inspect runtime values.
 * @param reg Caller-owned output, preserved on failure.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE for invalid arguments/metadata.
 */
int a64_decode_simd_register(const a64_simd_register_desc_t *desc, uint32_t word,
                              a64_simd_reg_t *reg, err_t *err) {
    uint32_t used;
    if (reg == NULL) {
        err_set(err, ERR_BAD_INPUT, "missing SIMD register output");
        return FAILURE;
    }
    if (a64_validate_simd_register_desc(desc, &used, err) != SUCCESS)
        return FAILURE;
    a64_simd_reg_t result = {
        .number = (word & used) >> desc->lsb,
        .width = desc->register_width,
        .element_width = desc->element_width,
        .lane_count = desc->register_width / desc->element_width,
        .view = desc->view
    };
    *reg = result;
    return SUCCESS;
}

/**
 * Extract split imm8 and retain its modifier and expanded unsigned pattern.
 *
 * @param desc Read-only recipe; architectural selectors are fixed by dispatch.
 * @param word Raw 32-bit instruction, independent of runtime register values.
 * @param decoded Caller-owned output, preserved on failure.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE for malformed metadata or a missing output.
 */
static int decode_simd_immediate(const a64_simd_modified_immediate_desc_t *desc,
                                 uint32_t word, a64_simd_modified_immediate_t *decoded,
                                 err_t *err) {
    uint32_t used;
    if (decoded == NULL) {
        err_set(err, ERR_BAD_INPUT, "missing A64 SIMD immediate output");
        return FAILURE;
    }
    if (a64_validate_simd_immediate_desc(desc, &used, err) != SUCCESS)
        return FAILURE;
    a64_simd_modified_immediate_t result = {
        .literal = ((word >> desc->low_lsb) & 31) | (((word >> desc->high_lsb) & 7) << 5),
        .element_width = desc->element_width,
        .shift = desc->shift,
        .mode = desc->mode,
        .invert = desc->invert
    };
    if (a64_expand_simd_immediate(&result, &result.pattern, err) != SUCCESS)
        return FAILURE;
    *decoded = result;
    return SUCCESS;
}

/**
 * Decode the contiguous o0:op1:CRn:CRm:op2 system-register selector.
 *
 * @param desc Operand recipe locating the 15 selector bits in the word.
 * @param word Raw instruction word.
 * @param reg Caller-owned decoded selector, preserved on failure.
 * @param err Optional error output for invalid recipe metadata.
 * @return SUCCESS or FAILURE with ERR_INTERNAL.
 */
static int decode_system_register(const a64_operand_desc_t *desc, uint32_t word,
                                  a64_system_register_t *reg, err_t *err) {
    uint32_t selector;
    if (desc->data.system_reg.width != A64_SYSTEM_REGISTER_FIELD_WIDTH ||
        (desc->access != A64_ACCESS_READ && desc->access != A64_ACCESS_WRITE)) {
        err_set(err, ERR_INTERNAL, "invalid A64 system-register recipe");
        return FAILURE;
    }
    if (extract_field(word, desc->data.system_reg.lsb, desc->data.system_reg.width,
                      &selector, err) != SUCCESS)
        return FAILURE;

    /* The two-bit architectural op0 is the fixed bit 1 followed by o0. */
    *reg = (a64_system_register_t){
        .op0 = 2U | (selector >> 14),
        .op1 = (selector >> 11) & 7U,
        .crn = (selector >> 7) & 15U,
        .crm = (selector >> 3) & 15U,
        .op2 = selector & 7U
    };
    return SUCCESS;
}

/**
 * Interpret one tagged operand recipe into a public operand value.
 *
 * @param operand_desc Table recipe for extraction and interpretation.
 * @param word Encoded instruction word.
 * @param address Instruction virtual byte address for PC-relative operands.
 * @param decoded_operand Caller-owned output; may be partially written on failure.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE for invalid metadata or reserved instruction fields.
 */
static int decode_operand(
    const a64_operand_desc_t *operand_desc,
    uint32_t word,
    uint64_t address,
    a64_operand_t *decoded_operand,
    err_t *err) {
    int64_t displacement;
    uint32_t condition;
    uint32_t control_register;

    decoded_operand->kind = operand_desc->kind;
    decoded_operand->access = operand_desc->access;

    switch (operand_desc->kind) {
        case A64_OPERAND_CONTROL_REGISTER:
            if (operand_desc->data.control_reg.width != 4 || operand_desc->access != A64_ACCESS_READ) {
                err_set(err, ERR_INTERNAL, "invalid A64 control-register selector recipe");
                return FAILURE;
            }
            if (extract_field(word, operand_desc->data.control_reg.lsb,
                              operand_desc->data.control_reg.width, &control_register, err) != SUCCESS)
                return FAILURE;
            decoded_operand->value.control_reg = (uint8_t)control_register;
            return SUCCESS;

        case A64_OPERAND_SYSTEM_REGISTER:
            return decode_system_register(operand_desc, word, &decoded_operand->value.system_reg, err);

        case A64_OPERAND_PSTATE_FIELD: {
            a64_pstate_field_t field = operand_desc->data.pstate_field;
            a64_access_t access = a64_pstate_field_access(field);
            if (access == A64_ACCESS_NONE || operand_desc->access != access) {
                err_set(err, ERR_INTERNAL, "invalid A64 PSTATE field recipe");
                return FAILURE;
            }
            decoded_operand->value.pstate_field = field;
            return SUCCESS;
        }

        case A64_OPERAND_SIMD_MODIFIED_IMMEDIATE:
            return decode_simd_immediate(&operand_desc->data.simd_modified_imm, word,
                                          &decoded_operand->value.simd_modified_imm, err);

        case A64_OPERAND_SIMD_REGISTER:
            return a64_decode_simd_register(&operand_desc->data.simd_reg, word,
                                             &decoded_operand->value.simd_reg, err);

        case A64_OPERAND_REGISTER:
            return decode_register(&operand_desc->data.reg, word,
                                   &decoded_operand->value.reg, err);

        case A64_OPERAND_SHIFTED_REGISTER:
            return decode_shifted_register(&operand_desc->data.shifted_reg, word,
                                           &decoded_operand->value.shifted_reg, err);

        case A64_OPERAND_EXTENDED_REGISTER:
            return decode_extended_register(&operand_desc->data.extended_reg, word,
                                            &decoded_operand->value.extended_reg, err);

        case A64_OPERAND_IMMEDIATE:
            if (operand_desc->uses_immediate_literal) {
                decoded_operand->value.imm = operand_desc->data.immediate_literal;
                return SUCCESS;
            }
            return decode_integer(&operand_desc->data.immediate, word,
                                  &decoded_operand->value.imm, err);

        case A64_OPERAND_BITMASK_IMMEDIATE:
            return decode_bitmask_immediate(&operand_desc->data.bitmask, word,
                                            &decoded_operand->value.bitmask, err);

        case A64_OPERAND_SHIFTED_IMMEDIATE:
            return decode_shifted_immediate(&operand_desc->data.shifted_imm, word,
                                            &decoded_operand->value.shifted_imm, err);

        case A64_OPERAND_ADDRESS:
            return decode_address(&operand_desc->data.address, word, address,
                                  &decoded_operand->value.address, err);

        case A64_OPERAND_BRANCH_TARGET:
            if (decode_integer(&operand_desc->data.branch_target, word,
                               &displacement, err) != SUCCESS) {
                return FAILURE;
            }
            decoded_operand->value.branch_target.displacement = displacement;
            /* Unsigned addition gives the architectural modulo-2^64 address. */
            decoded_operand->value.branch_target.address =
                address + (uint64_t)displacement;
            return SUCCESS;

        case A64_OPERAND_CONDITION:
            if (extract_field(word, operand_desc->data.condition.lsb,
                              operand_desc->data.condition.width, &condition,
                              err) != SUCCESS) {
                return FAILURE;
            }
            if (condition > A64_CONDITION_NV) {
                err_set(err, ERR_INTERNAL,
                        "invalid decoded A64 condition %u", condition);
                return FAILURE;
            }
            decoded_operand->value.condition = (a64_condition_t)condition;
            return SUCCESS;

        case A64_OPERAND_MEMORY:
            if (operand_desc->data.memory.mode != A64_MEMORY_OFFSET &&
                operand_desc->data.memory.mode != A64_MEMORY_PRE_INDEX &&
                operand_desc->data.memory.mode != A64_MEMORY_POST_INDEX) {
                err_set(err, ERR_INTERNAL,
                        "invalid A64 memory addressing mode %d",
                        operand_desc->data.memory.mode);
                return FAILURE;
            }
            if (operand_desc->data.memory.access_width == 0) {
                err_set(err, ERR_INTERNAL,
                        "invalid A64 memory access width");
                return FAILURE;
            }
            if (operand_desc->data.memory.base_access != A64_ACCESS_READ &&
                operand_desc->data.memory.base_access !=
                    A64_ACCESS_READ_WRITE) {
                err_set(err, ERR_INTERNAL,
                        "invalid A64 memory base access %d",
                        operand_desc->data.memory.base_access);
                return FAILURE;
            }
            if ((operand_desc->data.memory.mode == A64_MEMORY_OFFSET &&
                 operand_desc->data.memory.base_access != A64_ACCESS_READ) ||
                (operand_desc->data.memory.mode != A64_MEMORY_OFFSET &&
                 operand_desc->data.memory.base_access !=
                     A64_ACCESS_READ_WRITE)) {
                err_set(err, ERR_INTERNAL,
                        "A64 memory mode and base access disagree");
                return FAILURE;
            }
            if (operand_desc->data.memory.offset.kind !=
                    A64_MEMORY_OFFSET_DESC_IMMEDIATE &&
                operand_desc->data.memory.offset.kind !=
                    A64_MEMORY_OFFSET_DESC_REGISTER &&
                operand_desc->data.memory.offset.kind !=
                    A64_MEMORY_OFFSET_DESC_NONE) {
                err_set(err, ERR_INTERNAL,
                        "invalid A64 memory-offset metadata");
                return FAILURE;
            }
            if (operand_desc->data.memory.mode != A64_MEMORY_OFFSET &&
                operand_desc->data.memory.offset.kind !=
                    A64_MEMORY_OFFSET_DESC_IMMEDIATE) {
                err_set(err, ERR_INTERNAL,
                        "indexed A64 memory mode requires an immediate");
                return FAILURE;
            }
            if (decode_register(&operand_desc->data.memory.base, word,
                                &decoded_operand->value.memory.base, err) !=
                SUCCESS) {
                return FAILURE;
            }
            decoded_operand->value.memory.base_access =
                operand_desc->data.memory.base_access;
            if (decode_memory_offset(&operand_desc->data.memory.offset, word,
                                     &decoded_operand->value.memory.offset,
                                     err) != SUCCESS) {
                return FAILURE;
            }
            decoded_operand->value.memory.access_width =
                operand_desc->data.memory.access_width;
            decoded_operand->value.memory.mode =
                operand_desc->data.memory.mode;
            return SUCCESS;

        default:
            err_set(err, ERR_INTERNAL, "unsupported A64 operand kind %d",
                    operand_desc->kind);
            return FAILURE;
    }
}

/**
 * A descriptor is data, not a callback. Once a leaf matches, this shared
 * function interprets its metadata and optionally invokes its narrow hook.
 */
static int decode_descriptor(
    const a64_decode_desc_t *desc,
    uint32_t word,
    a64_insn_t *insn,
    err_t *err) {
    size_t i;

    if (desc->operand_count > A64_MAX_OPERANDS ||
        (desc->operand_count != 0 && desc->operand_descs == NULL)) {
        err_set(err, ERR_INTERNAL,
                "invalid operand metadata for A64 encoding %d",
                desc->encoding);
        return FAILURE;
    }

    insn->opcode = desc->opcode;
    insn->encoding = desc->encoding;
    insn->operand_count = desc->operand_count;
    insn->attributes = desc->attributes;

    for (i = 0; i < desc->operand_count; i++) {
        /*
         * operand_descs[i] is the extraction recipe; operands[i] receives
         * the concrete typed operand decoded from this word and address.
         */
        if (decode_operand(&desc->operand_descs[i], word, insn->address,
                           &insn->operands[i], err) != SUCCESS) {
            err_ctx(err, "decoding operand %zu for A64 encoding %d", i,
                    desc->encoding);
            return FAILURE;
        }
    }

    if (desc->hook != NULL) {
        return desc->hook(word, insn, err);
    }

    return SUCCESS;
}

/**
 * Report that a valid 32-bit word did not match current decoder coverage.
 */
static int unsupported_instruction(uint32_t word, const a64_insn_t *insn,
                                   err_t *err) {
    err_set(err, ERR_UNSUPP,
            "unsupported A64 instruction 0x%08x at address %#lx", word,
            (unsigned long)insn->address);
    return FAILURE;
}

/**
 * Walk one recursive dispatch node until a leaf descriptor is selected.
 */
static int decode_node(const a64_decode_node_t *node, uint32_t word,
                       a64_insn_t *insn, err_t *err) {
    size_t i;

    if (node->kind == A64_DECODE_NODE_BRANCH) {
        if (node->data.branch.child_count != 0 &&
            node->data.branch.children == NULL) {
            err_set(err, ERR_INTERNAL,
                    "A64 branch node has children count but no children");
            return FAILURE;
        }

        for (i = 0; i < node->data.branch.child_count; i++) {
            const a64_decode_node_t *child = &node->data.branch.children[i];

            if (matches(word, child->mask, child->value)) {
                /* The same function handles any number of subgroup levels. */
                return decode_node(child, word, insn, err);
            }
        }

        return unsupported_instruction(word, insn, err);
    }

    if (node->kind == A64_DECODE_NODE_LEAF) {
        if (node->data.leaf.descriptor_count != 0 &&
            node->data.leaf.descriptors == NULL) {
            err_set(err, ERR_INTERNAL,
                    "A64 leaf node has descriptor count but no descriptors");
            return FAILURE;
        }

        for (i = 0; i < node->data.leaf.descriptor_count; i++) {
            const a64_decode_desc_t *desc = &node->data.leaf.descriptors[i];

            if (matches(word, desc->mask, desc->value)) {
                return decode_descriptor(desc, word, insn, err);
            }
        }

        return unsupported_instruction(word, insn, err);
    }

    err_set(err, ERR_INTERNAL, "unknown A64 decode-node kind %d", node->kind);
    return FAILURE;
}

/**
 * Decode through the matching architectural root and publish only a complete
 * result. The detailed public contract is declared in a64/a64.h.
 */
int a64_decode(uint32_t word, uint64_t address, a64_insn_t *insn, err_t *err) {
    a64_insn_t decoded = {
        .raw = word,
        .address = address
    };
    int result;
    size_t i;

    if (insn == NULL) {
        err_set(err, ERR_BAD_INPUT, "decoded A64 instruction is required");
        return FAILURE;
    }

    /* Root nodes represent the major classes in the A64 encoding map. */
    for (i = 0; i < a64_decode_root_node_count; i++) {
        const a64_decode_node_t *node = &a64_decode_root_nodes[i];

        if (matches(word, node->mask, node->value)) {
            result = decode_node(node, word, &decoded, err);
            if (result != SUCCESS) {
                return FAILURE;
            }

            /* Publish the candidate only after every decode stage succeeds. */
            *insn = decoded;
            return SUCCESS;
        }
    }

    return unsupported_instruction(word, &decoded, err);
}

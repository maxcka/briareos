/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Validates the structure and metadata of handwritten or generated AArch64
 * decode trees before table ordering or malformed fields can affect decoding.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "a64/internal/generated/a64_tables.h"

#define A64_VALID_ATTRIBUTE_MASK \
    (A64_ATTR_SETS_FLAGS | A64_ATTR_BRANCH | A64_ATTR_CONDITIONAL | \
     A64_ATTR_CALL | A64_ATTR_LOAD | A64_ATTR_STORE | A64_ATTR_ACQUIRE | \
     A64_ATTR_RELEASE | A64_ATTR_EXCLUSIVE)
#define A64_MAX_DECODE_TREE_DEPTH 32

typedef struct {
    uint32_t mask;
    uint32_t value;
} a64_constraint_t;

/**
 * Convert a field location into a bit mask after checking 32-bit bounds.
 */
static int field_mask(uint8_t lsb, uint8_t width, uint32_t *mask,
                      err_t *err) {
    if (mask == NULL || width == 0 || width > 32 || lsb >= 32 ||
        (unsigned int)lsb + width > 32) {
        err_set(err, ERR_INTERNAL,
                "invalid A64 field at bit %u with width %u", lsb, width);
        return FAILURE;
    }

    *mask = width == 32 ? UINT32_MAX
                        : ((UINT32_C(1) << width) - 1) << lsb;
    return SUCCESS;
}

/**
 * Check scalar or arranged-vector shape, independent of encoded register number.
 *
 * @param view Scalar B/H/S/D/Q or an arranged vector view.
 * @param width Total operand-view bits, not the physical bank's fixed 128 bits.
 * @param element_width Element bits; equals width for scalar views.
 * @return True for a representable view, false for inconsistent arrangements.
 */
bool a64_simd_shape_valid(a64_simd_view_t view, unsigned int width,
                           unsigned int element_width) {
    if (view == A64_SIMD_SCALAR)
        return (width == 8 || width == 16 || width == 32 || width == 64 || width == 128) &&
               element_width == width;
    if (view != A64_SIMD_VECTOR || (width != 64 && width != 128))
        return false;
    return (element_width == 8 || element_width == 16 || element_width == 32 ||
            element_width == 64) && element_width < width;
}

/**
 * Validate a fixed SIMD view and its five-bit register-number extraction.
 *
 * @param desc Read-only recipe; no SP/ZR interpretation is permitted.
 * @param used Caller-owned consumed-bit mask, preserved on failure.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE with ERR_INTERNAL for malformed metadata.
 */
int a64_validate_simd_register_desc(const a64_simd_register_desc_t *desc,
                                    uint32_t *used, err_t *err) {
    uint32_t bits;
    if (desc == NULL || used == NULL || desc->width != 5 ||
        !a64_simd_shape_valid(desc->view, desc->register_width, desc->element_width)) {
        err_set(err, ERR_INTERNAL, "invalid A64 SIMD register recipe");
        return FAILURE;
    }
    if (field_mask(desc->lsb, desc->width, &bits, err) != SUCCESS)
        return FAILURE;
    *used = bits;
    return SUCCESS;
}

/**
 * Validate split imm8 fields and fixed SIMD immediate interpretation.
 *
 * @param desc Read-only recipe with low/high widths fixed at five/three bits.
 * @param used Caller-owned source-bit mask, preserved on failure.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE with ERR_INTERNAL for bad arguments/metadata.
 */
int a64_validate_simd_immediate_desc(const a64_simd_modified_immediate_desc_t *desc,
                                    uint32_t *used, err_t *err) {
    uint32_t low, high;
    if (desc == NULL || used == NULL ||
        !a64_simd_immediate_shape_valid(desc->mode, desc->element_width,
                                        desc->shift, desc->invert)) {
        err_set(err, ERR_INTERNAL, "invalid A64 SIMD modified-immediate recipe");
        return FAILURE;
    }
    if (field_mask(desc->low_lsb, 5, &low, err) != SUCCESS ||
        field_mask(desc->high_lsb, 3, &high, err) != SUCCESS)
        return FAILURE;
    if (low & high) {
        err_set(err, ERR_INTERNAL, "overlapping A64 SIMD immediate fields");
        return FAILURE;
    }
    *used = low | high;
    return SUCCESS;
}

/**
 * Return whether two mask/value patterns accept at least one common word.
 */
static bool patterns_overlap(a64_constraint_t a, a64_constraint_t b) {
    return ((a.value ^ b.value) & (a.mask & b.mask)) == 0;
}

/**
 * Add a node or descriptor pattern to inherited fixed-bit constraints.
 */
static int combine_constraints(a64_constraint_t parent, uint32_t mask,
                               uint32_t value, a64_constraint_t *combined,
                               err_t *err) {
    a64_constraint_t current = {.mask = mask, .value = value};

    if (mask == 0) {
        err_set(err, ERR_INTERNAL, "A64 decode pattern has an empty mask");
        return FAILURE;
    }
    if ((value & ~mask) != 0) {
        err_set(err, ERR_INTERNAL,
                "A64 decode value 0x%08x contains bits outside mask 0x%08x",
                value, mask);
        return FAILURE;
    }
    if (!patterns_overlap(parent, current)) {
        err_set(err, ERR_INTERNAL,
                "A64 decode pattern conflicts with its ancestors");
        return FAILURE;
    }

    combined->mask = parent.mask | mask;
    combined->value = parent.value | value;
    return SUCCESS;
}

/**
 * Validate a register extraction recipe and return the bits it consumes.
 */
static int validate_register_desc(const a64_register_desc_t *desc,
                                  uint32_t *used, err_t *err) {
    if (desc->width != 5) {
        err_set(err, ERR_INTERNAL,
                "A64 register field width must be 5, not %u", desc->width);
        return FAILURE;
    }
    if (desc->width_rule != A64_WIDTH_32 &&
        desc->width_rule != A64_WIDTH_64 &&
        desc->width_rule != A64_WIDTH_FROM_SF) {
        err_set(err, ERR_INTERNAL, "invalid A64 register-width rule %d",
                desc->width_rule);
        return FAILURE;
    }
    if (desc->reg31_rule < A64_REG31_GENERAL ||
        desc->reg31_rule > A64_REG31_ZERO) {
        err_set(err, ERR_INTERNAL, "invalid A64 register-31 rule %d",
                desc->reg31_rule);
        return FAILURE;
    }

    return field_mask(desc->lsb, desc->width, used, err);
}

/**
 * Validate integer extraction and transformation metadata.
 */
static int validate_immediate_desc(const a64_immediate_desc_t *desc,
                                   uint32_t *used, err_t *err) {
    uint32_t extracted;
    unsigned int transformed_width;

    if (field_mask(desc->lsb, desc->width, &extracted, err) != SUCCESS)
        return FAILURE;

    if (desc->conditional_shift_mask == 0) {
        if (desc->conditional_left_shift != 0) {
            err_set(err, ERR_INTERNAL,
                    "A64 conditional shift amount has no selector bit");
            return FAILURE;
        }
    } else {
        if ((desc->conditional_shift_mask &
             (desc->conditional_shift_mask - 1)) != 0 ||
            desc->conditional_left_shift == 0) {
            err_set(err, ERR_INTERNAL,
                    "A64 conditional shift needs one selector bit and a "
                    "nonzero amount");
            return FAILURE;
        }
        if ((extracted & desc->conditional_shift_mask) != 0) {
            err_set(err, ERR_INTERNAL,
                    "A64 immediate field overlaps its shift selector");
            return FAILURE;
        }
    }

    transformed_width = desc->width + desc->left_shift +
                        desc->conditional_left_shift;
    if (desc->left_shift >= 63 || transformed_width > 63) {
        err_set(err, ERR_INTERNAL,
                "A64 immediate transformation exceeds signed 64-bit output");
        return FAILURE;
    }

    *used = extracted | desc->conditional_shift_mask;
    return SUCCESS;
}

/**
 * Validate split address fields and return the instruction bits they consume.
 *
 * @param desc Address recipe, with fields ordered from low to high significance.
 * @param used Caller-owned mask output; written only on success.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE with ERR_INTERNAL for invalid or overlapping fields,
 *         an invalid base, or a displacement exceeding the signed output limit.
 */
static int validate_address_desc(const a64_address_desc_t *desc,
                                 uint32_t *used, err_t *err) {
    uint32_t fields = 0;
    unsigned int width = 0;

    if (desc->field_count == 0 || desc->field_count > A64_MAX_ADDRESS_FIELDS ||
        (desc->base != A64_ADDRESS_BASE_INSTRUCTION &&
         desc->base != A64_ADDRESS_BASE_PAGE)) {
        err_set(err, ERR_INTERNAL, "invalid A64 address recipe");
        return FAILURE;
    }
    for (unsigned int i = 0; i < desc->field_count; i++) {
        uint32_t part;

        if (field_mask(desc->fields[i].lsb, desc->fields[i].width, &part,
                       err) != SUCCESS)
            return FAILURE;
        if ((fields & part) != 0) {
            err_set(err, ERR_INTERNAL, "overlapping A64 address fields");
            return FAILURE;
        }
        fields |= part;
        width += desc->fields[i].width;
    }
    if (width > 32 || width + desc->left_shift > 63) {
        err_set(err, ERR_INTERNAL, "A64 address displacement exceeds limits");
        return FAILURE;
    }
    *used = fields;
    return SUCCESS;
}

/**
 * Validate logical-immediate positions and return their source-bit mask.
 *
 * @param desc Read-only bitmask recipe with fixed N/immr/imms widths of 1/6/6.
 * @param used Caller-owned bit mask, unchanged on failure; excludes shared sf.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE with ERR_INTERNAL for bad arguments or metadata.
 */
int a64_validate_bitmask_immediate_desc(const a64_bitmask_immediate_desc_t *desc,
                                       uint32_t *used, err_t *err) {
    uint32_t n_bits, r_bits, s_bits;

    if (desc == NULL || used == NULL ||
        (desc->width_rule != A64_WIDTH_32 && desc->width_rule != A64_WIDTH_64 &&
         desc->width_rule != A64_WIDTH_FROM_SF)) {
        err_set(err, ERR_INTERNAL, "invalid A64 bitmask width or arguments");
        return FAILURE;
    }
    if (field_mask(desc->n_lsb, 1, &n_bits, err) != SUCCESS ||
        field_mask(desc->immr_lsb, 6, &r_bits, err) != SUCCESS ||
        field_mask(desc->imms_lsb, 6, &s_bits, err) != SUCCESS) {
        return FAILURE;
    }
    if ((n_bits & r_bits) != 0 || (n_bits & s_bits) != 0 || (r_bits & s_bits) != 0 ||
        (desc->width_rule == A64_WIDTH_FROM_SF &&
         ((n_bits | r_bits | s_bits) & UINT32_C(0x80000000)) != 0)) {
        err_set(err, ERR_INTERNAL, "overlapping A64 bitmask fields or sf selector");
        return FAILURE;
    }
    *used = n_bits | r_bits | s_bits;
    return SUCCESS;
}

/**
 * Validate arithmetic source extension metadata shared by extraction and tables.
 *
 * @param desc Read-only register, extension, and three-bit amount recipe.
 * @param used Caller-owned consumed-bit mask, written only on success.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE with ERR_INTERNAL for malformed metadata.
 */
int a64_validate_extended_register_desc(const a64_extended_register_desc_t *desc,
                                       uint32_t *used, err_t *err) {
    uint32_t reg_bits, amount_bits;

    if (desc == NULL || used == NULL || desc->amount_width != 3 ||
        (unsigned int)desc->extend > A64_REGISTER_EXTEND_SXTX ||
        desc->reg.reg31_rule != A64_REG31_ZERO) {
        err_set(err, ERR_INTERNAL, "invalid A64 extended-register recipe");
        return FAILURE;
    }
    if (validate_register_desc(&desc->reg, &reg_bits, err) != SUCCESS ||
        field_mask(desc->amount_lsb, desc->amount_width, &amount_bits, err) != SUCCESS)
        return FAILURE;
    if ((reg_bits & amount_bits) != 0 ||
        (desc->reg.width_rule == A64_WIDTH_FROM_SF &&
         ((reg_bits | amount_bits) & UINT32_C(0x80000000)) != 0)) {
        err_set(err, ERR_INTERNAL, "overlapping A64 extended-register fields or sf");
        return FAILURE;
    }
    *used = reg_bits | amount_bits;
    return SUCCESS;
}

/**
 * Validate a tagged operand and return its source bits for overlap checks.
 *
 * @param desc Operand extraction and access recipe.
 * @param used Caller-owned source-bit mask, written on success.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE with ERR_INTERNAL for malformed metadata.
 */
static int validate_operand_desc(const a64_operand_desc_t *desc,
                                 uint32_t *used, err_t *err) {
    uint32_t base_bits;
    uint32_t offset_bits;

    if (desc->access < A64_ACCESS_READ ||
        desc->access > A64_ACCESS_READ_WRITE) {
        err_set(err, ERR_INTERNAL, "invalid A64 operand access %d",
                desc->access);
        return FAILURE;
    }
    if (desc->uses_immediate_literal) {
        if (desc->kind != A64_OPERAND_IMMEDIATE || desc->access != A64_ACCESS_READ) {
            err_set(err, ERR_INTERNAL, "A64 literal operand must be a read-only immediate");
            return FAILURE;
        }
        /* A fixed literal has no variable operand bits. */
        *used = 0;
        return SUCCESS;
    }

    switch (desc->kind) {
        case A64_OPERAND_CONTROL_REGISTER:
            if (desc->data.control_reg.width != 4 || desc->access != A64_ACCESS_READ) {
                err_set(err, ERR_INTERNAL, "invalid A64 control-register selector recipe");
                return FAILURE;
            }
            return field_mask(desc->data.control_reg.lsb, desc->data.control_reg.width, used, err);

        case A64_OPERAND_SYSTEM_REGISTER:
            if (desc->data.system_reg.width != A64_SYSTEM_REGISTER_FIELD_WIDTH ||
                (desc->access != A64_ACCESS_READ && desc->access != A64_ACCESS_WRITE)) {
                err_set(err, ERR_INTERNAL, "invalid A64 system-register recipe");
                return FAILURE;
            }
            return field_mask(desc->data.system_reg.lsb, desc->data.system_reg.width, used, err);

        case A64_OPERAND_PSTATE_FIELD: {
            a64_access_t access = a64_pstate_field_access(desc->data.pstate_field);
            if (access == A64_ACCESS_NONE || desc->access != access) {
                err_set(err, ERR_INTERNAL, "invalid A64 PSTATE field recipe");
                return FAILURE;
            }
            /* The instruction pattern fixes the PSTATE selector. */
            *used = 0;
            return SUCCESS;
        }

        case A64_OPERAND_SIMD_MODIFIED_IMMEDIATE:
            if (desc->access != A64_ACCESS_READ) {
                err_set(err, ERR_INTERNAL, "A64 SIMD immediate must be read-only");
                return FAILURE;
            }
            return a64_validate_simd_immediate_desc(&desc->data.simd_modified_imm, used, err);

        case A64_OPERAND_SIMD_REGISTER:
            return a64_validate_simd_register_desc(&desc->data.simd_reg, used, err);

        case A64_OPERAND_REGISTER:
            return validate_register_desc(&desc->data.reg, used, err);

        case A64_OPERAND_EXTENDED_REGISTER:
            if (desc->access != A64_ACCESS_READ) {
                err_set(err, ERR_INTERNAL, "A64 extended source must be read-only");
                return FAILURE;
            }
            return a64_validate_extended_register_desc(&desc->data.extended_reg, used, err);

        case A64_OPERAND_SHIFTED_REGISTER: {
            const a64_shifted_register_desc_t *shifted = &desc->data.shifted_reg;
            uint32_t shift_bits;
            uint32_t amount_bits;

            if (desc->access != A64_ACCESS_READ || shifted->shift_width != 2 ||
                shifted->amount_width != 6 || shifted->allowed_shifts == 0 ||
                (shifted->allowed_shifts & ~0x0fU) != 0) {
                err_set(err, ERR_INTERNAL, "invalid A64 shifted-register recipe");
                return FAILURE;
            }
            if (validate_register_desc(&shifted->reg, &base_bits, err) != SUCCESS ||
                field_mask(shifted->shift_lsb, shifted->shift_width,
                           &shift_bits, err) != SUCCESS ||
                field_mask(shifted->amount_lsb, shifted->amount_width,
                           &amount_bits, err) != SUCCESS) {
                return FAILURE;
            }
            if ((base_bits & shift_bits) != 0 || (base_bits & amount_bits) != 0 ||
                (shift_bits & amount_bits) != 0) {
                err_set(err, ERR_INTERNAL, "overlapping A64 shifted-register fields");
                return FAILURE;
            }
            *used = base_bits | shift_bits | amount_bits;
            return SUCCESS;
        }

        case A64_OPERAND_IMMEDIATE:
            return validate_immediate_desc(&desc->data.immediate, used, err);

        case A64_OPERAND_BITMASK_IMMEDIATE:
            if (desc->access != A64_ACCESS_READ) {
                err_set(err, ERR_INTERNAL, "A64 bitmask operand must be read-only");
                return FAILURE;
            }
            return a64_validate_bitmask_immediate_desc(&desc->data.bitmask, used, err);

        case A64_OPERAND_SHIFTED_IMMEDIATE: {
            const a64_shifted_immediate_desc_t *shifted = &desc->data.shifted_imm;
            uint32_t immediate_bits;
            uint32_t shift_bits;

            if (desc->access != A64_ACCESS_READ || shifted->shift_width == 0 ||
                shifted->shift_width > 6 || shifted->shift_scale == 0 ||
                shifted->shift_scale > 63 ||
                ((UINT32_C(1) << shifted->shift_width) - 1) * shifted->shift_scale > 63) {
                err_set(err, ERR_INTERNAL, "invalid A64 shifted-immediate recipe");
                return FAILURE;
            }
            if (field_mask(shifted->immediate_lsb, shifted->immediate_width,
                           &immediate_bits, err) != SUCCESS ||
                field_mask(shifted->shift_lsb, shifted->shift_width,
                           &shift_bits, err) != SUCCESS) {
                return FAILURE;
            }
            if ((immediate_bits & shift_bits) != 0) {
                err_set(err, ERR_INTERNAL, "overlapping A64 shifted-immediate fields");
                return FAILURE;
            }
            *used = immediate_bits | shift_bits;
            return SUCCESS;
        }

        case A64_OPERAND_BRANCH_TARGET:
            return validate_immediate_desc(&desc->data.branch_target, used,
                                           err);

        case A64_OPERAND_ADDRESS:
            if (desc->access != A64_ACCESS_READ) {
                err_set(err, ERR_INTERNAL, "A64 address operand must be read-only");
                return FAILURE;
            }
            return validate_address_desc(&desc->data.address, used, err);

        case A64_OPERAND_CONDITION:
            if (desc->data.condition.width != 4) {
                err_set(err, ERR_INTERNAL,
                        "A64 condition field width must be 4, not %u",
                        desc->data.condition.width);
                return FAILURE;
            }
            return field_mask(desc->data.condition.lsb,
                              desc->data.condition.width, used, err);

        case A64_OPERAND_MEMORY:
            if (desc->data.memory.access_width != 8 &&
                desc->data.memory.access_width != 16 &&
                desc->data.memory.access_width != 32 &&
                desc->data.memory.access_width != 64 &&
                desc->data.memory.access_width != 128 &&
                desc->data.memory.access_width != 256) {
                err_set(err, ERR_INTERNAL,
                        "invalid A64 memory access width %u",
                        desc->data.memory.access_width);
                return FAILURE;
            }
            if (desc->data.memory.mode < A64_MEMORY_OFFSET ||
                desc->data.memory.mode > A64_MEMORY_POST_INDEX) {
                err_set(err, ERR_INTERNAL,
                        "invalid A64 memory mode %d", desc->data.memory.mode);
                return FAILURE;
            }
            if ((desc->data.memory.mode == A64_MEMORY_OFFSET &&
                 desc->data.memory.base_access != A64_ACCESS_READ) ||
                (desc->data.memory.mode != A64_MEMORY_OFFSET &&
                 desc->data.memory.base_access !=
                     A64_ACCESS_READ_WRITE)) {
                err_set(err, ERR_INTERNAL,
                        "A64 memory mode and base access disagree");
                return FAILURE;
            }
            if (validate_register_desc(&desc->data.memory.base, &base_bits,
                                       err) != SUCCESS) {
                return FAILURE;
            }

            if (desc->data.memory.offset.kind == A64_MEMORY_OFFSET_DESC_NONE) {
                if (desc->data.memory.mode != A64_MEMORY_OFFSET) {
                    err_set(err, ERR_INTERNAL, "base-only memory cannot use writeback");
                    return FAILURE;
                }
                offset_bits = 0;
            } else if (desc->data.memory.offset.kind == A64_MEMORY_OFFSET_DESC_IMMEDIATE) {
                if (validate_immediate_desc(
                        &desc->data.memory.offset.data.immediate,
                        &offset_bits, err) != SUCCESS) {
                    return FAILURE;
                }
            } else if (desc->data.memory.offset.kind ==
                       A64_MEMORY_OFFSET_DESC_REGISTER) {
                const a64_memory_register_offset_desc_t *reg_offset =
                    &desc->data.memory.offset.data.reg;

                if (desc->data.memory.mode != A64_MEMORY_OFFSET) {
                    err_set(err, ERR_INTERNAL,
                            "pre/post-index mode cannot use a register "
                            "offset");
                    return FAILURE;
                }
                if (reg_offset->extend <= A64_EXTEND_NONE ||
                    reg_offset->extend > A64_EXTEND_SXTX) {
                    err_set(err, ERR_INTERNAL,
                            "invalid A64 register-offset extension %d",
                            reg_offset->extend);
                    return FAILURE;
                }
                if (validate_register_desc(&reg_offset->reg, &offset_bits,
                                           err) != SUCCESS) {
                    return FAILURE;
                }
                /* Zero scale is meaningful for byte offsets at either S value.
                 * The selector must still be one real, disjoint instruction bit. */
                if (reg_offset->shift_mask == 0 ||
                    (reg_offset->shift_mask &
                     (reg_offset->shift_mask - 1)) != 0 ||
                    reg_offset->scaled_shift > 4) {
                    err_set(err, ERR_INTERNAL,
                            "invalid A64 register-offset shift metadata");
                    return FAILURE;
                }
                if ((offset_bits & reg_offset->shift_mask) != 0) {
                    err_set(err, ERR_INTERNAL,
                            "A64 register offset overlaps its shift bit");
                    return FAILURE;
                }
                offset_bits |= reg_offset->shift_mask;
            } else {
                err_set(err, ERR_INTERNAL,
                        "invalid A64 memory-offset recipe %d",
                        desc->data.memory.offset.kind);
                return FAILURE;
            }

            if ((base_bits & offset_bits) != 0) {
                err_set(err, ERR_INTERNAL,
                        "A64 memory base and offset fields overlap");
                return FAILURE;
            }
            *used = base_bits | offset_bits;
            return SUCCESS;

        default:
            err_set(err, ERR_INTERNAL, "invalid A64 operand kind %d",
                    desc->kind);
            return FAILURE;
    }
}

/**
 * Validate one final encoding descriptor against its effective tree path.
 */
static int validate_descriptor(const a64_decode_desc_t *desc,
                               a64_constraint_t parent,
                               bool seen_encodings[A64_ENCODING_COUNT],
                               a64_constraint_t *effective, err_t *err) {
    uint32_t used_fields = 0;
    size_t i;

    if (combine_constraints(parent, desc->mask, desc->value, effective, err) !=
        SUCCESS) {
        return FAILURE;
    }
    if (desc->opcode <= A64_OPCODE_INVALID ||
        desc->opcode >= A64_OPCODE_COUNT) {
        err_set(err, ERR_INTERNAL, "invalid A64 opcode %d", desc->opcode);
        return FAILURE;
    }
    if (desc->encoding <= A64_ENCODING_INVALID ||
        desc->encoding >= A64_ENCODING_COUNT) {
        err_set(err, ERR_INTERNAL, "invalid A64 encoding %d",
                desc->encoding);
        return FAILURE;
    }
    if (seen_encodings[desc->encoding]) {
        err_set(err, ERR_INTERNAL, "duplicate A64 encoding %d",
                desc->encoding);
        return FAILURE;
    }
    seen_encodings[desc->encoding] = true;

    if ((desc->attributes & ~A64_VALID_ATTRIBUTE_MASK) != 0) {
        err_set(err, ERR_INTERNAL,
                "A64 encoding %d has unknown attributes 0x%x",
                desc->encoding, desc->attributes);
        return FAILURE;
    }
    if (desc->operand_count > A64_MAX_OPERANDS ||
        (desc->operand_count != 0 && desc->operand_descs == NULL)) {
        err_set(err, ERR_INTERNAL,
                "invalid operand table for A64 encoding %d", desc->encoding);
        return FAILURE;
    }

    for (i = 0; i < desc->operand_count; i++) {
        uint32_t operand_fields;

        if (validate_operand_desc(&desc->operand_descs[i], &operand_fields,
                                  err) != SUCCESS) {
            err_ctx(err, "validating operand %zu for A64 encoding %d", i,
                    desc->encoding);
            return FAILURE;
        }
        if ((used_fields & operand_fields) != 0) {
            err_set(err, ERR_INTERNAL,
                    "A64 encoding %d has overlapping operand fields",
                    desc->encoding);
            return FAILURE;
        }
        used_fields |= operand_fields;
    }

    if ((used_fields & effective->mask) != 0) {
        err_set(err, ERR_INTERNAL,
                "A64 encoding %d extracts a fixed instruction bit",
                desc->encoding);
        return FAILURE;
    }

    return SUCCESS;
}

/**
 * Recursively validate node structure, reachability, metadata, and overlaps.
 */
static int validate_node_list(
    const a64_decode_node_t *nodes,
    size_t node_count,
    a64_constraint_t parent,
    unsigned int depth,
    bool seen_encodings[A64_ENCODING_COUNT],
    err_t *err) {
    size_t i;
    size_t j;

    if (nodes == NULL || node_count == 0) {
        err_set(err, ERR_INTERNAL, "A64 decode-node list is empty");
        return FAILURE;
    }
    if (depth >= A64_MAX_DECODE_TREE_DEPTH) {
        err_set(err, ERR_INTERNAL, "A64 decode tree exceeds maximum depth");
        return FAILURE;
    }

    for (i = 0; i < node_count; i++) {
        a64_constraint_t effective;

        if (combine_constraints(parent, nodes[i].mask, nodes[i].value,
                                &effective, err) != SUCCESS) {
            err_ctx(err, "validating A64 node %zu at depth %u", i, depth);
            return FAILURE;
        }

        for (j = 0; j < i; j++) {
            a64_constraint_t previous;

            if (combine_constraints(parent, nodes[j].mask, nodes[j].value,
                                    &previous, err) != SUCCESS) {
                return FAILURE;
            }
            if (patterns_overlap(effective, previous)) {
                err_set(err, ERR_INTERNAL,
                        "A64 nodes %zu and %zu overlap at depth %u", j, i,
                        depth);
                return FAILURE;
            }
        }

        if (nodes[i].kind == A64_DECODE_NODE_BRANCH) {
            if (validate_node_list(nodes[i].data.branch.children,
                                   nodes[i].data.branch.child_count,
                                   effective, depth + 1, seen_encodings,
                                   err) != SUCCESS) {
                return FAILURE;
            }
        } else if (nodes[i].kind == A64_DECODE_NODE_LEAF) {
            const a64_decode_desc_t *descs =
                nodes[i].data.leaf.descriptors;
            size_t desc_count = nodes[i].data.leaf.descriptor_count;

            if (descs == NULL || desc_count == 0) {
                err_set(err, ERR_INTERNAL,
                        "A64 leaf node %zu at depth %u is empty", i, depth);
                return FAILURE;
            }
            for (j = 0; j < desc_count; j++) {
                a64_constraint_t descriptor_pattern;
                size_t k;

                if (validate_descriptor(&descs[j], effective, seen_encodings,
                                        &descriptor_pattern, err) != SUCCESS) {
                    return FAILURE;
                }
                for (k = 0; k < j; k++) {
                    a64_constraint_t previous;

                    if (combine_constraints(effective, descs[k].mask,
                                            descs[k].value, &previous,
                                            err) != SUCCESS) {
                        return FAILURE;
                    }
                    if (patterns_overlap(descriptor_pattern, previous)) {
                        err_set(err, ERR_INTERNAL,
                                "A64 descriptors %zu and %zu overlap in "
                                "one leaf", k, j);
                        return FAILURE;
                    }
                }
            }
        } else {
            err_set(err, ERR_INTERNAL, "invalid A64 decode-node kind %d",
                    nodes[i].kind);
            return FAILURE;
        }
    }

    return SUCCESS;
}

/**
 * Validate a complete caller-supplied decode tree, primarily for unit tests.
 */
int a64_validate_decode_nodes(const a64_decode_node_t *nodes,
                              size_t node_count, err_t *err) {
    bool seen_encodings[A64_ENCODING_COUNT] = {false};
    a64_constraint_t unconstrained = {0};

    return validate_node_list(nodes, node_count, unconstrained, 0,
                              seen_encodings, err);
}

/**
 * Validate the production root table assembled from all A64 family files.
 */
int a64_validate_decode_tables(err_t *err) {
    return a64_validate_decode_nodes(a64_decode_root_nodes,
                                     a64_decode_root_node_count, err);
}

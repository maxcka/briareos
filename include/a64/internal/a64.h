/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef A64_INTERNAL_H
#define A64_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "a64/a64.h"

#define A64_SYSTEM_REGISTER_FIELD_WIDTH 15

typedef enum {
    /* The operand has no instruction-selected register-width rule. */
    A64_WIDTH_NONE,
    /* The register is always a 32-bit W register. */
    A64_WIDTH_32,
    /* The register is always a 64-bit X register. */
    A64_WIDTH_64,
    /* Bit 31 (sf) selects a 32-bit or 64-bit register. */
    A64_WIDTH_FROM_SF
} a64_width_rule_t;

typedef enum {
    /* Encoded register 31 is not given a special interpretation. */
    A64_REG31_GENERAL,
    /* Encoded register 31 represents SP/WSP. */
    A64_REG31_SP,
    /* Encoded register 31 represents XZR/WZR. */
    A64_REG31_ZERO
} a64_reg31_rule_t;

typedef struct {
    uint8_t lsb;
    uint8_t width;
    a64_width_rule_t width_rule;
    a64_reg31_rule_t reg31_rule;
} a64_register_desc_t;

/**
 * Print the canonical assembly spelling of a system-register identity.
 *
 * @param out Caller-owned destination stream.
 * @param reg Borrowed selector from MRS or register MSR.
 * @param err Optional diagnostic for invalid fields or stream failure.
 * @return SUCCESS or FAILURE. Stream failure can leave partial output.
 */
int a64_fprint_system_register_name(FILE *out, const a64_system_register_t *reg, err_t *err);

/**
 * Describe the access recorded on an immediate MSR destination operand.
 *
 * @param field Operation encoded by MSR's fixed selector bits.
 * @return Write for SPSel, read/write for DAIFClr, or none for an unknown field.
 */
a64_access_t a64_pstate_field_access(a64_pstate_field_t field);

/* A fixed FP/SIMD view; the instruction supplies only its register number. */
typedef struct {
    uint8_t lsb;
    uint8_t width;
    a64_simd_view_t view;
    uint8_t register_width;
    uint8_t element_width;
} a64_simd_register_desc_t;

/**
 * Check scalar or arranged-vector shape, independent of encoded register number.
 *
 * @param view Scalar B/H/S/D/Q or an arranged vector view.
 * @param width Total operand-view bits, not the physical bank's fixed 128 bits.
 * @param element_width Element bits; equals width for scalar views.
 * @return True for a representable view, false for inconsistent arrangements.
 */
bool a64_simd_shape_valid(a64_simd_view_t view, unsigned int width,
                           unsigned int element_width);

/**
 * Validate a fixed SIMD view and its five-bit register-number extraction.
 *
 * @param desc Read-only recipe; no SP/ZR interpretation is permitted.
 * @param used Caller-owned consumed-bit mask, preserved on failure.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE with ERR_INTERNAL for malformed metadata.
 */
int a64_validate_simd_register_desc(const a64_simd_register_desc_t *desc,
                                    uint32_t *used, err_t *err);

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
                              a64_simd_reg_t *reg, err_t *err);

/* The register, two-bit shift selector, and six-bit amount form one operand. */
typedef struct {
    a64_register_desc_t reg;
    uint8_t shift_lsb;
    uint8_t shift_width;
    uint8_t amount_lsb;
    uint8_t amount_width;
    /* Bit (1U << A64_SHIFT_*) permits that selector; other values are reserved. */
    uint8_t allowed_shifts;
} a64_shifted_register_desc_t;

/* Extension identity is fixed by a descriptor; only Rm/imm3 are extracted. */
typedef struct {
    a64_register_desc_t reg;
    a64_register_extend_t extend;
    uint8_t amount_lsb;
    uint8_t amount_width;
} a64_extended_register_desc_t;

/*
 * Common integer-field transformations. A fixed left shift handles scaled
 * branch and load/store fields. The conditional shift handles encodings such
 * as ADD/SUB immediate, where another instruction bit selects extra scaling.
 */
typedef struct {
    uint8_t lsb;
    uint8_t width;
    bool sign_extend;
    uint8_t left_shift;
    uint32_t conditional_shift_mask;
    uint8_t conditional_left_shift;
} a64_immediate_desc_t;

/* An unsigned literal and an independently encoded LSL amount in bits. */
typedef struct {
    uint8_t immediate_lsb;
    uint8_t immediate_width;
    uint8_t shift_lsb;
    uint8_t shift_width;
    /* Multiply the shift selector by this many bits (16 for move-wide). */
    uint8_t shift_scale;
} a64_shifted_immediate_desc_t;

/* N/immr/imms expand to an unsigned logical mask at the selected bit width. */
typedef struct {
    uint8_t n_lsb;
    uint8_t immr_lsb;
    uint8_t imms_lsb;
    a64_width_rule_t width_rule;
} a64_bitmask_immediate_desc_t;

/* Concatenate high:low to form imm8; other selectors are fixed per descriptor. */
typedef struct {
    uint8_t low_lsb;
    uint8_t high_lsb;
    uint8_t element_width;
    uint8_t shift;
    a64_simd_immediate_mode_t mode;
    bool invert;
} a64_simd_modified_immediate_desc_t;

/**
 * Check the supported architectural SIMD modified-immediate transformations.
 *
 * @param mode LSL, MSL, or byte-mask expansion.
 * @param width Element width in bits, independent of destination vector width.
 * @param shift Modifier amount in bits.
 * @param invert Whether MVNI complements the expanded pattern.
 * @return True for a legal transformation, false otherwise.
 */
bool a64_simd_immediate_shape_valid(a64_simd_immediate_mode_t mode,
                                   unsigned int width, unsigned int shift, bool invert);

/**
 * Expand a SIMD literal into its repeated unsigned 64-bit pattern.
 *
 * @param immediate Caller-owned literal/modifier input; pattern is ignored.
 * @param pattern Caller-owned output, preserved on failure.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE with ERR_BAD_INPUT for invalid inputs.
 */
int a64_expand_simd_immediate(const a64_simd_modified_immediate_t *immediate,
                              uint64_t *pattern, err_t *err);

/**
 * Validate split imm8 fields and the fixed SIMD immediate transformation.
 *
 * @param desc Read-only recipe; low/high fields have fixed widths of five/three.
 * @param used Caller-owned source-bit mask, preserved on failure.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE with ERR_INTERNAL for invalid metadata/arguments.
 */
int a64_validate_simd_immediate_desc(const a64_simd_modified_immediate_desc_t *desc,
                                    uint32_t *used, err_t *err);

#define A64_MAX_ADDRESS_FIELDS 4

typedef enum {
    A64_ADDRESS_BASE_INSTRUCTION,
    /* Architectural 4 KiB page, independent of the host's page size. */
    A64_ADDRESS_BASE_PAGE
} a64_address_base_t;

/* Concatenate fields least-significant part first, sign-extend, then scale. */
typedef struct {
    struct {
        uint8_t lsb;
        uint8_t width;
    } fields[A64_MAX_ADDRESS_FIELDS];
    uint8_t field_count;
    /* Number of bits to scale the signed integer into a byte displacement. */
    uint8_t left_shift;
    a64_address_base_t base;
} a64_address_desc_t;

typedef enum {
    A64_MEMORY_OFFSET_DESC_IMMEDIATE,
    A64_MEMORY_OFFSET_DESC_REGISTER,
    A64_MEMORY_OFFSET_DESC_NONE
} a64_memory_offset_desc_kind_t;

/*
 * A register offset can carry a fixed architectural extend operation and a
 * scale selected by one instruction bit. For example, LDR Xm register offset
 * uses LSL and its S bit selects shift zero or log2(access size in bytes).
 * For byte transfers scaled_shift is zero: both S values mean zero bits.
 */
typedef struct {
    a64_register_desc_t reg;
    a64_extend_t extend;
    uint32_t shift_mask;
    uint8_t scaled_shift;
} a64_memory_register_offset_desc_t;

typedef struct {
    a64_memory_offset_desc_kind_t kind;

    union {
        a64_immediate_desc_t immediate;
        a64_memory_register_offset_desc_t reg;
    } data;
} a64_memory_offset_desc_t;

/*
 * Describes how one operand is extracted from an instruction word. This is
 * table metadata; decode_operand() turns it into one concrete a64_operand_t.
 */
typedef struct {
    a64_operand_kind_t kind;
    a64_access_t access;
    /* Standalone immediate supplied by fixed descriptor bits. */
    bool uses_immediate_literal;

    /* Each operand kind carries only the fields needed to construct it. */
    union {
        a64_register_desc_t reg;
        a64_simd_register_desc_t simd_reg;
        a64_shifted_register_desc_t shifted_reg;
        a64_extended_register_desc_t extended_reg;
        a64_immediate_desc_t immediate;
        uint32_t immediate_literal;
        a64_shifted_immediate_desc_t shifted_imm;
        a64_bitmask_immediate_desc_t bitmask;
        a64_simd_modified_immediate_desc_t simd_modified_imm;
        a64_immediate_desc_t branch_target;
        a64_address_desc_t address;
        struct {
            uint8_t lsb;
            uint8_t width;
        } condition;
        struct {
            uint8_t lsb;
            uint8_t width;
        } system_reg;
        struct {
            uint8_t lsb;
            uint8_t width;
        } control_reg;
        a64_pstate_field_t pstate_field;
        struct {
            a64_register_desc_t base;
            a64_access_t base_access;
            a64_memory_offset_desc_t offset;
            uint16_t access_width;
            a64_memory_mode_t mode;
        } memory;
    } data;
} a64_operand_desc_t;

/**
 * Validate bitmask field positions and width selection without decoding a word.
 *
 * @param desc Read-only N/immr/imms recipe with widths fixed to 1/6/6 bits.
 * @param used Caller-owned source-bit mask, written only on success; excludes sf.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE with ERR_INTERNAL for bad arguments or metadata.
 */
int a64_validate_bitmask_immediate_desc(const a64_bitmask_immediate_desc_t *desc,
                                       uint32_t *used, err_t *err);

/**
 * Validate arithmetic extension/register/amount metadata and source-bit usage.
 *
 * @param desc Read-only extension, ZR register recipe, and three-bit amount field.
 * @param used Caller-owned source mask, unchanged on failure; excludes shared sf.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE with ERR_INTERNAL for bad arguments or metadata.
 */
int a64_validate_extended_register_desc(const a64_extended_register_desc_t *desc,
                                       uint32_t *used, err_t *err);

typedef int (*a64_decode_hook_t)(uint32_t word, a64_insn_t *insn,
                                 err_t *err);

/* Every descriptor and dispatch node matches when (word & mask) == value. */
typedef struct {
    uint32_t mask;
    uint32_t value;
    a64_opcode_t opcode;
    a64_encoding_t encoding;
    /* Ordered extraction recipes for the output instruction's operands. */
    const a64_operand_desc_t *operand_descs;
    uint8_t operand_count;
    uint32_t attributes;
    /* Optional validation/adjustment for behavior metadata cannot express. */
    a64_decode_hook_t hook;
} a64_decode_desc_t;

typedef enum {
    /* Matching this node continues through another array of nodes. */
    A64_DECODE_NODE_BRANCH,
    /* Matching this node searches final instruction descriptors. */
    A64_DECODE_NODE_LEAF
} a64_decode_node_kind_t;

typedef struct a64_decode_node a64_decode_node_t;

/*
 * One node in the variable-depth dispatch tree. Architectural classes,
 * families, and subfamilies all use this same representation.
 */
struct a64_decode_node {
    uint32_t mask;
    uint32_t value;
    a64_decode_node_kind_t kind;

    union {
        struct {
            const a64_decode_node_t *children;
            size_t child_count;
        } branch;

        struct {
            const a64_decode_desc_t *descriptors;
            size_t descriptor_count;
        } leaf;
    } data;
};

/**
 * Reject duplicate destinations for a matched SIMD&FP pair load.
 *
 * @param word Matched LDP word with V-bank Rt/Rt2; equal numbers include V31.
 * @param insn Decoded candidate, unchanged. Its GPR base never aliases V-bank targets.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE with ERR_A64_UNPREDICTABLE for equal destinations.
 */
int a64_validate_simd_ldp(uint32_t word, a64_insn_t *insn, err_t *err);

/**
 * Validate register overlap for a matched LDR/LDRB/LDRH pre/post-index instruction.
 *
 * @param word Encoded instruction containing the base and target register fields.
 * @param insn Decoded candidate, preserved by this validation-only hook.
 * @param err Error object populated on failure; may be NULL.
 * @return SUCCESS, or FAILURE with ERR_A64_UNPREDICTABLE for ordinary Rn == Rt.
 */
int a64_validate_ldr_writeback(uint32_t word, a64_insn_t *insn, err_t *err);

/**
 * Validate register overlap for a matched STR/STRB/STRH pre/post-index instruction.
 *
 * @param word Encoded instruction containing the base and source register fields.
 * @param insn Decoded candidate, preserved by this validation-only hook.
 * @param err Error object populated on failure; may be NULL.
 * @return SUCCESS, or FAILURE with ERR_A64_UNPREDICTABLE for ordinary Rn == Rt.
 */
int a64_validate_str_writeback(uint32_t word, a64_insn_t *insn, err_t *err);

/**
 * Reject move-wide halfword selectors that exceed the selected register width.
 *
 * @param word Matched MOVZ/MOVN/MOVK word with sf and hw selectors.
 * @param insn Decoded candidate; preserved by this validation-only hook.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE with ERR_A64_UNALLOCATED for W shifts 32/48.
 */
int a64_validate_move_wide(uint32_t word, a64_insn_t *insn, err_t *err);

/**
 * Validate bitfield sf/N consistency and width-dependent immediate bounds.
 *
 * @param word Matched SBFM/BFM/UBFM word with sf, N, immr, and imms selectors.
 * @param insn Decoded candidate; this validation-only hook leaves it unchanged.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE with ERR_A64_UNALLOCATED for reserved selectors.
 */
int a64_validate_bitfield(uint32_t word, a64_insn_t *insn, err_t *err);

/**
 * Complete a TBZ/TBNZ bit index by appending the instruction's b5 high bit.
 *
 * @param word Matched test-bit branch word; bit 31 is b5 and selects W/X.
 * @param insn Candidate with register, low five-bit immediate, and branch target.
 *             Its immediate is updated only on success.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE with ERR_INTERNAL for an unexpected operand recipe.
 */
int a64_complete_test_bit(uint32_t word, a64_insn_t *insn, err_t *err);

/**
 * Validate destination and writeback overlap for an integer LDP instruction.
 *
 * @param word Matched pair-load word containing Rt, Rt2, Rn and addressing mode.
 * @param insn Decoded candidate; preserved by this validation-only hook.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE with ERR_A64_UNPREDICTABLE for duplicate targets
 *         (including XZR), or ordinary base/target overlap with writeback.
 */
int a64_validate_ldp(uint32_t word, a64_insn_t *insn, err_t *err);

/**
 * Validate source/base overlap for an integer STP instruction with writeback.
 *
 * @param word Matched pair-store word containing Rt, Rt2, Rn and addressing mode.
 * @param insn Decoded candidate; preserved by this validation-only hook.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE with ERR_A64_UNPREDICTABLE for ordinary
 *         base/source overlap with writeback. Equal source registers are allowed.
 */
int a64_validate_stp(uint32_t word, a64_insn_t *insn, err_t *err);

/**
 * Finalize LDAXR ordering after decoding its destination register.
 *
 * @param word Raw instruction word, unused.
 * @param insn Decoded LDAXR, updated to drop acquire ordering for WZR.
 * @param err Optional error output, unused.
 * @return SUCCESS with the final attributes.
 */
int a64_complete_ldaxr(uint32_t word, a64_insn_t *insn, err_t *err);

/**
 * Reject constrained-unpredictable STXR status register overlap.
 *
 * @param word Raw instruction word, unused.
 * @param insn Decoded STXR containing status, store source, and memory operands.
 * @param err Optional error output for an overlap.
 * @return SUCCESS or FAILURE with ERR_A64_UNPREDICTABLE.
 */
int a64_validate_stxr(uint32_t word, a64_insn_t *insn, err_t *err);

/* Validate arbitrary tables in tests or the complete production table. */
int a64_validate_decode_nodes(const a64_decode_node_t *nodes,
                              size_t node_count, err_t *err);
int a64_validate_decode_tables(err_t *err);

#endif

/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef A64_H
#define A64_H

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>

#include "base/error.h"

#define A64_MAX_OPERANDS 5

/* Public instruction IDs are generated from the ordered JSON database. */
#include "a64/generated/a64_ids.h"

typedef enum {
    A64_OPERAND_NONE,
    A64_OPERAND_REGISTER,
    A64_OPERAND_IMMEDIATE,
    A64_OPERAND_BRANCH_TARGET,
    A64_OPERAND_CONDITION,
    A64_OPERAND_MEMORY,
    A64_OPERAND_SHIFTED_REGISTER,
    A64_OPERAND_ADDRESS,
    A64_OPERAND_SHIFTED_IMMEDIATE,
    /* Unsigned expanded logical mask, distinct from a signed numeric literal. */
    A64_OPERAND_BITMASK_IMMEDIATE,
    A64_OPERAND_EXTENDED_REGISTER,
    A64_OPERAND_SIMD_REGISTER,
    A64_OPERAND_SIMD_MODIFIED_IMMEDIATE,
    A64_OPERAND_SYSTEM_REGISTER,
    A64_OPERAND_PSTATE_FIELD,
    /* Encoded Cn or Cm selector in a system operation. */
    A64_OPERAND_CONTROL_REGISTER
} a64_operand_kind_t;

typedef enum {
    A64_ACCESS_NONE,
    A64_ACCESS_READ,
    A64_ACCESS_WRITE,
    A64_ACCESS_READ_WRITE
} a64_access_t;

typedef enum {
    A64_REG_GENERAL,
    A64_REG_SP,
    A64_REG_ZERO
} a64_reg_kind_t;

typedef struct {
    uint8_t number;
    uint8_t width;
    a64_reg_kind_t kind;
} a64_reg_t;

/* Encoded system-register identity. op0 is 2 or 3 for MRS and register MSR. */
typedef struct {
    uint8_t op0;
    uint8_t op1;
    uint8_t crn;
    uint8_t crm;
    uint8_t op2;
} a64_system_register_t;

/**
 * Resolve an architectural name or generic spelling such as s3_6_c12_c0_0.
 *
 * @param text Borrowed, case-insensitive ASCII name or complete selector.
 * @param out Caller-owned selector, preserved if lookup fails.
 * @return True for a known name or a valid five-field selector.
 */
bool a64_parse_system_register(const char *text, a64_system_register_t *out);

/**
 * Look up the assembly name of a valid MRS or register MSR selector.
 *
 * @param reg Borrowed selector fields.
 * @return Static lowercase name, or NULL for an invalid or unnamed selector.
 */
const char *a64_system_register_name(const a64_system_register_t *reg);

/**
 * Enumerate known register names that match an ASCII case-insensitive prefix.
 *
 * @param prefix Borrowed string. An empty prefix matches every catalog name.
 * @param cursor Caller-owned position. Start at zero and reuse it for each call.
 * @return Static lowercase name, or NULL on exhaustion or invalid input.
 */
const char *a64_next_system_register_name(const char *prefix, size_t *cursor);

/**
 * Print a system-register identity and interpret an optional supplied value.
 *
 * @param out Caller-owned output stream, neither closed nor flushed.
 * @param reg Borrowed MRS or register MSR selector.
 * @param value Borrowed raw 64-bit value, or NULL for identity only.
 * @param err Optional diagnostic for invalid arguments or stream failure.
 * @return SUCCESS or FAILURE. Stream failure can leave partial output.
 */
int a64_fprint_system_register(FILE *out, const a64_system_register_t *reg,
                              const uint64_t *value, err_t *err);

/* Immediate MSR selects the PSTATE operation independently of its literal. */
typedef enum {
    A64_PSTATE_INVALID,
    A64_PSTATE_SPSEL,
    A64_PSTATE_DAIFCLR
} a64_pstate_field_t;

/* Scalar B/H/S/D/Q and arranged V views share the same 32-register bank. */
typedef enum {
    A64_SIMD_SCALAR,
    A64_SIMD_VECTOR
} a64_simd_view_t;

/* Widths are bits. lane_count is derived from width / element_width.
 * Scalar Q is the unarranged 128-bit memory-transfer view; vector views retain
 * their element arrangement. Number 31 always names V31, never SP or ZR.
 * Lane-indexed operands are a separate future recipe, not an implicit lane 0.
 */
typedef struct {
    uint8_t number;
    uint8_t width;
    uint8_t element_width;
    uint8_t lane_count;
    a64_simd_view_t view;
} a64_simd_reg_t;

/* Values match the two-bit A64 shift selector. Individual recipes restrict it. */
typedef enum {
    A64_SHIFT_LSL,
    A64_SHIFT_LSR,
    A64_SHIFT_ASR,
    A64_SHIFT_ROR
} a64_shift_t;

/* A register value modified before use; amount is a count of bits. */
typedef struct {
    a64_reg_t reg;
    a64_shift_t shift;
    uint8_t amount;
} a64_shifted_register_t;

/* Values match the arithmetic option selector, independent of memory offsets. */
typedef enum {
    A64_REGISTER_EXTEND_UXTB,
    A64_REGISTER_EXTEND_UXTH,
    A64_REGISTER_EXTEND_UXTW,
    A64_REGISTER_EXTEND_UXTX,
    A64_REGISTER_EXTEND_SXTB,
    A64_REGISTER_EXTEND_SXTH,
    A64_REGISTER_EXTEND_SXTW,
    A64_REGISTER_EXTEND_SXTX
} a64_register_extend_t;

/* Select low source bits, extend, then left shift by amount bits (0..4). */
typedef struct {
    a64_reg_t reg;
    a64_register_extend_t extend;
    uint8_t amount;
} a64_extended_register_t;

/* Retain the unsigned literal and LSL bit count without executing the move. */
typedef struct {
    uint32_t immediate;
    uint8_t shift;
} a64_shifted_immediate_t;

typedef enum {
    A64_SIMD_IMMEDIATE_LSL,
    /* Shift left and fill the vacated low bits with ones. */
    A64_SIMD_IMMEDIATE_MSL,
    /* Each encoded literal bit selects one all-zero or all-one byte. */
    A64_SIMD_IMMEDIATE_BYTE_MASK
} a64_simd_immediate_mode_t;

/* MOVI/MVNI retain the encoded imm8 separately from its assembly modifier.
 * pattern is the expanded, replicated 64-bit value after optional inversion.
 * A 128-bit destination repeats this pattern twice. Width/shift units are bits;
 * BYTE_MASK prints pattern, while LSL/MSL print literal and the modifier.
 */
typedef struct {
    uint8_t literal;
    uint8_t element_width;
    uint8_t shift;
    a64_simd_immediate_mode_t mode;
    bool invert;
    uint64_t pattern;
} a64_simd_modified_immediate_t;

typedef enum {
    /* Values intentionally match the four-bit A64 condition field. */
    A64_CONDITION_EQ = 0x0,
    A64_CONDITION_NE = 0x1,
    A64_CONDITION_CS = 0x2,
    A64_CONDITION_CC = 0x3,
    A64_CONDITION_MI = 0x4,
    A64_CONDITION_PL = 0x5,
    A64_CONDITION_VS = 0x6,
    A64_CONDITION_VC = 0x7,
    A64_CONDITION_HI = 0x8,
    A64_CONDITION_LS = 0x9,
    A64_CONDITION_GE = 0xa,
    A64_CONDITION_LT = 0xb,
    A64_CONDITION_GT = 0xc,
    A64_CONDITION_LE = 0xd,
    A64_CONDITION_AL = 0xe,
    A64_CONDITION_NV = 0xf
} a64_condition_t;

typedef struct {
    /* Signed byte displacement encoded relative to the instruction address. */
    int64_t displacement;
    /* Resolved virtual address used by formatters and control-flow consumers. */
    uint64_t address;
} a64_branch_target_t;

/* A constructed data address, distinct from a control-flow branch target. */
typedef struct {
    /* Signed byte displacement from the instruction or its 4 KiB page base. */
    int64_t displacement;
    /* Resolved virtual address, with addition modulo 2^64. */
    uint64_t address;
} a64_address_t;

typedef enum {
    /* Address is base + offset, with no base-register writeback. */
    A64_MEMORY_OFFSET,
    /* Address is updated before access and written back to the base. */
    A64_MEMORY_PRE_INDEX,
    /* The original base is accessed, then the updated address is written back. */
    A64_MEMORY_POST_INDEX
} a64_memory_mode_t;

typedef enum {
    A64_EXTEND_NONE,
    A64_EXTEND_UXTW,
    A64_EXTEND_LSL,
    A64_EXTEND_SXTW,
    A64_EXTEND_SXTX
} a64_extend_t;

typedef enum {
    A64_MEMORY_OFFSET_IMMEDIATE,
    A64_MEMORY_OFFSET_REGISTER,
    /* Base-only encoding. No offset value is present. */
    A64_MEMORY_OFFSET_NONE
} a64_memory_offset_kind_t;

typedef struct {
    a64_reg_t reg;
    a64_extend_t extend;
    uint8_t shift;
} a64_memory_register_offset_t;

typedef struct {
    a64_memory_offset_kind_t kind;

    union {
        int64_t immediate;
        a64_memory_register_offset_t reg;
    } value;
} a64_memory_offset_t;

typedef struct {
    a64_reg_t base;
    /* Pre/post-index forms read and write the base register. */
    a64_access_t base_access;
    /* An immediate, extended register, or no encoded offset. */
    a64_memory_offset_t offset;
    /* Total data bits transferred: 128 for D pairs, 256 for Q pairs. */
    uint16_t access_width;
    a64_memory_mode_t mode;
} a64_memory_t;

typedef struct {
    a64_operand_kind_t kind;
    a64_access_t access;

    union {
        a64_reg_t reg;
        a64_simd_reg_t simd_reg;
        a64_shifted_register_t shifted_reg;
        a64_extended_register_t extended_reg;
        a64_shifted_immediate_t shifted_imm;
        a64_simd_modified_immediate_t simd_modified_imm;
        int64_t imm;
        uint64_t bitmask;
        a64_branch_target_t branch_target;
        a64_address_t address;
        a64_condition_t condition;
        a64_memory_t memory;
        a64_system_register_t system_reg;
        a64_pstate_field_t pstate_field;
        uint8_t control_reg;
    } value;
} a64_operand_t;

enum {
    A64_ATTR_NONE = 0,
    /* Explicit NZCV writes; this tag does not summarize FP FPSR/exception effects. */
    A64_ATTR_SETS_FLAGS = 1U << 0,
    A64_ATTR_BRANCH = 1U << 1,
    /* Used with BRANCH for conditional control flow, not ordinary selects. */
    A64_ATTR_CONDITIONAL = 1U << 2,
    A64_ATTR_CALL = 1U << 3,
    A64_ATTR_LOAD = 1U << 4,
    A64_ATTR_STORE = 1U << 5,
    A64_ATTR_ACQUIRE = 1U << 6,
    A64_ATTR_RELEASE = 1U << 7,
    /* Exclusive monitor access, independent of acquire/release ordering. */
    A64_ATTR_EXCLUSIVE = 1U << 8
};

typedef struct {
    uint32_t raw;
    uint64_t address;

    a64_opcode_t opcode;
    a64_encoding_t encoding;

    uint8_t operand_count;
    a64_operand_t operands[A64_MAX_OPERANDS];

    uint32_t attributes;
} a64_insn_t;

/**
 * Decode one AArch64 instruction word.
 *
 * Supported encodings are defined in isa/a64/encodings.json and summarized
 * in README.md.
 *
 * @param word Numeric 32-bit instruction word.
 * @param address Instruction byte address used to resolve PC-relative operands.
 * @param insn Caller-owned decoded instruction, written only on success.
 * @param err Optional diagnostic. Unmatched encodings report ERR_UNSUPP.
 *            Invalid operand combinations can report ERR_A64_UNALLOCATED or
 *            ERR_A64_UNPREDICTABLE.
 * @return SUCCESS on a complete decode or FAILURE on error.
 */
int a64_decode(uint32_t word, uint64_t address, a64_insn_t *insn, err_t *err);

/**
 * Print one decoded AArch64 instruction using prototype assembly syntax.
 *
 * This formatter prints GPR and scalar/arranged SIMD registers, shifts, immediates, branches,
 * condition, memory, and system operands stored in a64_insn_t. It does not currently
 * select architectural aliases or preserve encoding-specific spelling such
 * as an immediate's optional shift syntax.
 *
 * @param out Stream that receives the formatted instruction and newline.
 * @param insn Decoded instruction to format.
 * @param err Error object populated on failure; may be NULL.
 * @return SUCCESS on success or FAILURE on error.
 */
int a64_fprint_insn(FILE *out, const a64_insn_t *insn, err_t *err);

/**
 * Print assembly text without a newline so a caller can append an annotation.
 * @param out Borrowed stream.
 * @param insn Borrowed decoded instruction.
 * @param err Optional diagnostic for invalid operands or writes.
 * @return SUCCESS or FAILURE; writes may leave partial output.
 */
int a64_fprint_insn_body(FILE *out, const a64_insn_t *insn, err_t *err);

#endif

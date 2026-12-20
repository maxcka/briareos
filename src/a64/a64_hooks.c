/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

/* Validation and completion hooks referenced by generated AArch64 descriptors. */
#include <stdint.h>

#include "a64/internal/a64.h"

#define WRITEBACK_RT_LSB 0
#define WRITEBACK_RN_LSB 5
#define WRITEBACK_REGISTER_MASK UINT32_C(0x1f)
#define PAIR_RT2_LSB 10
/* Pair mode bits 24:23 are offset=10, pre-index=11, post-index=01. */
#define PAIR_WRITEBACK_BIT (UINT32_C(1) << 23)

/**
 * Join TBZ/TBNZ's split bit number after ordinary operand extraction.
 *
 * b40 at bits 23:19 supplies the low five bits; b5 at bit 31 supplies bit 5
 * and selects W/X register width through the existing sf recipe. The result
 * is a dimensionless bit index, independent of the branch's byte displacement.
 *
 * @param word Matched TBZ/TBNZ word containing b5.
 * @param insn Candidate operands; only the bit index is modified on success.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE with ERR_INTERNAL for inconsistent metadata.
 */
int a64_complete_test_bit(uint32_t word, a64_insn_t *insn, err_t *err) {
    uint8_t width = (word >> 31) != 0 ? 64 : 32;

    if (insn == NULL || insn->operand_count != 3 ||
        insn->operands[0].kind != A64_OPERAND_REGISTER ||
        insn->operands[0].value.reg.width != width ||
        insn->operands[1].kind != A64_OPERAND_IMMEDIATE ||
        insn->operands[1].value.imm < 0 || insn->operands[1].value.imm > 31 ||
        insn->operands[2].kind != A64_OPERAND_BRANCH_TARGET) {
        err_set(err, ERR_INTERNAL, "inconsistent test-bit branch operand recipe");
        return FAILURE;
    }
    insn->operands[1].value.imm |= (int64_t)(word >> 31) << 5;
    return SUCCESS;
}

/**
 * Reject bitfield selectors outside the operation's selected register width.
 *
 * N must equal sf. W forms additionally require immr[5] and imms[5] to be
 * zero. Unlike logical immediates, bitfields permit an all-ones mask bound;
 * they retain the rotate and bound instead of expanding an operand mask.
 *
 * @param word Matched SBFM/BFM/UBFM instruction word.
 * @param insn Decoded candidate, preserved by this validation-only hook.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE with ERR_A64_UNALLOCATED for a reserved word.
 */
int a64_validate_bitfield(uint32_t word, a64_insn_t *insn, err_t *err) {
    uint32_t sf = word >> 31;
    uint32_t n = (word >> 22) & 1U;

    (void)insn;
    if (sf != n || (sf == 0 && (word & UINT32_C(0x00208000)) != 0)) {
        err_set(err, ERR_A64_UNALLOCATED, "bitfield selectors exceed the register width");
        return FAILURE;
    }
    return SUCCESS;
}

/**
 * Reject overlapping base and target registers in load immediate writeback.
 *
 * Rn == Rt with an ordinary register is CONSTRAINED UNPREDICTABLE. This project
 * rejects the encoding instead of selecting an architectural outcome. Number
 * 31 is exempt because Rn means SP while Rt means ZR. The rule spans two fields
 * and is shared by generated W/X LDR and byte/halfword LDRB/LDRH
 * pre/post-index descriptors.
 *
 * @param word Matched LDR/LDRB/LDRH instruction word containing Rn and Rt.
 * @param insn Decoded candidate; this hook does not read or modify it.
 * @param err Error object populated on failure; may be NULL.
 * @return SUCCESS for a permitted combination, or FAILURE with
 *         ERR_A64_UNPREDICTABLE for overlapping ordinary registers.
 */
int a64_validate_ldr_writeback(uint32_t word, a64_insn_t *insn, err_t *err) {
    uint32_t base = (word >> WRITEBACK_RN_LSB) & WRITEBACK_REGISTER_MASK;
    uint32_t target = (word >> WRITEBACK_RT_LSB) & WRITEBACK_REGISTER_MASK;

    (void)insn;
    if (base == target && base != 31) {
        err_set(err, ERR_A64_UNPREDICTABLE,
                "load immediate writeback uses the same base and target register");
        return FAILURE;
    }
    return SUCCESS;
}

/**
 * Reject overlapping base and source registers in store immediate writeback.
 *
 * Arm's WBOVERLAPST constraint applies when writeback uses Rn == Rt != 31.
 * Possible architectural outcomes include storing the original register value
 * or an unknown value. This decoder rejects the combination, consistent with
 * its indexed LDR policy, rather than choosing an execution outcome. Rn=Rt=31
 * is permitted because the address base is SP and the stored source is ZR.
 * The same rule applies to STRB/STRH (local reference pages 770-771/774-775)
 * and STR (immediate), pages 765-766.
 *
 * @param word Matched STR/STRB/STRH instruction word containing Rn and Rt.
 * @param insn Decoded candidate; this hook does not read or modify it.
 * @param err Error object populated on failure; may be NULL.
 * @return SUCCESS for a permitted combination, or FAILURE with
 *         ERR_A64_UNPREDICTABLE for overlapping ordinary registers.
 */
int a64_validate_str_writeback(uint32_t word, a64_insn_t *insn, err_t *err) {
    uint32_t base = (word >> WRITEBACK_RN_LSB) & WRITEBACK_REGISTER_MASK;
    uint32_t source = (word >> WRITEBACK_RT_LSB) & WRITEBACK_REGISTER_MASK;

    (void)insn;
    if (base == source && base != 31) {
        err_set(err, ERR_A64_UNPREDICTABLE,
                "store immediate writeback uses the same base and source register");
        return FAILURE;
    }
    return SUCCESS;
}

/**
 * Reject the reserved upper halfword selectors in 32-bit move-wide forms.
 *
 * sf at bit 31 selects W/X; hw at bits 22:21 selects a 16-bit lane. W forms
 * have only two lanes, so hw[1] must be zero. X forms permit all four lanes.
 *
 * @param word Matched MOVZ/MOVN/MOVK instruction word.
 * @param insn Decoded candidate; this hook does not read or modify it.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE with ERR_A64_UNALLOCATED for a reserved W lane.
 */
int a64_validate_move_wide(uint32_t word, a64_insn_t *insn, err_t *err) {
    (void)insn;
    if ((word & UINT32_C(0x80000000)) == 0 &&
        (word & UINT32_C(0x00400000)) != 0) {
        err_set(err, ERR_A64_UNALLOCATED,
                "32-bit move-wide instruction selects a lane above bit 31");
        return FAILURE;
    }
    return SUCCESS;
}

/**
 * Reject duplicate destinations for a matched SIMD&FP pair load.
 *
 * Local Arm LDP (SIMD&FP) pages 1353–1355 applies LDPOVERLAP to equal V-bank
 * targets. GPR base numbers denote a separate bank, so no WBOVERLAPLD rule
 * from integer LDP is applied. The supported slice uses signed-offset mode.
 *
 * @param word Matched LDP word containing Rt and Rt2.
 * @param insn Candidate instruction; validation never reads or modifies it.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE with ERR_A64_UNPREDICTABLE for equal targets.
 */
int a64_validate_simd_ldp(uint32_t word, a64_insn_t *insn, err_t *err) {
    (void)insn;
    if ((word & WRITEBACK_REGISTER_MASK) ==
        ((word >> PAIR_RT2_LSB) & WRITEBACK_REGISTER_MASK)) {
        err_set(err, ERR_A64_UNPREDICTABLE, "SIMD LDP uses the same register for both targets");
        return FAILURE;
    }
    return SUCCESS;
}

/**
 * Reject constrained-unpredictable integer pair-load register combinations.
 *
 * Arm's LDPOVERLAP rule applies whenever Rt == Rt2, including two XZR targets.
 * WBOVERLAPLD additionally applies when writeback aliases either target with
 * an ordinary base. The project rejects these cases instead of selecting an
 * architectural execution outcome. SP and target XZR remain distinct roles.
 * See the local instruction reference, LDP pages 440–442.
 *
 * @param word Matched LDP word with both targets, base, and addressing mode.
 * @param insn Decoded candidate; this hook does not read or modify it.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE with ERR_A64_UNPREDICTABLE for an overlap.
 */
int a64_validate_ldp(uint32_t word, a64_insn_t *insn, err_t *err) {
    uint32_t first = (word >> WRITEBACK_RT_LSB) & WRITEBACK_REGISTER_MASK;
    uint32_t second = (word >> PAIR_RT2_LSB) & WRITEBACK_REGISTER_MASK;
    uint32_t base = (word >> WRITEBACK_RN_LSB) & WRITEBACK_REGISTER_MASK;

    (void)insn;
    if (first == second) {
        err_set(err, ERR_A64_UNPREDICTABLE,
                "LDP uses the same register for both targets");
        return FAILURE;
    }
    if ((word & PAIR_WRITEBACK_BIT) != 0 && base != 31 &&
        (base == first || base == second)) {
        err_set(err, ERR_A64_UNPREDICTABLE,
                "LDP writeback base overlaps a target register");
        return FAILURE;
    }
    return SUCCESS;
}

/**
 * Reject constrained-unpredictable integer pair-store writeback overlap.
 *
 * WBOVERLAPST applies when an ordinary base aliases either source during
 * writeback. Equal sources are valid, and offset mode permits base/source
 * overlap. Base SP never aliases a source XZR. See the local instruction
 * reference, STP pages 762–764.
 *
 * @param word Matched STP word with both sources, base, and addressing mode.
 * @param insn Decoded candidate; this hook does not read or modify it.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE with ERR_A64_UNPREDICTABLE for writeback overlap.
 */
int a64_validate_stp(uint32_t word, a64_insn_t *insn, err_t *err) {
    uint32_t first = (word >> WRITEBACK_RT_LSB) & WRITEBACK_REGISTER_MASK;
    uint32_t second = (word >> PAIR_RT2_LSB) & WRITEBACK_REGISTER_MASK;
    uint32_t base = (word >> WRITEBACK_RN_LSB) & WRITEBACK_REGISTER_MASK;

    (void)insn;
    if ((word & PAIR_WRITEBACK_BIT) != 0 && base != 31 &&
        (base == first || base == second)) {
        err_set(err, ERR_A64_UNPREDICTABLE,
                "STP writeback base overlaps a source register");
        return FAILURE;
    }
    return SUCCESS;
}

/**
 * Drop acquire ordering when LDAXR discards the load into WZR.
 *
 * The access still sets the exclusive monitor. The register recipe has
 * already resolved Rt=31 to the zero register.
 *
 * @param word Raw instruction word, unused.
 * @param insn Decoded LDAXR whose attributes may be updated.
 * @param err Optional error output, unused.
 * @return SUCCESS with the final attributes.
 */
int a64_complete_ldaxr(uint32_t word, a64_insn_t *insn, err_t *err) {
    (void)word;
    (void)err;
    if (insn->operands[0].value.reg.kind == A64_REG_ZERO)
        insn->attributes &= ~A64_ATTR_ACQUIRE;
    return SUCCESS;
}

/**
 * Reject an STXR status register that aliases the source or ordinary base.
 *
 * Arm constrains Rs==Rt even when both are WZR. Rs==Rn is constrained for
 * an ordinary GPR base, while SP and WZR are distinct registers.
 *
 * @param word Raw instruction word, unused.
 * @param insn Decoded STXR with its operands in assembly order.
 * @param err Optional error output for a constrained overlap.
 * @return SUCCESS or FAILURE with ERR_A64_UNPREDICTABLE.
 */
int a64_validate_stxr(uint32_t word, a64_insn_t *insn, err_t *err) {
    (void)word;
    const a64_reg_t *status = &insn->operands[0].value.reg;
    const a64_reg_t *source = &insn->operands[1].value.reg;
    const a64_reg_t *base = &insn->operands[2].value.memory.base;
    if (status->number == source->number ||
        (base->kind == A64_REG_GENERAL && status->number == base->number)) {
        err_set(err, ERR_A64_UNPREDICTABLE, "STXR status register overlaps the source or base");
        return FAILURE;
    }
    return SUCCESS;
}

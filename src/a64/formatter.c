/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Renders a decoded AArch64 instruction and its typed operands as prototype
 * assembly text without participating in instruction decoding.
 */

#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "a64/internal/a64.h"

/**
 * Map a normalized opcode to its base assembly mnemonic.
 *
 * @param opcode Public operation ID from a decoded or caller-built instruction.
 * @return A static string literal, or NULL for an unsupported/invalid ID.
 */
static const char *opcode_name(a64_opcode_t opcode) {
    switch (opcode) {
        case A64_OPCODE_ADD:
            return "add";
        case A64_OPCODE_ADDS:
            return "adds";
        case A64_OPCODE_SUB:
            return "sub";
        case A64_OPCODE_SUBS:
            return "subs";
        case A64_OPCODE_B:
            return "b";
        case A64_OPCODE_BL:
            return "bl";
        case A64_OPCODE_BR:
            return "br";
        case A64_OPCODE_BLR:
            return "blr";
        case A64_OPCODE_RET:
            return "ret";
        case A64_OPCODE_ERET:
            return "eret";
        case A64_OPCODE_UDF:
            return "udf";
        case A64_OPCODE_SMC:
            return "smc";
        case A64_OPCODE_ADR:
            return "adr";
        case A64_OPCODE_ADRP:
            return "adrp";
        case A64_OPCODE_MOVZ:
            return "movz";
        case A64_OPCODE_MOVN:
            return "movn";
        case A64_OPCODE_MOVK:
            return "movk";
        case A64_OPCODE_LDP:
            return "ldp";
        case A64_OPCODE_STP:
            return "stp";
        case A64_OPCODE_NOP:
            return "nop";
        case A64_OPCODE_MRS:
            return "mrs";
        case A64_OPCODE_MSR:
            return "msr";
        case A64_OPCODE_DSB:
            return "dsb";
        case A64_OPCODE_ISB:
            return "isb";
        case A64_OPCODE_HINT:
            return "hint";
        case A64_OPCODE_SYS:
            return "sys";
        case A64_OPCODE_AND:
            return "and";
        case A64_OPCODE_ORR:
            return "orr";
        case A64_OPCODE_EOR:
            return "eor";
        case A64_OPCODE_ANDS:
            return "ands";
        case A64_OPCODE_BIC:
            return "bic";
        case A64_OPCODE_ORN:
            return "orn";
        case A64_OPCODE_EON:
            return "eon";
        case A64_OPCODE_BICS:
            return "bics";
        case A64_OPCODE_SBFM:
            return "sbfm";
        case A64_OPCODE_BFM:
            return "bfm";
        case A64_OPCODE_UBFM:
            return "ubfm";
        case A64_OPCODE_TBZ:
            return "tbz";
        case A64_OPCODE_TBNZ:
            return "tbnz";
        case A64_OPCODE_CSEL:
            return "csel";
        case A64_OPCODE_CSINC:
            return "csinc";
        case A64_OPCODE_CSINV:
            return "csinv";
        case A64_OPCODE_CCMP:
            return "ccmp";
        case A64_OPCODE_CCMN:
            return "ccmn";
        case A64_OPCODE_UMADDL:
            return "umaddl";
        case A64_OPCODE_SMADDL:
            return "smaddl";
        case A64_OPCODE_UMULH:
            return "umulh";
        case A64_OPCODE_SDIV:
            return "sdiv";
        case A64_OPCODE_UDIV:
            return "udiv";
        case A64_OPCODE_LSLV:
            return "lslv";
        case A64_OPCODE_LSRV:
            return "lsrv";
        case A64_OPCODE_CLZ:
            return "clz";
        case A64_OPCODE_RBIT:
            return "rbit";
        case A64_OPCODE_MADD:
            return "madd";
        case A64_OPCODE_MSUB:
            return "msub";
        case A64_OPCODE_LDRSW:
            return "ldrsw";
        case A64_OPCODE_FADD:
            return "fadd";
        case A64_OPCODE_FMUL:
            return "fmul";
        case A64_OPCODE_SCVTF:
            return "scvtf";
        case A64_OPCODE_UCVTF:
            return "ucvtf";
        case A64_OPCODE_FCVTZS:
            return "fcvtzs";
        case A64_OPCODE_FMOV:
            return "fmov";
        case A64_OPCODE_ADDV:
            return "addv";
        case A64_OPCODE_ADDP:
            return "addp";
        case A64_OPCODE_SSHLL:
            return "sshll";
        case A64_OPCODE_SSHLL2:
            return "sshll2";
        case A64_OPCODE_USHLL:
            return "ushll";
        case A64_OPCODE_USHLL2:
            return "ushll2";
        case A64_OPCODE_UADDW:
            return "uaddw";
        case A64_OPCODE_UADDW2:
            return "uaddw2";
        case A64_OPCODE_MOVI:
            return "movi";
        case A64_OPCODE_MVNI:
            return "mvni";
        case A64_OPCODE_LDR:
            return "ldr";
        case A64_OPCODE_STR:
            return "str";
        case A64_OPCODE_LDAXR:
            return "ldaxr";
        case A64_OPCODE_STXR:
            return "stxr";
        case A64_OPCODE_STLR:
            return "stlr";
        case A64_OPCODE_LDRB:
            return "ldrb";
        case A64_OPCODE_STRB:
            return "strb";
        case A64_OPCODE_LDRH:
            return "ldrh";
        case A64_OPCODE_STRH:
            return "strh";
        case A64_OPCODE_LDUR:
            return "ldur";
        case A64_OPCODE_STUR:
            return "stur";
        case A64_OPCODE_CBZ:
            return "cbz";
        case A64_OPCODE_CBNZ:
            return "cbnz";
        default:
            return NULL;
    }
}

/**
 * Map the encoded four-bit condition value to its assembly suffix.
 */
static const char *condition_name(a64_condition_t condition) {
    static const char *const names[] = {
        "eq", "ne", "cs", "cc", "mi", "pl", "vs", "vc",
        "hi", "ls", "ge", "lt", "gt", "le", "al", "nv"
    };

    if ((unsigned int)condition >= sizeof(names) / sizeof(names[0]))
        return NULL;

    return names[condition];
}

/**
 * Print a general, stack-pointer, or zero-register operand at its decoded width.
 */
static int fprint_register(FILE *out, const a64_reg_t *reg, err_t *err) {
    const char *width_prefix;

    if (reg->width == 64) {
        width_prefix = "x";
    } else if (reg->width == 32) {
        width_prefix = "w";
    } else {
        err_set(err, ERR_BAD_INPUT, "invalid A64 register width %u",
                reg->width);
        return FAILURE;
    }

    switch (reg->kind) {
        case A64_REG_GENERAL:
            /* Encoded register 31 must already have been classified as SP/ZR. */
            if (reg->number > 30) {
                err_set(err, ERR_BAD_INPUT,
                        "invalid A64 general register number %u", reg->number);
                return FAILURE;
            }
            if (fprintf(out, "%s%u", width_prefix, reg->number) < 0)
                goto io_error;
            return SUCCESS;

        case A64_REG_SP:
            if (fputs(reg->width == 64 ? "sp" : "wsp", out) == EOF)
                goto io_error;
            return SUCCESS;

        case A64_REG_ZERO:
            if (fputs(reg->width == 64 ? "xzr" : "wzr", out) == EOF)
                goto io_error;
            return SUCCESS;

        default:
            err_set(err, ERR_BAD_INPUT, "invalid A64 register kind %d",
                    reg->kind);
            return FAILURE;
    }

io_error:
    errno_set(err, ERR_IO, "failed to print A64 register");
    return FAILURE;
}

/**
 * Print a normalized signed immediate in hexadecimal assembly syntax.
 */
static int fprint_immediate(FILE *out, int64_t immediate, err_t *err) {
    uint64_t magnitude;

    if (immediate < 0) {
        /* Unsigned subtraction also handles INT64_MIN without signed overflow. */
        magnitude = UINT64_C(0) - (uint64_t)immediate;
        if (fprintf(out, "#-0x%" PRIx64, magnitude) < 0)
            goto io_error;
    } else if (fprintf(out, "#0x%" PRIx64, (uint64_t)immediate) < 0) {
        goto io_error;
    }

    return SUCCESS;

io_error:
    errno_set(err, ERR_IO, "failed to print A64 immediate");
    return FAILURE;
}

/**
 * Print a scalar or arranged-vector view of one SIMD register.
 *
 * @param out Caller-owned stream; may contain partial output on I/O failure.
 * @param reg Register number, widths in bits, and explicit arrangement.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE for inconsistent fields or stream failure.
 */
static int fprint_simd_register(FILE *out, const a64_simd_reg_t *reg, err_t *err) {
    if (reg->number > 31 || !a64_simd_shape_valid(reg->view, reg->width, reg->element_width) ||
        reg->lane_count != reg->width / reg->element_width) {
        err_set(err, ERR_BAD_INPUT, "invalid A64 SIMD register operand");
        return FAILURE;
    }
    char name;
    switch (reg->element_width) {
        case 8: name = 'b'; break;
        case 16: name = 'h'; break;
        case 32: name = 's'; break;
        case 64: name = 'd'; break;
        default: name = 'q'; break; // The validated remaining scalar view is 128 bits.
    }
    int result;
    if (reg->view == A64_SIMD_SCALAR)
        result = fprintf(out, "%c%u", name, reg->number);
    else
        result = fprintf(out, "v%u.%u%c", reg->number, reg->lane_count, name);
    if (result < 0) {
        errno_set(err, ERR_IO, "failed to print SIMD register");
        return FAILURE;
    }
    return SUCCESS;
}

/**
 * Print a source register and its shift, omitting the default LSL #0 suffix.
 *
 * @param out Destination stream.
 * @param shifted Decoded register with a shift amount measured in bits.
 * @param err Error object populated on failure; may be NULL.
 * @return SUCCESS, or FAILURE for an invalid operand or stream error.
 */
static int fprint_shifted_register(FILE *out,
                                   const a64_shifted_register_t *shifted,
                                   err_t *err) {
    static const char *const names[] = {"lsl", "lsr", "asr", "ror"};

    if ((unsigned int)shifted->shift >= sizeof(names) / sizeof(names[0]) ||
        shifted->amount >= shifted->reg.width) {
        err_set(err, ERR_BAD_INPUT, "invalid A64 shifted-register operand");
        return FAILURE;
    }
    if (fprint_register(out, &shifted->reg, err) != SUCCESS)
        return FAILURE;
    if (shifted->shift == A64_SHIFT_LSL && shifted->amount == 0)
        return SUCCESS;
    if (fprintf(out, ", %s #%u", names[shifted->shift], shifted->amount) < 0) {
        errno_set(err, ERR_IO, "failed to print A64 register shift");
        return FAILURE;
    }
    return SUCCESS;
}

/**
 * Print an arithmetic source extension and its following left shift.
 *
 * @param out Caller-owned destination stream.
 * @param extended Source register, fixed extension, and shift count in bits.
 * @param prefer_lsl Use the architectural same-width SP-context LSL spelling.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE for invalid operands or partial stream output.
 */
static int fprint_extended_register(FILE *out, const a64_extended_register_t *extended,
                                    bool prefer_lsl, err_t *err) {
    static const char *const names[] = {"uxtb", "uxth", "uxtw", "uxtx",
                                        "sxtb", "sxth", "sxtw", "sxtx"};
    if ((unsigned int)extended->extend >= sizeof(names) / sizeof(names[0]) ||
        extended->amount > 4 || extended->reg.kind == A64_REG_SP) {
        err_set(err, ERR_BAD_INPUT, "invalid arithmetic extended-register operand");
        return FAILURE;
    }
    if (fprint_register(out, &extended->reg, err) != SUCCESS)
        return FAILURE;
    if (prefer_lsl && extended->amount == 0)
        return SUCCESS;
    if (fprintf(out, ", %s", prefer_lsl ? "lsl" : names[extended->extend]) < 0 ||
        (extended->amount != 0 && fprintf(out, " #%u", extended->amount) < 0)) {
        errno_set(err, ERR_IO, "failed to print extended-register operand");
        return FAILURE;
    }
    return SUCCESS;
}

/**
 * Print an unsigned literal followed by a nonzero LSL bit count.
 *
 * @param out Caller-owned destination stream.
 * @param immediate Literal and shift in bits; never modified or evaluated.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE for invalid data or a stream error. Output may
 *         contain a partial operand on an I/O failure.
 */
static int fprint_shifted_immediate(FILE *out,
                                    const a64_shifted_immediate_t *immediate,
                                    err_t *err) {
    if (immediate->shift > 63) {
        err_set(err, ERR_BAD_INPUT, "invalid A64 immediate shift %u", immediate->shift);
        return FAILURE;
    }
    if (fprintf(out, "#0x%" PRIx32, immediate->immediate) < 0 ||
        (immediate->shift != 0 && fprintf(out, ", lsl #%u", immediate->shift) < 0)) {
        errno_set(err, ERR_IO, "failed to print A64 shifted immediate");
        return FAILURE;
    }
    return SUCCESS;
}

/**
 * Print a SIMD immediate's base spelling after validating its derived pattern.
 *
 * @param out Caller-owned destination stream.
 * @param immediate Literal/modifier/pattern, never modified.
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE with ERR_BAD_INPUT or ERR_IO; I/O may be partial.
 */
static int fprint_simd_immediate(FILE *out,
                                 const a64_simd_modified_immediate_t *immediate,
                                 err_t *err) {
    uint64_t pattern;
    if (a64_expand_simd_immediate(immediate, &pattern, err) != SUCCESS)
        return FAILURE;
    if (pattern != immediate->pattern) {
        err_set(err, ERR_BAD_INPUT, "inconsistent A64 SIMD immediate pattern");
        return FAILURE;
    }
    uint64_t literal = immediate->mode == A64_SIMD_IMMEDIATE_BYTE_MASK ?
                       pattern : immediate->literal;
    if (fprintf(out, "#0x%" PRIx64, literal) < 0 ||
        (immediate->shift != 0 && fprintf(out, ", %s #%u",
            immediate->mode == A64_SIMD_IMMEDIATE_MSL ? "msl" : "lsl",
            immediate->shift) < 0)) {
        errno_set(err, ERR_IO, "failed to print A64 SIMD modified immediate");
        return FAILURE;
    }
    return SUCCESS;
}

/**
 * Print a resolved virtual address in hexadecimal without an immediate prefix.
 *
 * @param out Caller-owned destination stream.
 * @param address Resolved branch target or constructed data address in bytes.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE for a stream error, possibly after partial output.
 */
static int fprint_address(FILE *out, uint64_t address, err_t *err) {
    if (fprintf(out, "0x%" PRIx64, address) < 0) {
        errno_set(err, ERR_IO, "failed to print A64 address");
        return FAILURE;
    }

    return SUCCESS;
}

/**
 * Print a condition name when it appears as an ordinary operand.
 */
static int fprint_condition(FILE *out, a64_condition_t condition,
                            err_t *err) {
    const char *name = condition_name(condition);

    if (name == NULL) {
        err_set(err, ERR_BAD_INPUT, "invalid A64 condition %d", condition);
        return FAILURE;
    }

    if (fputs(name, out) == EOF) {
        errno_set(err, ERR_IO, "failed to print A64 condition");
        return FAILURE;
    }

    return SUCCESS;
}

/**
 * Map a register-offset extension to its assembly spelling.
 */
static const char *extend_name(a64_extend_t extend) {
    switch (extend) {
        case A64_EXTEND_UXTW:
            return "uxtw";
        case A64_EXTEND_LSL:
            return "lsl";
        case A64_EXTEND_SXTW:
            return "sxtw";
        case A64_EXTEND_SXTX:
            return "sxtx";
        default:
            return NULL;
    }
}

/**
 * Print either an immediate address offset or an extended register offset.
 */
static int fprint_memory_offset(FILE *out,
                                const a64_memory_offset_t *offset,
                                err_t *err) {
    const char *extend;

    if (offset->kind == A64_MEMORY_OFFSET_IMMEDIATE) {
        return fprint_immediate(out, offset->value.immediate, err);
    }

    if (offset->kind != A64_MEMORY_OFFSET_REGISTER) {
        err_set(err, ERR_BAD_INPUT, "invalid A64 memory-offset kind %d",
                offset->kind);
        return FAILURE;
    }

    if (fprint_register(out, &offset->value.reg.reg, err) != SUCCESS)
        return FAILURE;

    /* LSL #0 is the omitted default spelling for an Xm register offset. */
    if (offset->value.reg.extend == A64_EXTEND_LSL &&
        offset->value.reg.shift == 0) {
        return SUCCESS;
    }

    extend = extend_name(offset->value.reg.extend);
    if (extend == NULL) {
        err_set(err, ERR_BAD_INPUT, "invalid A64 memory-offset extend %d",
                offset->value.reg.extend);
        return FAILURE;
    }

    if (fprintf(out, ", %s", extend) < 0)
        goto io_error;
    if (offset->value.reg.shift != 0 &&
        fprintf(out, " #%u", offset->value.reg.shift) < 0) {
        goto io_error;
    }

    return SUCCESS;

io_error:
    errno_set(err, ERR_IO, "failed to print A64 memory offset");
    return FAILURE;
}

/**
 * Print offset, pre-index, or post-index memory syntax from normalized fields.
 */
static int fprint_memory(FILE *out, const a64_memory_t *memory, err_t *err) {
    bool print_inside;

    if (memory->mode != A64_MEMORY_OFFSET &&
        memory->mode != A64_MEMORY_PRE_INDEX &&
        memory->mode != A64_MEMORY_POST_INDEX) {
        err_set(err, ERR_BAD_INPUT, "invalid A64 memory addressing mode %d",
                memory->mode);
        return FAILURE;
    }
    if (memory->offset.kind != A64_MEMORY_OFFSET_IMMEDIATE &&
        memory->offset.kind != A64_MEMORY_OFFSET_REGISTER &&
        memory->offset.kind != A64_MEMORY_OFFSET_NONE) {
        err_set(err, ERR_BAD_INPUT, "invalid A64 memory-offset kind %d",
                memory->offset.kind);
        return FAILURE;
    }
    if ((memory->mode == A64_MEMORY_OFFSET &&
         memory->base_access != A64_ACCESS_READ) ||
        (memory->mode != A64_MEMORY_OFFSET &&
         memory->base_access != A64_ACCESS_READ_WRITE)) {
        err_set(err, ERR_BAD_INPUT,
                "A64 memory mode and base access disagree");
        return FAILURE;
    }
    if (memory->mode != A64_MEMORY_OFFSET &&
        memory->offset.kind != A64_MEMORY_OFFSET_IMMEDIATE) {
        err_set(err, ERR_BAD_INPUT,
                "indexed A64 memory mode requires an immediate offset");
        return FAILURE;
    }

    if (fputc('[', out) == EOF)
        goto io_error;
    if (fprint_register(out, &memory->base, err) != SUCCESS)
        return FAILURE;

    print_inside = memory->mode == A64_MEMORY_PRE_INDEX ||
                   memory->offset.kind == A64_MEMORY_OFFSET_REGISTER ||
                   (memory->offset.kind == A64_MEMORY_OFFSET_IMMEDIATE &&
                    memory->offset.value.immediate != 0);
    if (memory->mode != A64_MEMORY_POST_INDEX && print_inside) {
        if (fputs(", ", out) == EOF)
            goto io_error;
        if (fprint_memory_offset(out, &memory->offset, err) != SUCCESS)
            return FAILURE;
    }

    if (fputc(']', out) == EOF)
        goto io_error;

    if (memory->mode == A64_MEMORY_PRE_INDEX) {
        if (fputc('!', out) == EOF)
            goto io_error;
    } else if (memory->mode == A64_MEMORY_POST_INDEX) {
        if (fputs(", ", out) == EOF)
            goto io_error;
        if (fprint_memory_offset(out, &memory->offset, err) != SUCCESS)
            return FAILURE;
    }

    return SUCCESS;

io_error:
    errno_set(err, ERR_IO, "failed to print A64 memory operand");
    return FAILURE;
}

/**
 * Print the destination field of an immediate MSR.
 *
 * @param out Destination stream.
 * @param field PSTATE operation selected by the instruction.
 * @param err Optional error output for an invalid field or a stream failure.
 * @return SUCCESS or FAILURE, possibly after a partial write.
 */
static int fprint_pstate_field(FILE *out, a64_pstate_field_t field, err_t *err) {
    const char *name;
    switch (field) {
        case A64_PSTATE_SPSEL: name = "spsel"; break;
        case A64_PSTATE_DAIFCLR: name = "daifclr"; break;
        default:
            err_set(err, ERR_BAD_INPUT, "invalid A64 PSTATE field");
            return FAILURE;
    }
    if (fputs(name, out) == EOF) {
        errno_set(err, ERR_IO, "failed to print A64 PSTATE field");
        return FAILURE;
    }
    return SUCCESS;
}

/**
 * Dispatch formatting according to the public operand's kind tag.
 *
 * @param out Destination stream.
 * @param operand Typed operand to render, including any nested modifier.
 * @param prefer_lsl Preferred same-width SP-context arithmetic extension spelling.
 * @param err Error object populated on failure; may be NULL.
 * @return SUCCESS, or FAILURE for invalid operand data or a stream error.
 */
static int fprint_operand(FILE *out, const a64_operand_t *operand,
                          bool prefer_lsl, err_t *err) {
    switch (operand->kind) {
        case A64_OPERAND_CONTROL_REGISTER:
            if (operand->value.control_reg > 15) {
                err_set(err, ERR_BAD_INPUT, "invalid A64 control-register selector");
                return FAILURE;
            }
            if (fprintf(out, "C%u", (unsigned)operand->value.control_reg) < 0) {
                errno_set(err, ERR_IO, "failed to print A64 control-register selector");
                return FAILURE;
            }
            return SUCCESS;

        case A64_OPERAND_SYSTEM_REGISTER:
            return a64_fprint_system_register_name(out, &operand->value.system_reg, err);
        case A64_OPERAND_PSTATE_FIELD:
            return fprint_pstate_field(out, operand->value.pstate_field, err);
        case A64_OPERAND_SIMD_MODIFIED_IMMEDIATE:
            return fprint_simd_immediate(out, &operand->value.simd_modified_imm, err);
        case A64_OPERAND_SIMD_REGISTER:
            return fprint_simd_register(out, &operand->value.simd_reg, err);
        case A64_OPERAND_REGISTER:
            return fprint_register(out, &operand->value.reg, err);
        case A64_OPERAND_SHIFTED_REGISTER:
            return fprint_shifted_register(out, &operand->value.shifted_reg, err);
        case A64_OPERAND_EXTENDED_REGISTER:
            return fprint_extended_register(out, &operand->value.extended_reg, prefer_lsl, err);
        case A64_OPERAND_IMMEDIATE:
            return fprint_immediate(out, operand->value.imm, err);
        case A64_OPERAND_BITMASK_IMMEDIATE:
            if (fprintf(out, "#0x%" PRIx64, operand->value.bitmask) < 0) {
                errno_set(err, ERR_IO, "failed to print A64 unsigned bitmask");
                return FAILURE;
            }
            return SUCCESS;
        case A64_OPERAND_SHIFTED_IMMEDIATE:
            return fprint_shifted_immediate(out, &operand->value.shifted_imm, err);
        case A64_OPERAND_BRANCH_TARGET:
            return fprint_address(out, operand->value.branch_target.address, err);
        case A64_OPERAND_ADDRESS:
            return fprint_address(out, operand->value.address.address, err);
        case A64_OPERAND_CONDITION:
            return fprint_condition(out, operand->value.condition, err);
        case A64_OPERAND_MEMORY:
            return fprint_memory(out, &operand->value.memory, err);
        default:
            err_set(err, ERR_BAD_INPUT, "invalid A64 operand kind %d",
                    operand->kind);
            return FAILURE;
    }
}

/**
 * Select preferred LSL spelling for the same-width unsigned arithmetic extend.
 *
 * @param insn Decoded or caller-built instruction, read-only.
 * @param index Operand being formatted.
 * @return true only for the extended ADD/SUB source with a matching SP context.
 */
static bool prefers_extended_lsl(const a64_insn_t *insn, size_t index) {
    if (index != 2 || insn->operand_count != 3 ||
        (insn->opcode != A64_OPCODE_ADD && insn->opcode != A64_OPCODE_ADDS &&
         insn->opcode != A64_OPCODE_SUB && insn->opcode != A64_OPCODE_SUBS) ||
        insn->operands[0].kind != A64_OPERAND_REGISTER ||
        insn->operands[1].kind != A64_OPERAND_REGISTER ||
        insn->operands[2].kind != A64_OPERAND_EXTENDED_REGISTER)
        return false;
    const a64_reg_t *destination = &insn->operands[0].value.reg;
    const a64_reg_t *first = &insn->operands[1].value.reg;
    a64_register_extend_t extend = insn->operands[2].value.extended_reg.extend;
    return (destination->kind == A64_REG_SP || first->kind == A64_REG_SP) &&
           ((destination->width == 32 && extend == A64_REGISTER_EXTEND_UXTW) ||
            (destination->width == 64 && extend == A64_REGISTER_EXTEND_UXTX));
}

/**
 * Print a barrier with its architecture option spelling.
 *
 * ISB's default option, SY, is implicit in assembly and retained as 15 in
 * the structured record. DSB spells the option explicitly.
 *
 * @param out Destination stream for the complete instruction and newline.
 * @param insn Borrowed decoded ISB or DSB instruction with one CRm operand.
 * @param err Optional error output for invalid options or a stream failure.
 * @return SUCCESS or FAILURE, possibly after a partial write.
 */
static int fprint_barrier(FILE *out, const a64_insn_t *insn, err_t *err) {
    const a64_operand_t *option = &insn->operands[0];
    if (insn->operand_count != 1 || option->kind != A64_OPERAND_IMMEDIATE) {
        err_set(err, ERR_BAD_INPUT, "A64 barrier requires one immediate option");
        return FAILURE;
    }

    const char *text;
    if (option->value.imm == 15)
        text = insn->opcode == A64_OPCODE_ISB ? "isb" : "dsb sy";
    else if (insn->opcode == A64_OPCODE_DSB && option->value.imm == 11)
        text = "dsb ish";
    else {
        err_set(err, ERR_BAD_INPUT, "invalid A64 barrier option");
        return FAILURE;
    }
    if (fputs(text, out) == EOF) {
        errno_set(err, ERR_IO, "failed to print A64 barrier");
        return FAILURE;
    }
    return SUCCESS;
}

/**
 * Check SYS operand roles and omit its default XZR source from the text.
 *
 * @param insn Borrowed SYS instruction with the four selectors and encoded Xt.
 * @param count Number of operands to print, written on success.
 * @param err Optional error output for invalid operands.
 * @return SUCCESS or FAILURE with ERR_BAD_INPUT.
 */
static int sys_display_operand_count(const a64_insn_t *insn, size_t *count, err_t *err) {
    const a64_operand_t *op = insn->operands;
    if (insn->operand_count != 5 || op[0].kind != A64_OPERAND_IMMEDIATE ||
        op[0].value.imm < 0 || op[0].value.imm > 7 ||
        op[1].kind != A64_OPERAND_CONTROL_REGISTER || op[2].kind != A64_OPERAND_CONTROL_REGISTER ||
        op[3].kind != A64_OPERAND_IMMEDIATE || op[3].value.imm < 0 || op[3].value.imm > 7 ||
        op[4].kind != A64_OPERAND_REGISTER) {
        err_set(err, ERR_BAD_INPUT, "invalid A64 SYS operands");
        return FAILURE;
    }
    const a64_reg_t *reg = &op[4].value.reg;
    if (reg->width != 64 ||
        !((reg->kind == A64_REG_GENERAL && reg->number <= 30) ||
          (reg->kind == A64_REG_ZERO && reg->number == 31))) {
        err_set(err, ERR_BAD_INPUT, "invalid source register for A64 SYS");
        return FAILURE;
    }
    *count = reg->kind == A64_REG_ZERO ? 4 : 5;
    return SUCCESS;
}

/**
 * Print the assembly body of one decoded instruction.
 *
 * B.cond spells its condition in the mnemonic. RET omits the default X30
 * source in text. ISB and SYS also omit default operands in text. Each default
 * stays in the structured instruction.
 *
 * @param out Caller-owned output stream; never closed by this function.
 * @param insn Decoded instruction or caller-built equivalent; never modified.
 * @param err Optional error object populated on failure.
 * @return SUCCESS, or FAILURE for invalid data or a stream error. The stream
 *         may already contain a partial instruction on failure.
 */
int a64_fprint_insn_body(FILE *out, const a64_insn_t *insn, err_t *err) {
    const char *name;
    const char *condition;
    size_t i;
    size_t operand_count;

    if (out == NULL || insn == NULL) {
        err_set(err, ERR_BAD_INPUT,
                "output stream and decoded A64 instruction are required");
        return FAILURE;
    }

    if (insn->operand_count > A64_MAX_OPERANDS) {
        err_set(err, ERR_BAD_INPUT, "invalid A64 operand count %u",
                insn->operand_count);
        return FAILURE;
    }

    name = opcode_name(insn->opcode);
    if (name == NULL) {
        err_set(err, ERR_BAD_INPUT, "invalid A64 opcode %d", insn->opcode);
        return FAILURE;
    }

    if ((insn->opcode == A64_OPCODE_NOP || insn->opcode == A64_OPCODE_ERET) &&
        insn->operand_count != 0) {
        err_set(err, ERR_BAD_INPUT, "%s does not accept operands",
                insn->opcode == A64_OPCODE_NOP ? "NOP" : "ERET");
        return FAILURE;
    }
    if (insn->opcode == A64_OPCODE_ISB || insn->opcode == A64_OPCODE_DSB)
        return fprint_barrier(out, insn, err);

    /* B.cond stores its condition as an operand but spells it in the mnemonic. */
    if (insn->encoding == A64_ENCODING_B_CONDITIONAL) {
        if (insn->operand_count != 2 ||
            insn->operands[0].kind != A64_OPERAND_BRANCH_TARGET ||
            insn->operands[1].kind != A64_OPERAND_CONDITION) {
            err_set(err, ERR_BAD_INPUT,
                    "invalid operands for A64 conditional branch");
            return FAILURE;
        }

        condition = condition_name(insn->operands[1].value.condition);
        if (condition == NULL) {
            err_set(err, ERR_BAD_INPUT, "invalid A64 condition %d",
                    insn->operands[1].value.condition);
            return FAILURE;
        }

        if (fprintf(out, "%s.%s ", name, condition) < 0)
            goto io_error;
        if (fprint_address(
                out, insn->operands[0].value.branch_target.address, err) != SUCCESS) {
            return FAILURE;
        }
        return SUCCESS;
    }

    operand_count = insn->operand_count;
    if (insn->opcode == A64_OPCODE_RET) {
        const a64_reg_t *reg = &insn->operands[0].value.reg;

        if (operand_count != 1 ||
            insn->operands[0].kind != A64_OPERAND_REGISTER ||
            reg->width != 64 ||
            !((reg->kind == A64_REG_GENERAL && reg->number <= 30) ||
              (reg->kind == A64_REG_ZERO && reg->number == 31))) {
            err_set(err, ERR_BAD_INPUT, "invalid source register for A64 RET");
            return FAILURE;
        }
        if (reg->kind == A64_REG_GENERAL && reg->number == 30)
            operand_count = 0;
    }
    if (insn->opcode == A64_OPCODE_SYS && sys_display_operand_count(insn, &operand_count, err) != SUCCESS)
        return FAILURE;

    if (fputs(name, out) == EOF)
        goto io_error;

    for (i = 0; i < operand_count; i++) {
        if (fputs(i == 0 ? " " : ", ", out) == EOF)
            goto io_error;
        if (fprint_operand(out, &insn->operands[i], prefers_extended_lsl(insn, i), err) != SUCCESS) {
            err_ctx(err, "formatting operand %zu for A64 opcode %s", i,
                    name);
            return FAILURE;
        }
    }

    return SUCCESS;

io_error:
    errno_set(err, ERR_IO, "failed to print A64 instruction");
    return FAILURE;
}

/**
 * Print one decoded instruction as a complete output line.
 * @param out Borrowed stream.
 * @param insn Borrowed decoded instruction.
 * @param err Optional diagnostic for invalid operands or writes.
 * @return SUCCESS or FAILURE; writes may leave partial output.
 */
int a64_fprint_insn(FILE *out, const a64_insn_t *insn, err_t *err) {
    if (a64_fprint_insn_body(out, insn, err) != SUCCESS)
        return FAILURE;
    if (fputc('\n', out) == EOF) {
        errno_set(err, ERR_IO, "failed to print A64 instruction");
        return FAILURE;
    }
    return SUCCESS;
}

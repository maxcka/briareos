/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file flow.c
 * Tell the CFG builder where execution can go after one decoded instruction.
 *
 * For example, b.eq 0x1020 at 0x1000 can go to 0x1020 if the branch is taken
 * or to 0x1004 (the next instruction) otherwise. A call also records where
 * execution can resume if the called function returns.
 *
 * For ret x7, the destination comes from X7. The classifier records X7
 * because the address depends on the register's value when the code runs.
 * For eret, the destination comes from the active exception level's ELR.
 * For udf or smc, the destination is the exception vector chosen at runtime.
 */

#include "a64/flow.h"

/**
 * Read the resolved address from a decoded, PC-relative branch operand.
 *
 * @param insn Borrowed decoded instruction with a bounded operand count.
 * @param index Operand index for this branch form.
 * @param address Caller-owned target byte address, written only on success.
 * @param err Optional error output for a missing or malformed operand.
 * @return SUCCESS or FAILURE with ERR_BAD_INPUT.
 */
static int read_direct_target(const a64_insn_t *insn, size_t index,
                              uint64_t *address, err_t *err) {
    if (index < insn->operand_count) {
        const a64_operand_t *operand = &insn->operands[index];
        if (operand->kind == A64_OPERAND_BRANCH_TARGET &&
            operand->access == A64_ACCESS_READ &&
            (operand->value.branch_target.address & 3) == 0) {
            *address = operand->value.branch_target.address;
            return SUCCESS;
        }
    }
    err_set(err, ERR_BAD_INPUT, "missing or invalid direct branch target");
    return FAILURE;
}

/**
 * Copy the decoded source register for a register branch, call, or return.
 *
 * @param insn Borrowed decoded instruction.
 * @param reg Caller-owned register description, written only on success.
 * @param err Optional error output for a missing or malformed operand.
 * @return SUCCESS or FAILURE with ERR_BAD_INPUT.
 */
static int read_register_target(const a64_insn_t *insn, a64_reg_t *reg,
                                err_t *err) {
    if (insn->operand_count == 1) {
        const a64_operand_t *operand = &insn->operands[0];
        if (operand->kind == A64_OPERAND_REGISTER && operand->access == A64_ACCESS_READ) {
            a64_reg_t target = operand->value.reg;
            if (target.width == 64 &&
                ((target.number < 31 && target.kind == A64_REG_GENERAL) ||
                 (target.number == 31 && target.kind == A64_REG_ZERO))) {
                *reg = target;
                return SUCCESS;
            }
        }
    }
    err_set(err, ERR_BAD_INPUT, "missing or invalid register branch target");
    return FAILURE;
}

/**
 * Describe the control flow of one aligned, successfully decoded instruction.
 *
 * @param insn Borrowed instruction. Its branch operands are checked here.
 * @param flow Destination for the complete classification.
 * @param err Optional error output for invalid input or unclassified transfers.
 * @return SUCCESS or FAILURE. A failed classification preserves flow.
 */
int a64_classify_flow(const a64_insn_t *insn, a64_flow_t *flow, err_t *err) {
    if (insn == NULL || flow == NULL || (insn->address & 3) != 0 ||
        insn->opcode == A64_OPCODE_INVALID || (unsigned int)insn->opcode >= A64_OPCODE_COUNT ||
        insn->encoding == A64_ENCODING_INVALID || (unsigned int)insn->encoding >= A64_ENCODING_COUNT ||
        insn->operand_count > A64_MAX_OPERANDS) {
        err_set(err, ERR_BAD_INPUT, "an aligned decoded A64 instruction and flow output are required");
        return FAILURE;
    }

    a64_flow_t result = {0};
    size_t target_index = 0;
    switch (insn->opcode) {
        case A64_OPCODE_B:
            result.kind = A64_FLOW_DIRECT_BRANCH;
            if (insn->encoding == A64_ENCODING_B_CONDITIONAL) {
                const a64_operand_t *condition = &insn->operands[1];
                if (insn->operand_count != 2 || condition->kind != A64_OPERAND_CONDITION ||
                    (unsigned int)condition->value.condition > A64_CONDITION_NV) {
                    err_set(err, ERR_BAD_INPUT, "missing or invalid B.cond condition");
                    return FAILURE;
                }
                /* ConditionHolds treats both AL and NV as always true. */
                if (condition->value.condition < A64_CONDITION_AL)
                    result.kind = A64_FLOW_CONDITIONAL_BRANCH;
            } else if (insn->encoding != A64_ENCODING_B_IMMEDIATE) {
                err_set(err, ERR_UNSUPP, "unclassified B encoding");
                return FAILURE;
            }
            break;
        case A64_OPCODE_BL:
            result.kind = A64_FLOW_DIRECT_CALL;
            break;
        case A64_OPCODE_CBZ:
        case A64_OPCODE_CBNZ:
            result.kind = A64_FLOW_CONDITIONAL_BRANCH;
            target_index = 1;
            break;
        case A64_OPCODE_TBZ:
        case A64_OPCODE_TBNZ:
            result.kind = A64_FLOW_CONDITIONAL_BRANCH;
            target_index = 2;
            break;
        case A64_OPCODE_BR:
            result.kind = A64_FLOW_INDIRECT_BRANCH;
            break;
        case A64_OPCODE_BLR:
            result.kind = A64_FLOW_INDIRECT_CALL;
            break;
        case A64_OPCODE_RET:
            result.kind = A64_FLOW_RETURN;
            break;
        case A64_OPCODE_ERET:
            if (insn->encoding != A64_ENCODING_ERET || insn->operand_count != 0) {
                err_set(err, ERR_BAD_INPUT, "invalid A64 ERET encoding or operands");
                return FAILURE;
            }
            result.kind = A64_FLOW_EXCEPTION_RETURN;
            break;
        case A64_OPCODE_UDF:
        case A64_OPCODE_SMC: {
            bool is_udf = insn->opcode == A64_OPCODE_UDF;
            a64_encoding_t encoding = is_udf ? A64_ENCODING_UDF : A64_ENCODING_SMC;
            if (insn->encoding != encoding || insn->operand_count != 1 ||
                insn->operands[0].kind != A64_OPERAND_IMMEDIATE) {
                err_set(err, ERR_BAD_INPUT, "invalid A64 %s encoding or operand", is_udf ? "UDF" : "SMC");
                return FAILURE;
            }
            result.kind = A64_FLOW_EXCEPTION;
            break;
        }
        default:
            if (insn->attributes & (A64_ATTR_BRANCH | A64_ATTR_CONDITIONAL | A64_ATTR_CALL)) {
                err_set(err, ERR_UNSUPP, "unclassified A64 control transfer");
                return FAILURE;
            }
            result.kind = A64_FLOW_FALLTHROUGH;
            break;
    }

    bool has_fallthrough = result.kind == A64_FLOW_FALLTHROUGH ||
                           result.kind == A64_FLOW_CONDITIONAL_BRANCH;
    bool is_call = result.kind == A64_FLOW_DIRECT_CALL ||
                   result.kind == A64_FLOW_INDIRECT_CALL;
    if ((has_fallthrough || is_call) && insn->address > UINT64_MAX - 4) {
        err_set(err, ERR_BAD_INPUT, "next instruction address would wrap");
        return FAILURE;
    }
    if (has_fallthrough)
        result.fallthrough = insn->address + 4;
    if (is_call) {
        result.link.reg = (a64_reg_t){.number = 30, .width = 64, .kind = A64_REG_GENERAL};
        result.link.return_address = insn->address + 4;
    }

    switch (result.kind) {
        case A64_FLOW_DIRECT_BRANCH:
        case A64_FLOW_CONDITIONAL_BRANCH:
        case A64_FLOW_DIRECT_CALL:
            if (read_direct_target(insn, target_index, &result.target.address, err) != SUCCESS)
                return FAILURE;
            break;
        case A64_FLOW_INDIRECT_BRANCH:
        case A64_FLOW_INDIRECT_CALL:
        case A64_FLOW_RETURN:
            if (read_register_target(insn, &result.target.reg, err) != SUCCESS)
                return FAILURE;
            break;
        case A64_FLOW_FALLTHROUGH:
        case A64_FLOW_EXCEPTION_RETURN:
        case A64_FLOW_EXCEPTION:
            break;
    }
    *flow = result;
    return SUCCESS;
}

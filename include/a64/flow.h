/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef A64_FLOW_H
#define A64_FLOW_H

#include "a64/a64.h"

typedef enum {
    A64_FLOW_FALLTHROUGH,
    A64_FLOW_DIRECT_BRANCH,
    A64_FLOW_CONDITIONAL_BRANCH,
    A64_FLOW_INDIRECT_BRANCH,
    A64_FLOW_DIRECT_CALL,
    A64_FLOW_INDIRECT_CALL,
    A64_FLOW_RETURN,
    /* ERET takes its destination from the active exception level's ELR. */
    A64_FLOW_EXCEPTION_RETURN,
    /* An exception transfers control to a vector selected at runtime. */
    A64_FLOW_EXCEPTION
} a64_flow_kind_t;

typedef struct {
    a64_flow_kind_t kind;

    union {
        /* Direct branches, conditional branches, and direct calls. */
        uint64_t address;
        /* Indirect branches, indirect calls, and ordinary returns. */
        a64_reg_t reg;
    } target;

    /* Sequential successor for fallthrough and conditional branches only. */
    uint64_t fallthrough;

    /* Calls only: write the possible return continuation to this register. */
    struct {
        a64_reg_t reg;
        uint64_t return_address;
    } link;
} a64_flow_t;

/**
 * Classify a successfully decoded instruction without evaluating its operands.
 *
 * The flow kind determines which fields are meaningful. A direct target uses
 * the decoder's resolved 64-bit address, including architectural wraparound.
 * Sequential successors and call continuations require PC + 4 to fit in
 * uint64_t. All addresses are byte addresses in the input instruction's
 * address space. Register targets stay unresolved. Exception entry and
 * exception return have neither a target value nor a sequential successor.
 *
 * @param insn Borrowed result of a successful a64_decode() at a four-byte-aligned
 *             address. After a decode failure, handle the word as a barrier.
 * @param flow Caller-owned classification, written only on success.
 * @param err Optional error output. Basic record/branch operand errors or a
 *            wrapping sequential address report ERR_BAD_INPUT. A recognized
 *            control transfer outside this classifier reports ERR_UNSUPP.
 * @return SUCCESS or FAILURE. On failure, flow is unchanged.
 */
int a64_classify_flow(const a64_insn_t *insn, a64_flow_t *flow, err_t *err);

#endif

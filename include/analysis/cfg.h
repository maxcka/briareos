/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ANALYSIS_CFG_H
#define ANALYSIS_CFG_H

#include <stddef.h>

#include "a64/flow.h"
#include "loader/loader.h"

#define ANALYSIS_CFG_MAX_INSTRUCTIONS 65536U
#define ANALYSIS_CFG_MAX_BLOCKS 65536U

typedef enum {
    ANALYSIS_CFG_INSN_DECODED,
    ANALYSIS_CFG_INSN_UNSUPPORTED,
    ANALYSIS_CFG_INSN_UNALLOCATED,
    ANALYSIS_CFG_INSN_UNPREDICTABLE,
    ANALYSIS_CFG_INSN_UNCLASSIFIED,
    ANALYSIS_CFG_INSN_ADDRESS_OVERFLOW
} analysis_cfg_insn_state_t;

typedef struct {
    uint64_t address;
    uint32_t word;
    /* Any state other than DECODED ends the block without successors. */
    analysis_cfg_insn_state_t state;
} analysis_cfg_insn_t;

typedef enum {
    ANALYSIS_CFG_EDGE_BRANCH,
    ANALYSIS_CFG_EDGE_FALLTHROUGH,
    ANALYSIS_CFG_EDGE_CALL,
    ANALYSIS_CFG_EDGE_CALL_CONTINUATION,
    ANALYSIS_CFG_EDGE_RETURN,
    ANALYSIS_CFG_EDGE_EXCEPTION_RETURN,
    ANALYSIS_CFG_EDGE_EXCEPTION
} analysis_cfg_edge_kind_t;

typedef enum {
    ANALYSIS_CFG_TARGET_BLOCK,
    ANALYSIS_CFG_TARGET_UNREADABLE,
    ANALYSIS_CFG_TARGET_INSTRUCTION_LIMIT,
    ANALYSIS_CFG_TARGET_BLOCK_LIMIT,
    ANALYSIS_CFG_TARGET_CALL_NOT_FOLLOWED,
    ANALYSIS_CFG_TARGET_REGISTER,
    /* Unresolved ELR_ELx. The edge carries no destination payload. */
    ANALYSIS_CFG_TARGET_EXCEPTION_LINK_REGISTER,
    /* Unresolved exception entry. The edge carries no destination payload. */
    ANALYSIS_CFG_TARGET_EXCEPTION_VECTOR
} analysis_cfg_target_t;

typedef struct {
    analysis_cfg_edge_kind_t kind;
    analysis_cfg_target_t target;
    union {
        uint64_t address; /* Only target states with a concrete address. */
        a64_reg_t reg;    /* REGISTER only; the address is unresolved. */
    } destination;
    size_t block_index;  /* Valid only for TARGET_BLOCK. */
} analysis_cfg_edge_t;

typedef struct {
    uint64_t start_address;
    /* Contiguous slice in the graph's instruction array, in address order. */
    size_t first_instruction;
    size_t instruction_count;
    size_t edge_count;
    analysis_cfg_edge_t edges[2];
} analysis_cfg_block_t;

typedef struct {
    /* The entry is block zero in a successfully built graph. */
    analysis_cfg_block_t *blocks;
    size_t block_count;
    analysis_cfg_insn_t *instructions;
    size_t instruction_count;
    bool instruction_limit_reached;
    bool block_limit_reached;
} analysis_cfg_t;

/**
 * Discover reachable A64 basic blocks starting at one ELF virtual address.
 *
 * Uses the loader's instruction fetch policy. Calls record a target and follow
 * only the possible return continuation. General-purpose register, exception
 * link register, and exception vector destinations stay unresolved.
 * A fetched but undecodable word is retained as a barrier that ends its path.
 * An unreadable entry fails the build. Unreadable successors are recorded on
 * their edges and other paths may continue.
 *
 * @param ldr Borrowed loaded image, valid for the call.
 * @param entry Four-byte-aligned ELF virtual byte address.
 * @param instruction_limit Maximum distinct fetch attempts, including
 *                          unreadable addresses, in 1..ANALYSIS_CFG_MAX_INSTRUCTIONS.
 * @param block_limit Maximum blocks to retain after discovery, including the
 *                    entry block, in 1..ANALYSIS_CFG_MAX_BLOCKS.
 * @param graph Caller-owned, zero-initialized or previously built graph.
 *              On success it owns its arrays, which may outlive the image.
 * @param err Optional error output for invalid arguments, unreadable entry, or
 *            fatal allocation, decoder, or loader errors.
 * @return SUCCESS, possibly with barriers or limits, or FAILURE with graph
 *         unchanged.
 */
int analysis_cfg_build(loader_t *ldr, uint64_t entry, size_t instruction_limit,
                       size_t block_limit, analysis_cfg_t *graph, err_t *err);

/**
 * Release a graph and reset it for reuse.
 *
 * @param graph Caller-owned zero-initialized or previously built graph, or NULL.
 */
void analysis_cfg_destroy(analysis_cfg_t *graph);

#endif

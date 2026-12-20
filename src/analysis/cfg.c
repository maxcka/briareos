/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file cfg.c
 * Discover reachable A64 instructions, then group them into basic blocks.
 *
 * A branch can reach a word that was already visited as part of a straight
 * run. Marking block starts before laying out the blocks handles that case
 * without moving instructions or rewriting edges in a partially built graph.
 */

#include <inttypes.h>
#include <stdlib.h>

#include "analysis/cfg.h"

typedef struct {
    analysis_cfg_insn_t insn;
    a64_flow_t flow;
    bool readable;
    bool leader;
    size_t block_index;
} cfg_node_t;

typedef struct {
    cfg_node_t *nodes; /* Insertion order doubles as the discovery queue. */
    size_t count;
    size_t limit;
    size_t *slots;     /* Zero is empty. Other values are node indices plus one. */
    size_t slot_count;
    bool limit_reached;
} cfg_discovery_t;

/**
 * Find an address's hash slot, including the slot for a missing address.
 *
 * @param scan Discovery tables with at least twice as many slots as nodes.
 * @param address Aligned virtual byte address to look up.
 * @return Index of the matching slot or the first empty slot in its probe.
 */
static size_t address_slot(const cfg_discovery_t *scan, uint64_t address) {
    /* Mix high address bits into the low bits used to select the initial slot. */
    uint64_t hash = address >> 2;
    hash ^= hash >> 30;
    hash *= UINT64_C(0xbf58476d1ce4e5b9);
    hash ^= hash >> 27;
    size_t mask = scan->slot_count - 1;
    size_t slot = (size_t)hash & mask;

    while (scan->slots[slot] != 0 &&
           scan->nodes[scan->slots[slot] - 1].insn.address != address)
        slot = (slot + 1) & mask;
    return slot;
}

/**
 * Look up an instruction address that was scheduled for discovery.
 *
 * @param scan Borrowed discovery state.
 * @param address ELF virtual byte address.
 * @return Borrowed node, or NULL if the address was never scheduled.
 */
static cfg_node_t *find_node(const cfg_discovery_t *scan, uint64_t address) {
    size_t index = scan->slots[address_slot(scan, address)];
    return index == 0 ? NULL : &scan->nodes[index - 1];
}

/**
 * Queue an address once and remember if any predecessor starts a block there.
 *
 * @param scan Discovery state with preallocated node and slot arrays.
 * @param address Aligned ELF virtual byte address.
 * @param leader True for entry and destinations of explicit control transfers.
 */
static void schedule(cfg_discovery_t *scan, uint64_t address, bool leader) {
    size_t slot = address_slot(scan, address);
    if (scan->slots[slot] != 0) {
        if (leader)
            scan->nodes[scan->slots[slot] - 1].leader = true;
        return;
    }
    if (scan->count == scan->limit) {
        scan->limit_reached = true;
        return;
    }

    cfg_node_t *node = &scan->nodes[scan->count];
    node->insn.address = address;
    node->leader = leader;
    node->block_index = SIZE_MAX;
    scan->slots[slot] = ++scan->count;
}

/**
 * Fetch and classify one queued word, recording barriers for expected failures.
 *
 * @param ldr Borrowed image for instruction fetch.
 * @param node Queued address and destination for the fetched word and flow.
 * @param err Optional error output for an unreadable word or fatal error.
 * @return SUCCESS for a readable word, including a barrier. FAILURE separates
 *         an unreadable word from a fatal error using node->readable.
 */
static int inspect_word(loader_t *ldr, cfg_node_t *node, err_t *err) {
    uint64_t address = node->insn.address;
    if (loader_fetch_instruction(ldr, address, &node->insn.word, err) != SUCCESS)
        return FAILURE;

    node->readable = true;
    a64_insn_t decoded;
    err_t failure = {0};
    if (a64_decode(node->insn.word, address, &decoded, &failure) != SUCCESS) {
        switch (failure.code) {
            case ERR_UNSUPP:
                node->insn.state = ANALYSIS_CFG_INSN_UNSUPPORTED;
                return SUCCESS;
            case ERR_A64_UNALLOCATED:
                node->insn.state = ANALYSIS_CFG_INSN_UNALLOCATED;
                return SUCCESS;
            case ERR_A64_UNPREDICTABLE:
                node->insn.state = ANALYSIS_CFG_INSN_UNPREDICTABLE;
                return SUCCESS;
            default:
                if (err != NULL)
                    *err = failure;
                err_ctx(err, "decoding CFG instruction at %#" PRIx64, address);
                return FAILURE;
        }
    }

    if (a64_classify_flow(&decoded, &node->flow, &failure) == SUCCESS) {
        node->insn.state = ANALYSIS_CFG_INSN_DECODED;
        return SUCCESS;
    }
    if (failure.code == ERR_UNSUPP) {
        node->insn.state = ANALYSIS_CFG_INSN_UNCLASSIFIED;
        return SUCCESS;
    }
    /* A valid decoded instruction at the last aligned address can need PC+4. */
    if (failure.code == ERR_BAD_INPUT && address == UINT64_MAX - 3) {
        node->insn.state = ANALYSIS_CFG_INSN_ADDRESS_OVERFLOW;
        return SUCCESS;
    }
    if (err != NULL)
        *err = failure;
    err_ctx(err, "classifying CFG instruction at %#" PRIx64, address);
    return FAILURE;
}

/**
 * Visit scheduled addresses breadth first and identify all reachable leaders.
 *
 * @param ldr Borrowed image providing instruction bytes.
 * @param entry Aligned entry address.
 * @param scan Discovery tables to fill. Only successfully classified words
 *             enqueue successors.
 * @param err Optional error output for an unreadable entry or fatal failure.
 * @return SUCCESS for a bounded scan, or FAILURE before graph construction.
 */
static int discover(loader_t *ldr, uint64_t entry, cfg_discovery_t *scan, err_t *err) {
    schedule(scan, entry, true);
    for (size_t i = 0; i < scan->count; i++) {
        cfg_node_t *node = &scan->nodes[i];
        err_t failure = {0};
        if (inspect_word(ldr, node, &failure) != SUCCESS) {
            if (i != 0 && !node->readable && failure.code == ERR_BAD_INPUT)
                continue;
            if (err != NULL)
                *err = failure;
            return FAILURE;
        }
        if (node->insn.state != ANALYSIS_CFG_INSN_DECODED)
            continue;

        const a64_flow_t *flow = &node->flow;
        switch (flow->kind) {
            case A64_FLOW_FALLTHROUGH:
                schedule(scan, flow->fallthrough, false);
                break;
            case A64_FLOW_DIRECT_BRANCH:
                schedule(scan, flow->target.address, true);
                break;
            case A64_FLOW_CONDITIONAL_BRANCH:
                schedule(scan, flow->target.address, true);
                schedule(scan, flow->fallthrough, true);
                break;
            case A64_FLOW_DIRECT_CALL:
            case A64_FLOW_INDIRECT_CALL:
                schedule(scan, flow->link.return_address, true);
                break;
            case A64_FLOW_INDIRECT_BRANCH:
            case A64_FLOW_RETURN:
            case A64_FLOW_EXCEPTION_RETURN:
            case A64_FLOW_EXCEPTION:
                break;
        }
    }
    return SUCCESS;
}

/**
 * Lay out the words of a single block, stopping before the next leader.
 *
 * @param scan Finished instruction discovery state.
 * @param graph Graph receiving the block's contiguous instruction slice.
 * @param block Borrowed block with a readable start address.
 * @return Last instruction node, whose flow supplies the block's outgoing edges.
 */
static const cfg_node_t *layout_block(const cfg_discovery_t *scan, analysis_cfg_t *graph,
                                      analysis_cfg_block_t *block) {
    const cfg_node_t *node = find_node(scan, block->start_address);
    block->first_instruction = graph->instruction_count;

    for (;;) {
        graph->instructions[graph->instruction_count++] = node->insn;
        block->instruction_count++;
        if (node->insn.state != ANALYSIS_CFG_INSN_DECODED ||
            node->flow.kind != A64_FLOW_FALLTHROUGH)
            return node;
        const cfg_node_t *next = find_node(scan, node->flow.fallthrough);
        if (next == NULL || !next->readable || next->leader)
            return node;
        node = next;
    }
}

/**
 * Describe an address edge and queue a newly reached block if there is room.
 *
 * @param scan Finished discovery state holding each leader's assigned index.
 * @param graph Graph whose blocks also serve as the block queue.
 * @param block_limit Maximum blocks to retain.
 * @param kind Branch, fallthrough, call or call continuation.
 * @param address Target ELF virtual byte address.
 * @return Edge with its address and a block index if discovery retained it.
 */
static analysis_cfg_edge_t address_edge(cfg_discovery_t *scan, analysis_cfg_t *graph,
                                        size_t block_limit,
                                        analysis_cfg_edge_kind_t kind, uint64_t address) {
    analysis_cfg_edge_t edge = {.kind = kind, .destination.address = address};
    if (kind == ANALYSIS_CFG_EDGE_CALL) {
        edge.target = ANALYSIS_CFG_TARGET_CALL_NOT_FOLLOWED;
        return edge;
    }

    cfg_node_t *node = find_node(scan, address);
    if (node == NULL) {
        edge.target = ANALYSIS_CFG_TARGET_INSTRUCTION_LIMIT;
    } else if (!node->readable) {
        edge.target = ANALYSIS_CFG_TARGET_UNREADABLE;
    } else {
        if (node->block_index == SIZE_MAX) {
            if (graph->block_count == block_limit) {
                edge.target = ANALYSIS_CFG_TARGET_BLOCK_LIMIT;
                graph->block_limit_reached = true;
                return edge;
            }
            node->block_index = graph->block_count++;
            graph->blocks[node->block_index].start_address = address;
        }
        edge.target = ANALYSIS_CFG_TARGET_BLOCK;
        edge.block_index = node->block_index;
    }
    return edge;
}

/**
 * Describe an edge whose address comes from a runtime register value.
 *
 * @param kind Branch, call, or return.
 * @param reg Decoded source register.
 * @return An unresolved edge identifying the register.
 */
static analysis_cfg_edge_t register_edge(analysis_cfg_edge_kind_t kind, a64_reg_t reg) {
    return (analysis_cfg_edge_t){
        .kind = kind, .target = ANALYSIS_CFG_TARGET_REGISTER, .destination.reg = reg
    };
}

/**
 * Lay out reachable blocks and their edges while retaining a connected prefix.
 *
 * @param scan Finished discovery state, updated with retained block indices.
 * @param graph Graph with preallocated output arrays.
 * @param block_limit Maximum blocks to retain, including the entry.
 */
static void build_blocks(cfg_discovery_t *scan, analysis_cfg_t *graph, size_t block_limit) {
    scan->nodes[0].block_index = 0;
    graph->blocks[0].start_address = scan->nodes[0].insn.address;
    graph->block_count = 1;

    /* Visit blocks in edge order. Every queued block has a retained predecessor. */
    for (size_t i = 0; i < graph->block_count; i++) {
        analysis_cfg_block_t *block = &graph->blocks[i];
        const cfg_node_t *last = layout_block(scan, graph, block);
        if (last->insn.state != ANALYSIS_CFG_INSN_DECODED)
            continue;

        const a64_flow_t *flow = &last->flow;
        switch (flow->kind) {
            case A64_FLOW_FALLTHROUGH:
                block->edges[block->edge_count++] =
                    address_edge(scan, graph, block_limit,
                                 ANALYSIS_CFG_EDGE_FALLTHROUGH, flow->fallthrough);
                break;
            case A64_FLOW_DIRECT_BRANCH:
            case A64_FLOW_CONDITIONAL_BRANCH:
                block->edges[block->edge_count++] =
                    address_edge(scan, graph, block_limit,
                                 ANALYSIS_CFG_EDGE_BRANCH, flow->target.address);
                if (flow->kind == A64_FLOW_CONDITIONAL_BRANCH) {
                    block->edges[block->edge_count++] =
                        address_edge(scan, graph, block_limit,
                                     ANALYSIS_CFG_EDGE_FALLTHROUGH, flow->fallthrough);
                }
                break;
            case A64_FLOW_INDIRECT_BRANCH:
                block->edges[block->edge_count++] =
                    register_edge(ANALYSIS_CFG_EDGE_BRANCH, flow->target.reg);
                break;
            case A64_FLOW_DIRECT_CALL:
            case A64_FLOW_INDIRECT_CALL:
                if (flow->kind == A64_FLOW_DIRECT_CALL) {
                    block->edges[block->edge_count++] =
                        address_edge(scan, graph, block_limit,
                                     ANALYSIS_CFG_EDGE_CALL, flow->target.address);
                } else {
                    block->edges[block->edge_count++] =
                        register_edge(ANALYSIS_CFG_EDGE_CALL, flow->target.reg);
                }
                block->edges[block->edge_count++] =
                    address_edge(scan, graph, block_limit,
                                 ANALYSIS_CFG_EDGE_CALL_CONTINUATION, flow->link.return_address);
                break;
            case A64_FLOW_RETURN:
                block->edges[block->edge_count++] =
                    register_edge(ANALYSIS_CFG_EDGE_RETURN, flow->target.reg);
                break;
            case A64_FLOW_EXCEPTION_RETURN:
                block->edges[block->edge_count++] = (analysis_cfg_edge_t){
                    .kind = ANALYSIS_CFG_EDGE_EXCEPTION_RETURN,
                    .target = ANALYSIS_CFG_TARGET_EXCEPTION_LINK_REGISTER
                };
                break;
            case A64_FLOW_EXCEPTION:
                block->edges[block->edge_count++] = (analysis_cfg_edge_t){
                    .kind = ANALYSIS_CFG_EDGE_EXCEPTION,
                    .target = ANALYSIS_CFG_TARGET_EXCEPTION_VECTOR
                };
                break;
        }
    }
}

/**
 * Build a complete candidate before replacing the caller's graph.
 *
 * @param ldr Borrowed loaded image used only during discovery.
 * @param entry Aligned ELF virtual byte address.
 * @param instruction_limit Maximum distinct addresses to probe.
 * @param block_limit Maximum readable blocks to publish after discovery.
 * @param graph Caller-owned zero-initialized or previously built graph.
 * @param err Optional error output for fatal errors.
 * @return SUCCESS for a complete or bounded graph, or FAILURE preserving graph.
 */
int analysis_cfg_build(loader_t *ldr, uint64_t entry, size_t instruction_limit,
                       size_t block_limit, analysis_cfg_t *graph, err_t *err) {
    if (ldr == NULL || graph == NULL || (entry & 3) != 0 ||
        instruction_limit == 0 || instruction_limit > ANALYSIS_CFG_MAX_INSTRUCTIONS ||
        block_limit == 0 || block_limit > ANALYSIS_CFG_MAX_BLOCKS) {
        err_set(err, ERR_BAD_INPUT, "CFG requires an aligned entry and valid graph limits");
        return FAILURE;
    }

    cfg_discovery_t scan = {.limit = instruction_limit, .slot_count = 2};
    while (scan.slot_count < instruction_limit * 2)
        scan.slot_count *= 2;
    analysis_cfg_t candidate = {0};
    int result = FAILURE;

    scan.nodes = calloc(scan.limit, sizeof(*scan.nodes));
    scan.slots = calloc(scan.slot_count, sizeof(*scan.slots));
    if (scan.nodes == NULL || scan.slots == NULL) {
        err_set(err, ERR_HEAP, "allocating CFG discovery tables");
        goto done;
    }
    if (discover(ldr, entry, &scan, err) != SUCCESS)
        goto done;

    size_t block_capacity = block_limit < scan.count ? block_limit : scan.count;
    candidate.blocks = calloc(block_capacity, sizeof(*candidate.blocks));
    candidate.instructions = calloc(scan.count, sizeof(*candidate.instructions));
    if (candidate.blocks == NULL || candidate.instructions == NULL) {
        err_set(err, ERR_HEAP, "allocating CFG output");
        goto done;
    }
    candidate.instruction_limit_reached = scan.limit_reached;
    build_blocks(&scan, &candidate, block_limit);

    analysis_cfg_destroy(graph);
    *graph = candidate;
    result = SUCCESS;

done:
    free(scan.slots);
    free(scan.nodes);
    if (result != SUCCESS)
        analysis_cfg_destroy(&candidate);
    return result;
}

/**
 * Free a graph's owned arrays and clear its fields.
 *
 * @param graph Zero-initialized or built graph, or NULL.
 */
void analysis_cfg_destroy(analysis_cfg_t *graph) {
    if (graph == NULL)
        return;
    free(graph->instructions);
    free(graph->blocks);
    *graph = (analysis_cfg_t){0};
}

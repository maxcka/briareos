/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <inttypes.h>

#include "analysis/cfg.h"
#include "cli/internal/cfg.h"
#include "cli/internal/cfg_graph.h"
#include "cli/internal/imports.h"
#include "cli/internal/interrupt.h"

_Static_assert(CLI_CFG_MAX_INSTRUCTIONS <= ANALYSIS_CFG_MAX_INSTRUCTIONS &&
               CLI_CFG_MAX_INSTRUCTIONS <= ANALYSIS_CFG_MAX_BLOCKS,
               "CLI CFG limit must fit both analysis budgets");

/**
 * Name a word's barrier reason for the graph listing.
 *
 * @param state Status retained by instruction discovery.
 * @return Static display text, or NULL for a fully classified instruction.
 */
static const char *barrier_reason(analysis_cfg_insn_state_t state) {
    switch (state) {
        case ANALYSIS_CFG_INSN_DECODED: return NULL;
        case ANALYSIS_CFG_INSN_UNSUPPORTED: return "unsupported";
        case ANALYSIS_CFG_INSN_UNALLOCATED: return "unallocated";
        case ANALYSIS_CFG_INSN_UNPREDICTABLE: return "unpredictable";
        case ANALYSIS_CFG_INSN_UNCLASSIFIED: return "unclassified flow";
        case ANALYSIS_CFG_INSN_ADDRESS_OVERFLOW: return "next address would wrap";
    }
    return "unknown instruction status";
}

/**
 * Format a retained instruction or its decode barrier from the stored word.
 * @param out Borrowed stream positioned after any address/raw word prefix.
 * @param insn Borrowed CFG word and discovery status.
 * @param err Optional diagnostic for decoding or output failure.
 * @return SUCCESS or FAILURE. Stream errors may leave partial output.
 */
int cli_fprint_cfg_instruction(FILE *out, const analysis_cfg_insn_t *insn, err_t *err) {
    const char *reason = barrier_reason(insn->state);
    if (reason != NULL) {
        if (fprintf(out, ".inst 0x%08" PRIx32 " // stops path: %s\n", insn->word, reason) < 0) {
            errno_set(err, ERR_IO, "failed to print CFG instruction");
            return FAILURE;
        }
        return SUCCESS;
    }

    // The stored word suffices for formatting, with no second fetch.
    a64_insn_t decoded;
    if (a64_decode(insn->word, insn->address, &decoded, err) != SUCCESS)
        return FAILURE;
    return a64_fprint_insn(out, &decoded, err);
}

/**
 * Name an edge independently of whether its destination was resolved.
 *
 * @param kind Kind of transfer recorded on the edge.
 * @return Static display text.
 */
static const char *edge_name(analysis_cfg_edge_kind_t kind) {
    switch (kind) {
        case ANALYSIS_CFG_EDGE_BRANCH: return "branch";
        case ANALYSIS_CFG_EDGE_FALLTHROUGH: return "fallthrough";
        case ANALYSIS_CFG_EDGE_CALL: return "call";
        case ANALYSIS_CFG_EDGE_CALL_CONTINUATION: return "possible return";
        case ANALYSIS_CFG_EDGE_RETURN: return "return";
        case ANALYSIS_CFG_EDGE_EXCEPTION_RETURN: return "exception return";
        case ANALYSIS_CFG_EDGE_EXCEPTION: return "exception";
    }
    return "unknown edge";
}

/**
 * Print one outgoing edge, including its availability or unresolved destination.
 *
 * @param out Borrowed graph output stream.
 * @param ldr Borrowed image for import annotations, or NULL.
 * @param edge Borrowed edge from a successfully built graph.
 * @param compact Use diagram labels and omit resolved block addresses.
 * @return SUCCESS or FAILURE on an immediate write error.
 */
int cli_fprint_cfg_edge(FILE *out, loader_t *ldr, const analysis_cfg_edge_t *edge, bool compact) {
    if (fprintf(out, "%s%s -> ", compact ? "" : "    ", edge_name(edge->kind)) < 0)
        return FAILURE;
    if (edge->target == ANALYSIS_CFG_TARGET_REGISTER) {
        if (edge->destination.reg.kind == A64_REG_ZERO)
            return fputs("xzr (unresolved)\n", out) == EOF ? FAILURE : SUCCESS;
        return fprintf(out, "x%u (unresolved)\n",
                       (unsigned)edge->destination.reg.number) < 0 ? FAILURE : SUCCESS;
    }
    if (edge->target == ANALYSIS_CFG_TARGET_EXCEPTION_LINK_REGISTER)
        return fputs("ELR_ELx (unresolved)\n", out) == EOF ? FAILURE : SUCCESS;
    if (edge->target == ANALYSIS_CFG_TARGET_EXCEPTION_VECTOR)
        return fputs("vector (unresolved)\n", out) == EOF ? FAILURE : SUCCESS;
    uint64_t address = edge->destination.address;
    const char *import = NULL;
    if (edge->kind == ANALYSIS_CFG_EDGE_CALL || edge->kind == ANALYSIS_CFG_EDGE_BRANCH)
        import = cli_import_at_stub(ldr, address);
    if (edge->target == ANALYSIS_CFG_TARGET_BLOCK) {
        if (compact && import == NULL)
            return fprintf(out, "B%zu\n", edge->block_index) < 0 ? FAILURE : SUCCESS;
        if (fprintf(out, "B%zu (0x%" PRIx64 ")", edge->block_index, address) < 0)
            return FAILURE;
    } else {
        const char *reason;
        switch (edge->target) {
            case ANALYSIS_CFG_TARGET_UNREADABLE: reason = "unreadable"; break;
            case ANALYSIS_CFG_TARGET_INSTRUCTION_LIMIT: reason = "instruction limit"; break;
            case ANALYSIS_CFG_TARGET_BLOCK_LIMIT: reason = "block limit"; break;
            case ANALYSIS_CFG_TARGET_CALL_NOT_FOLLOWED: reason = "callee not followed"; break;
            default: reason = "unknown target status"; break;
        }
        if (fprintf(out, "0x%" PRIx64 " (%s)", address, reason) < 0)
            return FAILURE;
    }
    if (import != NULL &&
        (fputs(" [import ", out) == EOF || cli_fprint_import_name(out, import, NULL) != SUCCESS ||
         fputc(']', out) == EOF))
        return FAILURE;
    return fputc('\n', out) == EOF ? FAILURE : SUCCESS;
}

/**
 * Render a graph from its stored words and edges.
 *
 * @param out Borrowed graph output stream.
 * @param ldr Borrowed image with optional dynamic imports.
 * @param graph Borrowed successfully built graph with an entry block.
 * @param err Optional error output for formatter, stream, or interrupt errors.
 * @return SUCCESS or FAILURE, possibly with partial output.
 */
static int print_graph(FILE *out, loader_t *ldr, const analysis_cfg_t *graph, err_t *err) {
    if (cli_interrupt_requested())
        goto interrupted;
    if (fprintf(out, "CFG at 0x%" PRIx64 ": %zu block%s, %zu word%s\n",
                graph->blocks[0].start_address,
                graph->block_count, graph->block_count == 1 ? "" : "s",
                graph->instruction_count, graph->instruction_count == 1 ? "" : "s") < 0)
        goto io_error;
    if (graph->instruction_limit_reached &&
        fputs("  Discovery stopped at the instruction limit.\n", out) == EOF)
        goto io_error;
    if (graph->block_limit_reached &&
        fputs("  Graph output stopped at the block limit.\n", out) == EOF)
        goto io_error;

    // The stored instruction addresses need not be in ascending order.
    // Measure the widest one so spaces keep the raw-word column aligned.
    uint64_t max_address = 0;
    for (size_t i = 0; i < graph->instruction_count; i++) {
        if (graph->instructions[i].address > max_address)
            max_address = graph->instructions[i].address;
    }
    int address_width = snprintf(NULL, 0, "  0x%" PRIx64 ":", max_address);

    for (size_t i = 0; i < graph->block_count; i++) {
        if (cli_interrupt_requested())
            goto interrupted;
        const analysis_cfg_block_t *block = &graph->blocks[i];
        if (fprintf(out, "B%zu @ 0x%" PRIx64 ":\n", i, block->start_address) < 0)
            goto io_error;

        for (size_t j = 0; j < block->instruction_count; j++) {
            if (cli_interrupt_requested())
                goto interrupted;
            const analysis_cfg_insn_t *insn = &graph->instructions[block->first_instruction + j];
            int printed = fprintf(out, "  0x%" PRIx64 ":", insn->address);
            if (printed < 0 ||
                fprintf(out, "%*s%08" PRIx32 "  ", address_width - printed + 1, "", insn->word) < 0)
                goto io_error;
            if (cli_fprint_cfg_instruction(out, insn, err) != SUCCESS)
                return FAILURE;
        }
        for (size_t j = 0; j < block->edge_count; j++) {
            if (cli_fprint_cfg_edge(out, ldr, &block->edges[j], false) != SUCCESS)
                goto io_error;
        }
    }
    if (!ferror(out))
        return SUCCESS;

io_error:
    errno_set(err, ERR_IO, "failed to print CFG");
    return FAILURE;
interrupted:
    err_set(err, ERR_INTERRUPTED, "CFG display cancelled");
    return FAILURE;
}

int cli_fprint_cfg(FILE *out, loader_t *ldr, uint64_t entry,
                   size_t instruction_limit, size_t diagram_columns, err_t *err) {
    if (out == NULL) {
        err_set(err, ERR_BAD_INPUT, "CFG output stream is required");
        return FAILURE;
    }
    if (cli_interrupt_requested()) {
        err_set(err, ERR_INTERRUPTED, "CFG command cancelled");
        return FAILURE;
    }
    analysis_cfg_t graph = {0};
    if (analysis_cfg_build(ldr, entry, instruction_limit, instruction_limit, &graph, err) != SUCCESS)
        return FAILURE;

    int result = diagram_columns == 0 ? print_graph(out, ldr, &graph, err)
                                      : cli_fprint_cfg_graph(out, ldr, &graph, diagram_columns, err);
    analysis_cfg_destroy(&graph);
    return result;
}

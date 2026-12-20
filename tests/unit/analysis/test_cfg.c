#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#include "analysis/cfg.h"

/**
 * Encode test words in the loader's byte order so tests also exercise fetch.
 *
 * @param bytes Writable array of at least four bytes per word.
 * @param words Literal A64 instruction words.
 * @param count Number of words.
 */
static void store_words(uint8_t *bytes, const uint32_t *words, size_t count) {
    for (size_t i = 0; i < count; i++) {
        for (unsigned int byte = 0; byte < 4; byte++)
            bytes[4 * i + byte] = (uint8_t)(words[i] >> (8 * byte));
    }
}

/**
 * Check one block's location, contiguous address span, and outgoing edge count.
 *
 * @param graph Borrowed graph being checked.
 * @param index Expected index in traversal order.
 * @param start Expected ELF virtual byte address.
 * @param words Expected number of instructions.
 * @param edges Expected number of outgoing edges.
 * @return Borrowed block for detailed edge assertions.
 */
static const analysis_cfg_block_t *expect_block(const analysis_cfg_t *graph, size_t index,
                                                uint64_t start, size_t words, size_t edges) {
    assert(index < graph->block_count);
    const analysis_cfg_block_t *block = &graph->blocks[index];
    assert(block->start_address == start);
    assert(block->instruction_count == words && block->edge_count == edges);
    size_t first = 0;
    if (index != 0) {
        const analysis_cfg_block_t *previous = &graph->blocks[index - 1];
        first = previous->first_instruction + previous->instruction_count;
    }
    assert(block->first_instruction == first && first + words <= graph->instruction_count);
    for (size_t i = 0; i < words; i++)
        assert(graph->instructions[first + i].address == start + 4 * i);
    return block;
}

/**
 * Check a concrete edge, including links between retained blocks.
 *
 * @param graph Borrowed graph whose block indices the edge may reference.
 * @param edge Borrowed edge to check.
 * @param kind Expected edge kind.
 * @param target Expected target status.
 * @param address Expected ELF virtual byte address.
 * @param index Expected block index when target is TARGET_BLOCK.
 */
static void expect_address_edge(const analysis_cfg_t *graph, const analysis_cfg_edge_t *edge,
                                analysis_cfg_edge_kind_t kind, analysis_cfg_target_t target,
                                uint64_t address, size_t index) {
    assert(edge->kind == kind && edge->target == target);
    assert(edge->destination.address == address);
    if (target == ANALYSIS_CFG_TARGET_BLOCK) {
        assert(edge->block_index == index && index < graph->block_count);
        assert(graph->blocks[index].start_address == address);
    }
}

/**
 * Check that an edge remains unresolved and names the expected register.
 *
 * @param edge Borrowed edge to check.
 * @param kind Expected edge kind.
 * @param reg Expected general-purpose register number.
 */
static void expect_register_edge(const analysis_cfg_edge_t *edge, analysis_cfg_edge_kind_t kind,
                                 unsigned int reg) {
    assert(edge->kind == kind && edge->target == ANALYSIS_CFG_TARGET_REGISTER);
    assert(edge->destination.reg.number == reg);
    assert(edge->destination.reg.kind == A64_REG_GENERAL && edge->destination.reg.width == 64);
}

/** Check a diamond, a late split into its shared tail, a back edge, and both limits. */
static void test_shared_tail_and_loop(void) {
    static const uint32_t words[] = {
        0x54000080, /* 1000: b.eq .+16 */
        0xd503201f, /* 1004: nop */
        0xd503201f, /* 1008: nop */
        0x14000004, /* 100c: b .+16 */
        0xd503201f, /* 1010: nop */
        0xd503201f, /* 1014: nop */
        0x17fffffc, /* 1018: b .-16 */
        0xb5ffff20, /* 101c: cbnz x0, .-28 */
        0xd65f03c0, /* 1020: ret */
    };
    uint8_t bytes[sizeof(words)];
    store_words(bytes, words, sizeof(words) / sizeof(words[0]));
    segment_t segment = {.vaddr = 0x1000, .memsz = sizeof(bytes), .data = bytes};
    loader_t ldr = {.segments = &segment, .segment_count = 1};
    analysis_cfg_t graph = {0};

    assert(analysis_cfg_build(&ldr, 0x1000, 9, 6, &graph, NULL) == SUCCESS);
    assert(graph.block_count == 6 && graph.instruction_count == 9);
    assert(!graph.instruction_limit_reached && !graph.block_limit_reached);

    const analysis_cfg_block_t *block = expect_block(&graph, 0, 0x1000, 1, 2);
    expect_address_edge(&graph, &block->edges[0], ANALYSIS_CFG_EDGE_BRANCH,
                        ANALYSIS_CFG_TARGET_BLOCK, 0x1010, 1);
    expect_address_edge(&graph, &block->edges[1], ANALYSIS_CFG_EDGE_FALLTHROUGH,
                        ANALYSIS_CFG_TARGET_BLOCK, 0x1004, 2);
    block = expect_block(&graph, 1, 0x1010, 3, 1);
    expect_address_edge(&graph, &block->edges[0], ANALYSIS_CFG_EDGE_BRANCH,
                        ANALYSIS_CFG_TARGET_BLOCK, 0x1008, 3);
    block = expect_block(&graph, 2, 0x1004, 1, 1);
    expect_address_edge(&graph, &block->edges[0], ANALYSIS_CFG_EDGE_FALLTHROUGH,
                        ANALYSIS_CFG_TARGET_BLOCK, 0x1008, 3);
    block = expect_block(&graph, 3, 0x1008, 2, 1);
    expect_address_edge(&graph, &block->edges[0], ANALYSIS_CFG_EDGE_BRANCH,
                        ANALYSIS_CFG_TARGET_BLOCK, 0x101c, 4);
    block = expect_block(&graph, 4, 0x101c, 1, 2);
    expect_address_edge(&graph, &block->edges[0], ANALYSIS_CFG_EDGE_BRANCH,
                        ANALYSIS_CFG_TARGET_BLOCK, 0x1000, 0);
    expect_address_edge(&graph, &block->edges[1], ANALYSIS_CFG_EDGE_FALLTHROUGH,
                        ANALYSIS_CFG_TARGET_BLOCK, 0x1020, 5);
    block = expect_block(&graph, 5, 0x1020, 1, 1);
    expect_register_edge(&block->edges[0], ANALYSIS_CFG_EDGE_RETURN, 30);

    assert(analysis_cfg_build(&ldr, 0x1000, 9, 3, &graph, NULL) == SUCCESS);
    assert(graph.block_count == 3 && graph.instruction_count == 5);
    assert(!graph.instruction_limit_reached && graph.block_limit_reached);
    block = expect_block(&graph, 1, 0x1010, 3, 1);
    expect_address_edge(&graph, &block->edges[0], ANALYSIS_CFG_EDGE_BRANCH,
                        ANALYSIS_CFG_TARGET_BLOCK_LIMIT, 0x1008, 0);
    block = expect_block(&graph, 2, 0x1004, 1, 1);
    expect_address_edge(&graph, &block->edges[0], ANALYSIS_CFG_EDGE_FALLTHROUGH,
                        ANALYSIS_CFG_TARGET_BLOCK_LIMIT, 0x1008, 0);

    assert(analysis_cfg_build(&ldr, 0x1000, 2, 6, &graph, NULL) == SUCCESS);
    assert(graph.block_count == 2 && graph.instruction_count == 2);
    assert(graph.instruction_limit_reached && !graph.block_limit_reached);
    block = expect_block(&graph, 0, 0x1000, 1, 2);
    expect_address_edge(&graph, &block->edges[0], ANALYSIS_CFG_EDGE_BRANCH,
                        ANALYSIS_CFG_TARGET_BLOCK, 0x1010, 1);
    expect_address_edge(&graph, &block->edges[1], ANALYSIS_CFG_EDGE_FALLTHROUGH,
                        ANALYSIS_CFG_TARGET_INSTRUCTION_LIMIT, 0x1004, 0);
    block = expect_block(&graph, 1, 0x1010, 1, 1);
    expect_address_edge(&graph, &block->edges[0], ANALYSIS_CFG_EDGE_FALLTHROUGH,
                        ANALYSIS_CFG_TARGET_INSTRUCTION_LIMIT, 0x1014, 0);
    analysis_cfg_destroy(&graph);
}

/** Keep distinct conditional edges even when they lead to the same block. */
static void test_duplicate_destinations(void) {
    static const uint32_t words[] = {
        0x54000020, /* b.eq .+4 */
        0x14000000, /* b . */
    };
    uint8_t bytes[sizeof(words)];
    store_words(bytes, words, 2);
    segment_t segment = {.vaddr = 0, .memsz = sizeof(bytes), .data = bytes};
    loader_t ldr = {.segments = &segment, .segment_count = 1};
    analysis_cfg_t graph = {0};

    assert(analysis_cfg_build(&ldr, 0, 2, 2, &graph, NULL) == SUCCESS);
    assert(graph.block_count == 2 && graph.instruction_count == 2);
    assert(!graph.instruction_limit_reached && !graph.block_limit_reached);
    const analysis_cfg_block_t *block = expect_block(&graph, 0, 0, 1, 2);
    expect_address_edge(&graph, &block->edges[0], ANALYSIS_CFG_EDGE_BRANCH,
                        ANALYSIS_CFG_TARGET_BLOCK, 4, 1);
    expect_address_edge(&graph, &block->edges[1], ANALYSIS_CFG_EDGE_FALLTHROUGH,
                        ANALYSIS_CFG_TARGET_BLOCK, 4, 1);
    block = expect_block(&graph, 1, 4, 1, 1);
    expect_address_edge(&graph, &block->edges[0], ANALYSIS_CFG_EDGE_BRANCH,
                        ANALYSIS_CFG_TARGET_BLOCK, 4, 1);
    analysis_cfg_destroy(&graph);
}

/** Follow possible call continuations while recording direct and indirect destinations. */
static void test_calls_and_indirect_branches(void) {
    static const uint32_t words[] = {
        0x94000004, /* 2000: bl .+16 */
        0xd63f03c0, /* 2004: blr x30 */
        0xd61f0120, /* 2008: br x9 */
        0xd503201f, /* 200c: nop (unreachable) */
        0xd65f03c0, /* 2010: ret (only reached by call) */
    };
    uint8_t bytes[sizeof(words)];
    store_words(bytes, words, 5);
    segment_t segment = {.vaddr = 0x2000, .memsz = sizeof(bytes), .data = bytes};
    loader_t ldr = {.segments = &segment, .segment_count = 1};
    analysis_cfg_t graph = {0};

    assert(analysis_cfg_build(&ldr, 0x2000, 3, 3, &graph, NULL) == SUCCESS);
    assert(graph.block_count == 3 && graph.instruction_count == 3);
    assert(!graph.instruction_limit_reached && !graph.block_limit_reached);
    const analysis_cfg_block_t *block = expect_block(&graph, 0, 0x2000, 1, 2);
    expect_address_edge(&graph, &block->edges[0], ANALYSIS_CFG_EDGE_CALL,
                        ANALYSIS_CFG_TARGET_CALL_NOT_FOLLOWED, 0x2010, 0);
    expect_address_edge(&graph, &block->edges[1], ANALYSIS_CFG_EDGE_CALL_CONTINUATION,
                        ANALYSIS_CFG_TARGET_BLOCK, 0x2004, 1);
    block = expect_block(&graph, 1, 0x2004, 1, 2);
    expect_register_edge(&block->edges[0], ANALYSIS_CFG_EDGE_CALL, 30);
    expect_address_edge(&graph, &block->edges[1], ANALYSIS_CFG_EDGE_CALL_CONTINUATION,
                        ANALYSIS_CFG_TARGET_BLOCK, 0x2008, 2);
    block = expect_block(&graph, 2, 0x2008, 1, 1);
    expect_register_edge(&block->edges[0], ANALYSIS_CFG_EDGE_BRANCH, 9);
    analysis_cfg_destroy(&graph);
}

/** Check that rejected words stay in the graph and end only the path that reaches them. */
static void test_decode_barriers(void) {
    static const struct {
        uint32_t word;
        analysis_cfg_insn_state_t state;
    } cases[] = {
        {0xd4000001, ANALYSIS_CFG_INSN_UNSUPPORTED},   /* svc #0 */
        {0x52c00000, ANALYSIS_CFG_INSN_UNALLOCATED},  /* movz W with shift 32 */
        {0xa9400000, ANALYSIS_CFG_INSN_UNPREDICTABLE}, /* ldp x0, x0, [x0] */
    };
    uint32_t words[] = {
        0x34000060, /* 3000: cbz w0, .+12 */
        0xd503201f, /* 3004: nop */
        0,          /* 3008: barrier */
        0xd65f00e0, /* 300c: ret x7 */
    };
    uint8_t bytes[sizeof(words)];
    segment_t segment = {.vaddr = 0x3000, .memsz = sizeof(bytes), .data = bytes};
    loader_t ldr = {.segments = &segment, .segment_count = 1};
    analysis_cfg_t graph = {0};

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        words[2] = cases[i].word;
        store_words(bytes, words, 4);
        assert(analysis_cfg_build(&ldr, 0x3000, 4, 3, &graph, NULL) == SUCCESS);
        assert(graph.block_count == 3 && graph.instruction_count == 4);
        assert(!graph.instruction_limit_reached && !graph.block_limit_reached);
        const analysis_cfg_block_t *entry = expect_block(&graph, 0, 0x3000, 1, 2);
        expect_address_edge(&graph, &entry->edges[0], ANALYSIS_CFG_EDGE_BRANCH,
                            ANALYSIS_CFG_TARGET_BLOCK, 0x300c, 1);
        expect_address_edge(&graph, &entry->edges[1], ANALYSIS_CFG_EDGE_FALLTHROUGH,
                            ANALYSIS_CFG_TARGET_BLOCK, 0x3004, 2);
        const analysis_cfg_block_t *other = expect_block(&graph, 1, 0x300c, 1, 1);
        expect_register_edge(&other->edges[0], ANALYSIS_CFG_EDGE_RETURN, 7);
        const analysis_cfg_block_t *blocked = expect_block(&graph, 2, 0x3004, 2, 0);
        assert(graph.instructions[blocked->first_instruction].state == ANALYSIS_CFG_INSN_DECODED);
        const analysis_cfg_insn_t *barrier = &graph.instructions[blocked->first_instruction + 1];
        assert(barrier->state == cases[i].state && barrier->word == cases[i].word);
    }
    analysis_cfg_destroy(&graph);
}

/** Check unreadable edges, partial words, and transactional failures. */
static void test_fetch_failures(void) {
    static const uint32_t words[] = {
        0x54008000, /* 4000: b.eq .+4096 */
        0xd65f03c0, /* 4004: ret */
    };
    uint8_t bytes[sizeof(words)];
    store_words(bytes, words, 2);
    segment_t segments[] = {{.vaddr = 0x4000, .memsz = sizeof(bytes), .data = bytes},
                            {.vaddr = 0x4006, .memsz = 2, .data = bytes + 6}};
    loader_t ldr = {.segments = segments, .segment_count = 1};
    analysis_cfg_t graph = {0};
    err_t err = {0};

    assert(analysis_cfg_build(&ldr, 0x4000, 3, 2, &graph, &err) == SUCCESS);
    assert(graph.instruction_count == 2 && graph.block_count == 2);
    assert(!graph.instruction_limit_reached && !graph.block_limit_reached);
    const analysis_cfg_block_t *entry = expect_block(&graph, 0, 0x4000, 1, 2);
    expect_address_edge(&graph, &entry->edges[0], ANALYSIS_CFG_EDGE_BRANCH,
                        ANALYSIS_CFG_TARGET_UNREADABLE, 0x5000, 0);
    expect_address_edge(&graph, &entry->edges[1], ANALYSIS_CFG_EDGE_FALLTHROUGH,
                        ANALYSIS_CFG_TARGET_BLOCK, 0x4004, 1);
    const analysis_cfg_block_t *other = expect_block(&graph, 1, 0x4004, 1, 1);
    expect_register_edge(&other->edges[0], ANALYSIS_CFG_EDGE_RETURN, 30);

    assert(analysis_cfg_build(&ldr, 0x4000, 2, 2, &graph, NULL) == SUCCESS);
    assert(graph.instruction_count == 1 && graph.instruction_limit_reached);
    entry = expect_block(&graph, 0, 0x4000, 1, 2);
    expect_address_edge(&graph, &entry->edges[0], ANALYSIS_CFG_EDGE_BRANCH,
                        ANALYSIS_CFG_TARGET_UNREADABLE, 0x5000, 0);
    expect_address_edge(&graph, &entry->edges[1], ANALYSIS_CFG_EDGE_FALLTHROUGH,
                        ANALYSIS_CFG_TARGET_INSTRUCTION_LIMIT, 0x4004, 0);

    segments[0].memsz = 6;
    ldr.segment_count = 2;
    assert(analysis_cfg_build(&ldr, 0x4000, 3, 2, &graph, NULL) == SUCCESS);
    assert(graph.instruction_count == 1 && graph.block_count == 1);
    entry = expect_block(&graph, 0, 0x4000, 1, 2);
    expect_address_edge(&graph, &entry->edges[1], ANALYSIS_CFG_EDGE_FALLTHROUGH,
                        ANALYSIS_CFG_TARGET_UNREADABLE, 0x4004, 0);
    const analysis_cfg_insn_t *saved = graph.instructions;
    assert(analysis_cfg_build(&ldr, 0x4004, 3, 2, &graph, &err) == FAILURE);
    assert(err.code == ERR_BAD_INPUT && graph.blocks == entry && graph.instructions == saved);
    assert(analysis_cfg_build(&ldr, 0x4001, 3, 2, &graph, &err) == FAILURE);
    assert(err.code == ERR_BAD_INPUT && graph.blocks == entry && graph.instructions == saved);
    assert(analysis_cfg_build(&ldr, 0x4000, 0, 1, &graph, &err) == FAILURE);
    assert(analysis_cfg_build(&ldr, 0x4000, 1, 0, &graph, &err) == FAILURE);
    assert(analysis_cfg_build(&ldr, 0x4000, ANALYSIS_CFG_MAX_INSTRUCTIONS + 1,
                              1, &graph, &err) == FAILURE);
    assert(analysis_cfg_build(&ldr, 0x4000, 1, ANALYSIS_CFG_MAX_BLOCKS + 1,
                              &graph, &err) == FAILURE);
    assert(graph.blocks == entry && graph.instructions == saved);
    analysis_cfg_destroy(&graph);
}

/** Preserve a high-address barrier and keep numeric address zero a valid target. */
static void test_address_boundaries(void) {
    uint32_t words[] = {0xd503201f, 0xd65f03c0};
    uint8_t bytes[sizeof(words)];
    store_words(bytes, words, 2);
    const uint64_t last = UINT64_MAX - 3;
    segment_t segments[] = {{.vaddr = last, .memsz = 4, .data = bytes},
                            {.vaddr = 0, .memsz = 4, .data = bytes + 4}};
    loader_t ldr = {.segments = segments, .segment_count = 2};
    analysis_cfg_t graph = {0};

    assert(analysis_cfg_build(&ldr, last, 2, 2, &graph, NULL) == SUCCESS);
    assert(graph.instruction_count == 1 && graph.block_count == 1);
    expect_block(&graph, 0, last, 1, 0);
    assert(graph.instructions[0].state == ANALYSIS_CFG_INSN_ADDRESS_OVERFLOW);

    words[0] = 0x14000001; /* b .+4: the decoder resolves this direct target to zero. */
    store_words(bytes, words, 2);
    assert(analysis_cfg_build(&ldr, last, 2, 2, &graph, NULL) == SUCCESS);
    const analysis_cfg_block_t *entry = expect_block(&graph, 0, last, 1, 1);
    expect_address_edge(&graph, &entry->edges[0], ANALYSIS_CFG_EDGE_BRANCH,
                        ANALYSIS_CFG_TARGET_BLOCK, 0, 1);
    expect_block(&graph, 1, 0, 1, 1);
    analysis_cfg_destroy(&graph);
}

/** Exercise a fully occupied discovery budget on a long straight run. */
static void test_maximum_instruction_budget(void) {
    const size_t count = ANALYSIS_CFG_MAX_INSTRUCTIONS;
    uint8_t *bytes = malloc(4 * count);
    assert(bytes != NULL);
    uint32_t nop = 0xd503201f;
    for (size_t i = 0; i < count; i++)
        store_words(bytes + 4 * i, &nop, 1);
    segment_t segment = {.vaddr = 0, .memsz = 4 * count, .data = bytes};
    loader_t ldr = {.segments = &segment, .segment_count = 1};
    analysis_cfg_t graph = {0};

    assert(analysis_cfg_build(&ldr, 0, count, 1, &graph, NULL) == SUCCESS);
    assert(graph.instruction_count == count && graph.block_count == 1);
    assert(graph.instruction_limit_reached && !graph.block_limit_reached);
    const analysis_cfg_block_t *entry = expect_block(&graph, 0, 0, count, 1);
    expect_address_edge(&graph, &entry->edges[0], ANALYSIS_CFG_EDGE_FALLTHROUGH,
                        ANALYSIS_CFG_TARGET_INSTRUCTION_LIMIT, 4 * count, 0);
    analysis_cfg_destroy(&graph);
    free(bytes);
}

/** Verify that the word after ERET needs a separate path to be discovered. */
static void test_exception_return(void) {
    static const uint32_t words[] = {
        0x54000060, /* 6000: b.eq .+12 */
        0xd503201f, /* 6004: nop */
        0xd69f03e0, /* 6008: eret */
        0xd65f03c0, /* 600c: ret */
    };
    uint8_t bytes[sizeof(words)];
    store_words(bytes, words, sizeof(words) / sizeof(words[0]));
    segment_t segment = {.vaddr = 0x6000, .memsz = sizeof(bytes), .data = bytes};
    loader_t ldr = {.segments = &segment, .segment_count = 1};
    analysis_cfg_t graph = {0};

    assert(analysis_cfg_build(&ldr, 0x6004, 4, 4, &graph, NULL) == SUCCESS);
    assert(graph.instruction_count == 2 && graph.block_count == 1);
    const analysis_cfg_block_t *block = expect_block(&graph, 0, 0x6004, 2, 1);
    assert(graph.instructions[1].state == ANALYSIS_CFG_INSN_DECODED);
    assert(block->edges[0].kind == ANALYSIS_CFG_EDGE_EXCEPTION_RETURN);
    assert(block->edges[0].target == ANALYSIS_CFG_TARGET_EXCEPTION_LINK_REGISTER);
    assert(!graph.instruction_limit_reached && !graph.block_limit_reached);

    assert(analysis_cfg_build(&ldr, 0x6000, 4, 4, &graph, NULL) == SUCCESS);
    assert(graph.instruction_count == 4 && graph.block_count == 3);
    block = expect_block(&graph, 0, 0x6000, 1, 2);
    expect_address_edge(&graph, &block->edges[0], ANALYSIS_CFG_EDGE_BRANCH,
                        ANALYSIS_CFG_TARGET_BLOCK, 0x600c, 1);
    expect_address_edge(&graph, &block->edges[1], ANALYSIS_CFG_EDGE_FALLTHROUGH,
                        ANALYSIS_CFG_TARGET_BLOCK, 0x6004, 2);
    block = expect_block(&graph, 1, 0x600c, 1, 1);
    expect_register_edge(&block->edges[0], ANALYSIS_CFG_EDGE_RETURN, 30);
    block = expect_block(&graph, 2, 0x6004, 2, 1);
    assert(block->edges[0].kind == ANALYSIS_CFG_EDGE_EXCEPTION_RETURN);
    assert(block->edges[0].target == ANALYSIS_CFG_TARGET_EXCEPTION_LINK_REGISTER);
    analysis_cfg_destroy(&graph);
}

/** Build from an actual sectionless ELF and retain the result after unload. */
static void test_sectionless_image(void) {
    loader_t ldr = {0};
    analysis_cfg_t graph = {0};
    assert(loader_load_elf(&ldr, "../../data/valid/symbols_no_sections.elf", NULL) == SUCCESS);
    assert(ldr.shdr_count == 0 && ldr.symbol_count == 0);
    assert(analysis_cfg_build(&ldr, ldr.ehdr.e_entry, 1, 1, &graph, NULL) == SUCCESS);
    loader_unload_elf(&ldr);
    assert(graph.block_count == 1 && graph.instruction_count == 1);
    const analysis_cfg_block_t *block = expect_block(&graph, 0, 0x10000, 1, 1);
    expect_register_edge(&block->edges[0], ANALYSIS_CFG_EDGE_RETURN, 30);
    assert(graph.instructions[0].word == 0xd65f03c0);
    analysis_cfg_destroy(&graph);
    assert(graph.blocks == NULL && graph.instructions == NULL);
    assert(graph.block_count == 0 && graph.instruction_count == 0);
    analysis_cfg_destroy(&graph);
}

/** @return Zero after comparing the discovered graphs with the expected edges. */
int main(void) {
    test_shared_tail_and_loop();
    test_duplicate_destinations();
    test_calls_and_indirect_branches();
    test_decode_barriers();
    test_fetch_failures();
    test_address_boundaries();
    test_maximum_instruction_budget();
    test_exception_return();
    test_sectionless_image();
    puts("Bounded A64 CFG discovery: PASSED");
    return 0;
}

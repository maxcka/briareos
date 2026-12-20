#define _XOPEN_SOURCE 700
#include <assert.h>
#include <locale.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>

#include "cli/internal/cfg_graph.h"
#include "cli/internal/interrupt.h"

/**
 * Capture the renderer's UTF-8 bytes and independently check each row's width.
 * @param graph Borrowed CFG fixture.
 * @param columns Maximum width in cells supplied to the renderer.
 * @return Owned NUL-terminated diagram text.
 */
static char *render(const analysis_cfg_t *graph, size_t columns) {
    char *text = NULL;
    size_t length;
    FILE *out = open_memstream(&text, &length);
    assert(out != NULL);
    assert(cli_fprint_cfg_graph(out, NULL, graph, columns, NULL) == SUCCESS);
    assert(fclose(out) == 0);

    mbstate_t state = {0};
    size_t row_width = 0;
    for (const char *at = text; *at != '\0';) {
        wchar_t ch;
        size_t n = mbrtowc(&ch, at, MB_CUR_MAX, &state);
        assert(n != (size_t)-1 && n != (size_t)-2 && n > 0);
        if (ch == L'\n') {
            assert(row_width <= columns);
            row_width = 0;
        } else {
            assert(wcwidth(ch) == 1);
            row_width++;
        }
        at += n;
    }
    assert(row_width == 0 && length != 0);
    return text;
}

/** Check a single block and reject the same diagram in the C locale. */
static void test_single_block(void) {
    analysis_cfg_insn_t insns[] = {{.address = 0x1000, .word = 0xd65f03c0}};
    analysis_cfg_block_t blocks[] = {{.start_address = 0x1000, .instruction_count = 1}};
    analysis_cfg_t graph = {.blocks = blocks, .block_count = 1,
                            .instructions = insns, .instruction_count = 1};
    char *text = render(&graph, 80);
    assert(strcmp(text, "  ┌─────────────┐\n  │ B0 @ 0x1000 │\n"
                        "  │ ret         │\n  └─────────────┘\n") == 0);
    free(text);

    assert(setlocale(LC_CTYPE, "C") != NULL);
    FILE *out = tmpfile();
    assert(out != NULL);
    err_t err = {0};
    assert(cli_fprint_cfg_graph(out, NULL, &graph, 80, &err) == FAILURE);
    assert(strstr(err.msg, "require a UTF-8 locale") != NULL);
    assert(ftell(out) == 0 && fclose(out) == 0);
    assert(setlocale(LC_CTYPE, "C.UTF-8") != NULL);
}

/** Check separate layers along one edge and wrap assembly and barrier text. */
static void test_straight_line(void) {
    analysis_cfg_insn_t insns[] = {
        {.address = 0x1000, .word = 0x9100a820},
        {.address = 0x1004, .word = 0xd4000001, .state = ANALYSIS_CFG_INSN_UNSUPPORTED}
    };
    analysis_cfg_block_t blocks[] = {
        {.start_address = 0x1000, .instruction_count = 1, .edge_count = 1,
         .edges = {{.kind = ANALYSIS_CFG_EDGE_FALLTHROUGH, .target = ANALYSIS_CFG_TARGET_BLOCK,
                    .block_index = 1}}},
        {.start_address = 0x1004, .first_instruction = 1, .instruction_count = 1}
    };
    analysis_cfg_t graph = {.blocks = blocks, .block_count = 2,
                            .instructions = insns, .instruction_count = 2};
    char *text = render(&graph, 22);
    const char *first = strstr(text, "│ B0 @ 0x1000");
    const char *second = strstr(text, "│ B1 @ 0x1004");
    assert(first != NULL && second != NULL && first < second);
    assert(strstr(first, "│ add x0, x1,") != NULL);
    assert(strstr(first, "│ #0x2a") != NULL);
    assert(strstr(second, "│ .inst") != NULL && strstr(second, "│ unsupported") != NULL);
    free(text);
}

/** Ranks place a diamond side by side and preserve IDs after width wrapping. */
static void test_diamond(void) {
    analysis_cfg_insn_t insns[] = {
        {.address = 0x1000, .word = 0x54000040}, {.address = 0x1004, .word = 0xd503201f},
        {.address = 0x1008, .word = 0xd503201f}, {.address = 0x100c, .word = 0xd65f03c0}
    };
    analysis_cfg_block_t blocks[] = {
        {.start_address = 0x1000, .instruction_count = 1, .edge_count = 2,
         .edges = {{.kind = ANALYSIS_CFG_EDGE_BRANCH, .target = ANALYSIS_CFG_TARGET_BLOCK, .block_index = 2},
                   {.kind = ANALYSIS_CFG_EDGE_FALLTHROUGH, .target = ANALYSIS_CFG_TARGET_BLOCK, .block_index = 1}}},
        {.start_address = 0x1004, .first_instruction = 1, .instruction_count = 1, .edge_count = 1,
         .edges = {{.kind = ANALYSIS_CFG_EDGE_FALLTHROUGH, .target = ANALYSIS_CFG_TARGET_BLOCK, .block_index = 3}}},
        {.start_address = 0x1008, .first_instruction = 2, .instruction_count = 1, .edge_count = 1,
         .edges = {{.kind = ANALYSIS_CFG_EDGE_FALLTHROUGH, .target = ANALYSIS_CFG_TARGET_BLOCK, .block_index = 3}}},
        {.start_address = 0x100c, .first_instruction = 3, .instruction_count = 1}
    };
    analysis_cfg_t graph = {.blocks = blocks, .block_count = 4,
                            .instructions = insns, .instruction_count = 4};
    char *wide = render(&graph, 80);
    const char *left = strstr(wide, "│ B1 @ 0x1004");
    const char *right = strstr(wide, "│ B2 @ 0x1008");
    assert(left != NULL && right != NULL && right > left && right < strchr(left, '\n'));
    const char *tail = strstr(right, "│ B3 @ 0x100c");
    assert(tail != NULL && tail > strchr(right, '\n'));
    free(wide);

    char *narrow = render(&graph, 22);
    left = strstr(narrow, "│ B1 @ 0x1004");
    right = strstr(narrow, "│ B2 @ 0x1008");
    assert(left != NULL && right != NULL && right > strchr(left, '\n'));
    free(narrow);
}

typedef struct {
    wchar_t *text;
    wchar_t *rows[128];
    size_t count;
} diagram_rows_t;

/**
 * Split the emitted UTF-8 diagram into independent wide-character rows.
 * @param text Borrowed UTF-8 diagram with a trailing newline.
 * @return Owned wide text with borrowed pointers into its rows.
 */
static diagram_rows_t read_rows(const char *text) {
    diagram_rows_t diagram = {0};
    size_t bytes = strlen(text);
    diagram.text = calloc(bytes + 1, sizeof(*diagram.text));
    assert(diagram.text != NULL && mbstowcs(diagram.text, text, bytes + 1) != (size_t)-1);
    for (wchar_t *line = diagram.text; *line != L'\0';) {
        assert(diagram.count < sizeof(diagram.rows) / sizeof(diagram.rows[0]));
        diagram.rows[diagram.count++] = line;
        wchar_t *end = wcschr(line, L'\n');
        assert(end != NULL);
        *end = L'\0';
        line = end + 1;
    }
    return diagram;
}

/**
 * Read a visible diagram cell, treating the trimmed right margin as blank.
 * @param diagram Borrowed parsed diagram.
 * @param row Row index within the diagram.
 * @param col Nonnegative column index.
 * @return Cell at the supplied location.
 */
static wchar_t at(const diagram_rows_t *diagram, int row, int col) {
    assert(row >= 0 && row < (int)diagram->count && col >= 0);
    if ((size_t)col >= wcslen(diagram->rows[row]))
        return L' ';
    return diagram->rows[row][col];
}

/**
 * Follow a rendered arrow by reading its box-drawing strokes.
 * @param diagram Borrowed parsed diagram.
 * @param source Prefix of the expected source block header.
 * @param marker Conditional route marker or zero for a single outgoing arrow.
 * @param target Prefix of the expected destination block header.
 */
static void expect_arrow(const diagram_rows_t *diagram, const wchar_t *source,
                         wchar_t marker, const wchar_t *target) {
    int y = 0, left = 0;
    for (; y < (int)diagram->count; y++) {
        const wchar_t *header = wcsstr(diagram->rows[y], source);
        if (header != NULL) {
            left = (int)(header - diagram->rows[y]) - 2;
            break;
        }
    }
    assert(y < (int)diagram->count && at(diagram, y, left) == L'│');
    while (at(diagram, y, left) != L'└')
        y++;
    int x = left + 1;
    while (x < (int)wcslen(diagram->rows[y]) && at(diagram, y, x) != L'┘') {
        if (at(diagram, y, x) == L'┬' &&
            (marker == 0 || at(diagram, y + 1, x - 1) == marker || at(diagram, y + 1, x + 1) == marker))
            break;
        x++;
    }
    assert(at(diagram, y, x) == L'┬');

    // Bits represent north, east, south, and west. The check walks the
    // emitted characters without consulting the renderer's coordinates.
    const wchar_t *strokes = L"│─┌┐└┘";
    const unsigned links[] = {5, 10, 6, 12, 3, 9};
    const int dx[] = {0, 1, 0, -1};
    const int dy[] = {-1, 0, 1, 0};
    unsigned heading = 2;
    for (size_t steps = 0; steps < 1024; steps++) {
        y += dy[heading];
        x += dx[heading];
        wchar_t glyph = at(diagram, y, x);
        if (glyph == L'▼') {
            assert(heading == 2 && at(diagram, y + 1, x) == L'┴');
            while (at(diagram, y + 2, x) != L'│')
                x--;
            assert(wcsncmp(diagram->rows[y + 2] + x + 2, target, wcslen(target)) == 0);
            return;
        }
        const wchar_t *stroke = wcschr(strokes, glyph);
        assert(stroke != NULL && *stroke != L'\0');
        unsigned mask = links[stroke - strokes];
        unsigned incoming = 1U << ((heading + 2) % 4);
        assert((mask & incoming) != 0);
        unsigned outgoing = mask ^ incoming;
        heading = 0;
        while (outgoing != (1U << heading))
            heading++;
    }
    assert(!"CFG arrow has no destination");
}

/** Keep both exits visible when the left-aligned taken target is wider. */
static void test_conditional_with_wider_target(void) {
    analysis_cfg_insn_t insns[] = {
        {.address = 0x1000, .word = 0x54000040}, /* b.eq 0x1008 */
        {.address = 0x1008, .word = 0x940003fe}, /* bl 0x2000 */
        {.address = 0x1004, .word = 0xd65f03c0}, /* ret */
    };
    analysis_cfg_block_t blocks[] = {
        {.start_address = 0x1000, .instruction_count = 1, .edge_count = 2,
         .edges = {{.kind = ANALYSIS_CFG_EDGE_BRANCH, .target = ANALYSIS_CFG_TARGET_BLOCK,
                    .block_index = 1},
                   {.kind = ANALYSIS_CFG_EDGE_FALLTHROUGH, .target = ANALYSIS_CFG_TARGET_BLOCK,
                    .block_index = 2}}},
        {.start_address = 0x1008, .first_instruction = 1, .instruction_count = 1, .edge_count = 1,
         .edges = {{.kind = ANALYSIS_CFG_EDGE_CALL, .target = ANALYSIS_CFG_TARGET_CALL_NOT_FOLLOWED,
                    .destination.address = 0x2000}}},
        {.start_address = 0x1004, .first_instruction = 2, .instruction_count = 1},
    };
    analysis_cfg_t graph = {.blocks = blocks, .block_count = 3,
                            .instructions = insns, .instruction_count = 3};
    char *text = render(&graph, 80);
    diagram_rows_t rows = read_rows(text);
    expect_arrow(&rows, L"B0 @", L'T', L"B1 @");
    expect_arrow(&rows, L"B0 @", L'F', L"B2 @");
    free(rows.text);
    free(text);
}

/** Verify that wide diagrams draw all known paths and narrow ones keep references. */
static void test_loop_and_shared_tail(void) {
    loader_t image = {0};
    assert(loader_load_elf(&image, "../../data/valid/cfg_sample.elf", NULL) == SUCCESS);
    analysis_cfg_t graph = {0};
    assert(analysis_cfg_build(&image, 0x1000, 32, 32, &graph, NULL) == SUCCESS);
    char *wide = render(&graph, 90);
    diagram_rows_t rows = read_rows(wide);
    expect_arrow(&rows, L"B0 @", L'T', L"B1 @");
    expect_arrow(&rows, L"B0 @", L'F', L"B2 @");
    expect_arrow(&rows, L"B1 @", 0, L"B3 @");
    expect_arrow(&rows, L"B2 @", 0, L"B3 @");
    expect_arrow(&rows, L"B3 @", 0, L"B4 @");
    expect_arrow(&rows, L"B4 @", L'T', L"B0 @");
    expect_arrow(&rows, L"B4 @", L'F', L"B5 @");
    assert(strstr(wide, "return -> x30 (unresolved)") != NULL);
    free(rows.text);
    free(wide);

    char *narrow = render(&graph, 32);
    assert(strstr(narrow, "F fallthrough -> B5") != NULL);
    size_t arrows = 0;
    for (const char *p = narrow; (p = strstr(p, "▼")) != NULL; p += strlen("▼"))
        arrows++;
    assert(arrows < 7);
    free(narrow);
    analysis_cfg_destroy(&graph);
    loader_unload_elf(&image);
}

/** A self-loop can leave the bottom border and take a side lane to the top. */
static void test_self_loop(void) {
    analysis_cfg_insn_t insns[] = {{.address = 0x1000, .word = 0x14000000}};
    analysis_cfg_block_t blocks[] = {
        {.start_address = 0x1000, .instruction_count = 1, .edge_count = 1,
         .edges = {{.kind = ANALYSIS_CFG_EDGE_BRANCH, .target = ANALYSIS_CFG_TARGET_BLOCK, .block_index = 0}}}
    };
    analysis_cfg_t graph = {.blocks = blocks, .block_count = 1,
                            .instructions = insns, .instruction_count = 1};
    char *text = render(&graph, 80);
    diagram_rows_t rows = read_rows(text);
    expect_arrow(&rows, L"B0 @", 0, L"B0 @");
    free(rows.text);
    free(text);
}

/** Check that all unresolved and truncated edge destinations remain visible. */
static void test_edge_statuses(void) {
    loader_t image = {0};
    analysis_cfg_t graph = {0};
    assert(loader_load_elf(&image, "../../data/valid/cfg_sample.elf", NULL) == SUCCESS);
    assert(analysis_cfg_build(&image, 0x1024, 32, 32, &graph, NULL) == SUCCESS);
    char *calls = render(&graph, 140);
    assert(strstr(calls, "call -> 0x1030 (callee not followed)") != NULL);
    assert(strstr(calls, "call -> x8 (unresolved)") != NULL);
    assert(strstr(calls, "branch -> xzr (unresolved)") != NULL);
    diagram_rows_t rows = read_rows(calls);
    expect_arrow(&rows, L"B0 @", 0, L"B1 @");
    expect_arrow(&rows, L"B1 @", 0, L"B2 @");
    free(rows.text);
    free(calls);

    assert(analysis_cfg_build(&image, 0x1034, 32, 32, &graph, NULL) == SUCCESS);
    char *barrier = render(&graph, 140);
    assert(strstr(barrier, "(unreadable)") != NULL);
    assert(strstr(barrier, ".inst 0xd4000001 // stops path: unsupported") != NULL);
    free(barrier);

    assert(analysis_cfg_build(&image, 0x1000, 2, 32, &graph, NULL) == SUCCESS);
    char *word_limit = render(&graph, 140);
    assert(strstr(word_limit, "fallthrough -> 0x1004 (instruction limit)") != NULL);
    free(word_limit);

    assert(analysis_cfg_build(&image, 0x1000, 32, 1, &graph, NULL) == SUCCESS);
    char *block_limit = render(&graph, 140);
    assert(strstr(block_limit, "branch -> 0x1010 (block limit)") != NULL);
    free(block_limit);

    assert(analysis_cfg_build(&image, 0x106c, 32, 32, &graph, NULL) == SUCCESS);
    char *exception = render(&graph, 140);
    assert(strstr(exception, "exception return -> ELR_ELx (unresolved)") != NULL);
    free(exception);
    analysis_cfg_destroy(&graph);
    loader_unload_elf(&image);
}

/**
 * Require an actionable refusal before any rows reach the output stream.
 * @param graph Borrowed CFG fixture.
 * @param columns Available terminal cells.
 * @param code Expected error code.
 * @param diagnostic Expected diagnostic fragment.
 */
static void expect_refusal(const analysis_cfg_t *graph, size_t columns,
                           err_code_t code, const char *diagnostic) {
    FILE *out = tmpfile();
    assert(out != NULL);
    err_t err = {0};
    assert(cli_fprint_cfg_graph(out, NULL, graph, columns, &err) == FAILURE);
    assert(err.code == code && strstr(err.msg, diagnostic) != NULL);
    assert(ftell(out) == 0 && fclose(out) == 0);
}

/** Exercise each resource limit, cancellation, and a failing output stream. */
static void test_render_failures(void) {
    enum { WORDS = 4096, TREE_BLOCKS = 63, CHAIN_BLOCKS = 180 };
    analysis_cfg_insn_t *insns = calloc(WORDS, sizeof(*insns));
    analysis_cfg_block_t *blocks = calloc(CHAIN_BLOCKS, sizeof(*blocks));
    assert(insns != NULL && blocks != NULL);
    for (size_t i = 0; i < WORDS; i++)
        insns[i].word = 0xd503201f;  // nop
    blocks[0].instruction_count = WORDS;
    analysis_cfg_t graph = {.blocks = blocks, .block_count = 1,
                            .instructions = insns, .instruction_count = WORDS};
    expect_refusal(&graph, 19, ERR_BAD_INPUT, "wider terminal");
    expect_refusal(&graph, 80, ERR_BAD_INPUT, "exceeds 4096 rows");

    // A wide binary tree with one tall leaf fits the row limit but would
    // occupy too many canvas cells.
    graph.block_count = TREE_BLOCKS;
    graph.instruction_count = 3072;
    for (size_t i = 0; i < TREE_BLOCKS; i++) {
        blocks[i].first_instruction = i;
        blocks[i].instruction_count = 1;
        if (2 * i + 2 < TREE_BLOCKS) {
            blocks[i].edge_count = 2;
            blocks[i].edges[0] = (analysis_cfg_edge_t){
                .kind = ANALYSIS_CFG_EDGE_BRANCH, .target = ANALYSIS_CFG_TARGET_BLOCK,
                .block_index = 2 * i + 1
            };
            blocks[i].edges[1] = (analysis_cfg_edge_t){
                .kind = ANALYSIS_CFG_EDGE_FALLTHROUGH, .target = ANALYSIS_CFG_TARGET_BLOCK,
                .block_index = 2 * i + 2
            };
        }
    }
    blocks[TREE_BLOCKS - 1].instruction_count = graph.instruction_count - TREE_BLOCKS + 1;
    expect_refusal(&graph, 600, ERR_BAD_INPUT, "exceeds 524288 cells");

    // Each block in the narrow chain tries a back edge to the same entry.
    // Blocked paths still consume a share of the routing budget.
    graph.block_count = CHAIN_BLOCKS;
    graph.instruction_count = CHAIN_BLOCKS;
    for (size_t i = 0; i < CHAIN_BLOCKS; i++) {
        blocks[i] = (analysis_cfg_block_t){
            .first_instruction = i, .instruction_count = 1,
            .edge_count = i + 1 < CHAIN_BLOCKS ? 2 : 1,
            .edges = {
                {.kind = ANALYSIS_CFG_EDGE_BRANCH, .target = ANALYSIS_CFG_TARGET_BLOCK,
                 .block_index = 0},
                {.kind = ANALYSIS_CFG_EDGE_FALLTHROUGH, .target = ANALYSIS_CFG_TARGET_BLOCK,
                 .block_index = i + 1}
            }
        };
    }
    expect_refusal(&graph, 24, ERR_BAD_INPUT, "exceeds the routing limit");

    assert(cli_interrupt_init(NULL) == SUCCESS && raise(SIGINT) == 0);
    expect_refusal(&graph, 80, ERR_INTERRUPTED, "diagram cancelled");
    cli_interrupt_clear();
    assert(cli_interrupt_shutdown(NULL) == SUCCESS);

    blocks[0].edge_count = 0;
    graph.block_count = 1;
    graph.instruction_count = 1;
    FILE *full = fopen("/dev/full", "w");
    assert(full != NULL && setvbuf(full, NULL, _IONBF, 0) == 0);
    err_t err = {0};
    assert(cli_fprint_cfg_graph(full, NULL, &graph, 80, &err) == FAILURE && err.code == ERR_IO);
    assert(fclose(full) == 0);
    free(blocks);
    free(insns);
}

/** @return Zero after verifying diagrams and their failure paths. */
int main(void) {
    assert(setlocale(LC_CTYPE, "C.UTF-8") != NULL);
    test_single_block();
    test_straight_line();
    test_diamond();
    test_conditional_with_wider_target();
    test_loop_and_shared_tail();
    test_self_loop();
    test_edge_statuses();
    test_render_failures();
    puts("CLI CFG diagram layout and edges: PASSED");
    return 0;
}

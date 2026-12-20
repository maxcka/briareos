#include <assert.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cli/internal/cfg.h"
#include "cli/internal/cfg_graph.h"

/** Check plain and graph requests, argument order, and instruction bounds. */
static void test_parsing(void) {
    char *plain[] = {"main"};
    char *limited[] = {"0x1000", "0x1000"};
    char *graph[] = {"main", "--graph"};
    char *limited_graph[] = {"main+4", "1", "--graph"};
    cli_cfg_args_t args;
    assert(cli_cfg_parse_args(1, plain, &args, NULL) == SUCCESS);
    assert(args.entry == plain[0] && args.instruction_limit == 256 && !args.graph);
    assert(cli_cfg_parse_args(2, limited, &args, NULL) == SUCCESS);
    assert(args.entry == limited[0] && args.instruction_limit == 4096 && !args.graph);
    assert(cli_cfg_parse_args(2, graph, &args, NULL) == SUCCESS);
    assert(args.entry == graph[0] && args.instruction_limit == 256 && args.graph);
    assert(cli_cfg_parse_args(3, limited_graph, &args, NULL) == SUCCESS);
    assert(args.entry == limited_graph[0] && args.instruction_limit == 1 && args.graph);

    const struct {
        int count;
        char *tokens[4];
    } invalid[] = {
        {0, {NULL}}, {1, {"--graph"}}, {2, {"--graph", "main"}},
        {2, {"main", "--other"}}, {3, {"main", "--graph", "1"}},
        {3, {"main", "--graph", "--graph"}}, {3, {"main", "0", "--graph"}},
        {3, {"main", "4097", "--graph"}}, {3, {"main", "-1", "--graph"}},
        {4, {"main", "1", "--graph", "extra"}}
    };
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
        err_t err = {0};
        assert(cli_cfg_parse_args(invalid[i].count, invalid[i].tokens, &args, &err) == FAILURE);
        assert(err.code == ERR_BAD_INPUT);
        assert(args.entry == limited_graph[0] && args.instruction_limit == 1 && args.graph);
    }
}

/** Verify the same locale initialization used by the CLI in both test locales. */
static void test_locale(void) {
    err_t err = {0};
    assert(setenv("LC_ALL", "C", 1) == 0);
    assert(setlocale(LC_CTYPE, "") != NULL);
    assert(cli_cfg_graph_check_locale(&err) == FAILURE);
    assert(err.code == ERR_BAD_INPUT);
    assert(strcmp(err.msg, "CFG diagrams require a UTF-8 locale with single-column graph glyphs") == 0);

    assert(setenv("LC_ALL", "C.UTF-8", 1) == 0);
    assert(setlocale(LC_CTYPE, "") != NULL);
    assert(cli_cfg_graph_check_locale(NULL) == SUCCESS);
}

/** @return Zero after argument and locale checks pass. */
int main(void) {
    test_parsing();
    test_locale();
    puts("CLI CFG options and graph locale: PASSED");
    return 0;
}

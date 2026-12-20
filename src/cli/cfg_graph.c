/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#define _POSIX_C_SOURCE 200809L

#include <inttypes.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "cli/internal/cfg.h"
#include "cli/internal/cfg_graph.h"
#include "cli/internal/interrupt.h"

/*
 * Render an analysis CFG as a grid of single-column terminal glyphs. First
 * measure and place every box, then route resolved edges around the boxes
 * and previously drawn strokes. The edge labels inside each box also let
 * the reader follow connections that have no clear path through the grid.
 */

enum {
    BOX_PADDING = 2,  /* Border and one space on each side. */
    SIDE_MARGIN = 2,
    TOP_MARGIN = 2,
    COLUMN_GAP = 4,
    ROW_GAP = 4,
    MAX_ROWS = 4096,
    MAX_CELLS = 512 * 1024,
    MAX_ROUTE_CELLS = 1024 * 1024
};

/* Combine two direction bits to select a straight stroke or corner. */
enum {
    NORTH = 1,
    EAST = 2,
    SOUTH = 4,
    WEST = 8
};

typedef struct {
    char *text;
    size_t width;
    size_t height;
    size_t x;
    size_t y;
    size_t depth;
} graph_box_t;

typedef struct {
    size_t index;
    size_t depth;
} graph_layer_entry_t;

typedef struct {
    wchar_t *cells;
    size_t width;
    size_t height;
} graph_canvas_t;

typedef struct {
    size_t x;
    size_t y;
} graph_point_t;

/*
 * The first point is a bottom-border exit and the last is a top-border
 * entry. Consecutive waypoints share a row or a column.
 */
typedef struct {
    graph_point_t points[6];
    size_t count;
} graph_route_t;

/**
 * Turn a pending CLI interrupt into a renderer diagnostic.
 * @param err Optional diagnostic for cancelled rendering.
 * @return True if the current render should stop.
 */
static bool graph_interrupted(err_t *err) {
    if (!cli_interrupt_requested())
        return false;
    err_set(err, ERR_INTERRUPTED, "CFG diagram cancelled");
    return true;
}

/**
 * Locate one cell in a successfully allocated diagram canvas.
 * @param canvas Borrowed canvas.
 * @param x Column in cells.
 * @param y Row in cells.
 * @return Borrowed cell at the supplied in-bounds coordinates.
 */
static wchar_t *cell(const graph_canvas_t *canvas, size_t x, size_t y) {
    return &canvas->cells[y * canvas->width + x];
}

/**
 * Order by shortest distance from the entry, then by stable block index.
 * @param left First layer entry.
 * @param right Second layer entry.
 * @return Negative, zero, or positive for qsort ordering.
 */
static int compare_layer_entries(const void *left, const void *right) {
    const graph_layer_entry_t *a = left;
    const graph_layer_entry_t *b = right;
    if (a->depth != b->depth)
        return a->depth < b->depth ? -1 : 1;
    if (a->index != b->index)
        return a->index < b->index ? -1 : 1;
    return 0;
}

/**
 * Compute shortest resolved-edge distances and order boxes for placement.
 *
 * @param graph Borrowed graph whose entry is block zero.
 * @param boxes Writable records indexed by analysis block ID.
 * @param order Caller-owned array of graph->block_count entries, filled here.
 * @param err Optional diagnostic for cancellation, invalid edges, or
 *            unreachable blocks.
 * @return SUCCESS or FAILURE.
 */
static int assign_layers(const analysis_cfg_t *graph, graph_box_t *boxes,
                         graph_layer_entry_t *order, err_t *err) {
    for (size_t i = 0; i < graph->block_count; i++)
        boxes[i].depth = SIZE_MAX;
    boxes[0].depth = 0;
    order[0] = (graph_layer_entry_t){0, 0};

    // Use order as a FIFO queue until all layers are assigned. A block gets
    // its depth when enqueued, so a shared target or loop cannot queue it
    // twice. The first visit is its shortest resolved-edge distance from B0.
    size_t queued = 1;
    for (size_t i = 0; i < queued; i++) {
        if (graph_interrupted(err))
            return FAILURE;
        const analysis_cfg_block_t *block = &graph->blocks[order[i].index];
        if (block->edge_count > sizeof(block->edges) / sizeof(block->edges[0])) {
            err_set(err, ERR_BAD_INPUT, "invalid CFG block edge count");
            return FAILURE;
        }
        for (size_t j = 0; j < block->edge_count; j++) {
            const analysis_cfg_edge_t *edge = &block->edges[j];
            if (edge->target != ANALYSIS_CFG_TARGET_BLOCK)
                continue;
            size_t target = edge->block_index;
            if (target >= graph->block_count) {
                err_set(err, ERR_BAD_INPUT, "invalid CFG edge target");
                return FAILURE;
            }
            if (boxes[target].depth == SIZE_MAX) {
                size_t depth = order[i].depth + 1;
                boxes[target].depth = depth;
                order[queued++] = (graph_layer_entry_t){target, depth};
            }
        }
    }
    if (queued != graph->block_count) {
        err_set(err, ERR_BAD_INPUT, "CFG contains a block unreachable from its entry");
        return FAILURE;
    }

    // Sort the placement order while keeping boxes indexed by block ID.
    qsort(order, queued, sizeof(*order), compare_layer_entries);
    return SUCCESS;
}

/**
 * Identify each exit of a conditional block for both its label and route.
 *
 * @param block Borrowed block with outgoing edges.
 * @param index Index of the edge being labeled.
 * @return T for a conditional taken branch, F for its fallthrough, or zero.
 */
static char edge_marker(const analysis_cfg_block_t *block, size_t index) {
    if (block->edge_count != 2)
        return '\0';
    analysis_cfg_edge_kind_t kind = block->edges[index].kind;
    analysis_cfg_edge_kind_t other = block->edges[1 - index].kind;
    if (kind == ANALYSIS_CFG_EDGE_BRANCH && other == ANALYSIS_CFG_EDGE_FALLTHROUGH)
        return 'T';
    if (kind == ANALYSIS_CFG_EDGE_FALLTHROUGH && other == ANALYSIS_CFG_EDGE_BRANCH)
        return 'F';
    return '\0';
}

/**
 * Capture one block's printable header, instructions, and outgoing edges.
 *
 * The saved text is used to measure and draw the box. Every edge gets a
 * label even when routing cannot give it a stroke.
 *
 * @param ldr Borrowed image for import labels, or NULL.
 * @param graph Borrowed graph with a validated instruction slice for this block.
 * @param index Block index used in the header.
 * @param box Caller-owned record receiving owned text, including on failure.
 * @param err Optional diagnostic for allocation, decoding or stream failure.
 * @return SUCCESS or FAILURE.
 */
static int capture_box(loader_t *ldr, const analysis_cfg_t *graph, size_t index,
                        graph_box_t *box, err_t *err) {
    const analysis_cfg_block_t *block = &graph->blocks[index];
    size_t length;
    FILE *stream = open_memstream(&box->text, &length);
    if (stream == NULL) {
        errno_set(err, ERR_HEAP, "failed to allocate CFG block text");
        return FAILURE;
    }

    int result = SUCCESS;
    if (fprintf(stream, "B%zu @ 0x%" PRIx64 "\n", index, block->start_address) < 0) {
        errno_set(err, ERR_IO, "failed to format CFG block header");
        result = FAILURE;
    }
    for (size_t i = 0; i < block->instruction_count && result == SUCCESS; i++) {
        if (graph_interrupted(err)) {
            result = FAILURE;
            break;
        }
        result = cli_fprint_cfg_instruction(stream, &graph->instructions[block->first_instruction + i], err);
    }
    for (size_t i = 0; i < block->edge_count && result == SUCCESS; i++) {
        char marker = edge_marker(block, i);
        if ((marker != '\0' && fprintf(stream, "%c ", marker) < 0) ||
            cli_fprint_cfg_edge(stream, ldr, &block->edges[i], true) != SUCCESS) {
            errno_set(err, ERR_IO, "failed to format CFG diagram edge");
            result = FAILURE;
        }
    }
    if (fclose(stream) == EOF && result == SUCCESS) {
        errno_set(err, ERR_IO, "failed to finish CFG block text");
        result = FAILURE;
    }
    return result;
}

/**
 * Find the length of the next printable portion of an ASCII text line.
 *
 * Split at a field separator if possible. A field longer than the box is
 * split at the cell boundary so every character can still be displayed.
 *
 * @param line Borrowed start of the unrendered portion.
 * @param length Remaining cells in the logical line.
 * @param width Available cells inside the box, at least one.
 * @return Cells to display before wrapping.
 */
static size_t wrap_length(const char *line, size_t length, size_t width) {
    if (length <= width)
        return length;
    for (size_t n = width; n > 0; n--) {
        if (line[n] == ' ')
            return n;
    }
    return width;
}

/**
 * Measure a box's ASCII body or write it into canvas cells.
 *
 * The same wrapping pass is used for measurement and painting. The A64
 * formatter emits ASCII, so a body byte occupies one display cell.
 *
 * @param text Borrowed newline-terminated block text.
 * @param width Interior width in cells.
 * @param canvas Optional canvas. When supplied, the entire text area fits.
 * @param x First text column when painting.
 * @param y First text row when painting.
 * @return Number of display rows consumed.
 */
static size_t wrap_text(const char *text, size_t width, const graph_canvas_t *canvas,
                        size_t x, size_t y) {
    size_t rows = 0;
    for (const char *line = text; *line != '\0';) {
        const char *end = strchr(line, '\n');
        do {
            size_t take = wrap_length(line, (size_t)(end - line), width);
            if (canvas != NULL) {
                for (size_t i = 0; i < take; i++)
                    *cell(canvas, x + i, y + rows) = (unsigned char)line[i];
            }
            rows++;
            line += take;
            // Skip separators before starting the next row of this line.
            while (line < end && *line == ' ')
                line++;
        } while (line < end);
        line = end + 1;
    }
    return rows;
}

/**
 * Fit the captured text to the maximum interior width of a diagram box.
 * @param box Caller-owned text and dimensions.
 * @param max_width Maximum interior width in cells.
 */
static void measure_box(graph_box_t *box, size_t max_width) {
    size_t widest = 0;
    for (const char *line = box->text; *line != '\0';) {
        const char *end = strchr(line, '\n');
        size_t width = (size_t)(end - line);
        if (width > widest)
            widest = width;
        line = end + 1;
    }
    size_t width = widest < max_width ? widest : max_width;
    box->width = width + 2 * BOX_PADDING;
    box->height = wrap_text(box->text, width, NULL, 0, 0) + 2;
}

/**
 * Place boxes in layer order, packing each layer into width-bounded rows.
 *
 * @param boxes Caller-owned measured records. Coordinates are filled here.
 * @param order Borrowed block indices ordered by layer and then block index.
 * @param count Number of boxes, at least one.
 * @param columns Available diagram width in terminal cells.
 * @param canvas Caller-owned record receiving dimensions, without allocation.
 * @param err Optional diagnostic for cancellation or exceeding the row limit.
 * @return SUCCESS or FAILURE.
 */
static int place_boxes(graph_box_t *boxes, const graph_layer_entry_t *order, size_t count,
                       size_t columns, graph_canvas_t *canvas, err_t *err) {
    size_t x = SIDE_MARGIN;
    size_t y = TOP_MARGIN;
    size_t height = 0;  // Height of the tallest box in the current row.
    size_t rightmost = SIDE_MARGIN;
    size_t right_bound = columns - SIDE_MARGIN;

    for (size_t i = 0; i < count; i++) {
        if (graph_interrupted(err))
            return FAILURE;
        graph_box_t *box = &boxes[order[i].index];
        // A new layer or a full row moves placement below every box in
        // the current row, leaving a gap for routing.
        if (i > 0 && (order[i].depth != order[i - 1].depth || box->width > right_bound - x)) {
            y += height + ROW_GAP;
            height = 0;
            x = SIDE_MARGIN;
        }
        if (y > MAX_ROWS - ROW_GAP || box->height > MAX_ROWS - y - ROW_GAP) {
            err_set(err, ERR_BAD_INPUT,
                    "CFG diagram exceeds %d rows. Use a smaller instruction limit or a wider terminal",
                    MAX_ROWS);
            return FAILURE;
        }
        box->x = x;
        box->y = y;
        size_t right = x + box->width;
        if (right > rightmost)
            rightmost = right;
        // Cap the next start at right_bound so the remaining width stays
        // valid even when the row has too little room for the full gap.
        x = right_bound - right < COLUMN_GAP ? right_bound : right + COLUMN_GAP;
        if (box->height > height)
            height = box->height;
    }
    // Keep a gap below the last row so back edges can leave its boxes.
    canvas->height = y + height + ROW_GAP;
    canvas->width = rightmost + SIDE_MARGIN;
    return SUCCESS;
}

/**
 * Draw one rectangle and its wrapped body in a blank section of the canvas.
 * @param canvas Caller-owned allocated canvas.
 * @param box Borrowed box with finalized dimensions and coordinates.
 */
static void draw_box(const graph_canvas_t *canvas, const graph_box_t *box) {
    size_t right = box->x + box->width - 1;
    size_t bottom = box->y + box->height - 1;
    *cell(canvas, box->x, box->y) = CLI_CFG_GRAPH_TOP_LEFT;
    *cell(canvas, right, box->y) = CLI_CFG_GRAPH_TOP_RIGHT;
    *cell(canvas, box->x, bottom) = CLI_CFG_GRAPH_BOTTOM_LEFT;
    *cell(canvas, right, bottom) = CLI_CFG_GRAPH_BOTTOM_RIGHT;
    for (size_t x = box->x + 1; x < right; x++) {
        *cell(canvas, x, box->y) = CLI_CFG_GRAPH_HORIZONTAL;
        *cell(canvas, x, bottom) = CLI_CFG_GRAPH_HORIZONTAL;
    }
    for (size_t y = box->y + 1; y < bottom; y++) {
        *cell(canvas, box->x, y) = CLI_CFG_GRAPH_VERTICAL;
        *cell(canvas, right, y) = CLI_CFG_GRAPH_VERTICAL;
    }

    wrap_text(box->text, box->width - 2 * BOX_PADDING, canvas, box->x + BOX_PADDING, box->y + 1);
}

/**
 * Compare two diagram cells.
 * @param a First cell.
 * @param b Second cell.
 * @return True if the two points describe the same cell.
 */
static bool same_point(graph_point_t a, graph_point_t b) {
    return a.x == b.x && a.y == b.y;
}

/**
 * Find the cardinal direction toward another cell on the same axis.
 * @param from Current cell.
 * @param to Distinct cell in the same row or column.
 * @return One direction bit.
 */
static unsigned direction(graph_point_t from, graph_point_t to) {
    if (from.x != to.x)
        return from.x < to.x ? EAST : WEST;
    return from.y < to.y ? SOUTH : NORTH;
}

/**
 * Advance by one cell along a horizontal or vertical route segment.
 * @param from Current cell.
 * @param to End cell, distinct from from and on the same axis.
 * @return Next cell along the segment.
 */
static graph_point_t step_towards(graph_point_t from, graph_point_t to) {
    switch (direction(from, to)) {
        case NORTH: from.y--; break;
        case EAST: from.x++; break;
        case SOUTH: from.y++; break;
        case WEST: from.x--; break;
    }
    return from;
}

/**
 * Select a stroke or corner joining the incoming and outgoing directions.
 * @param links Pair of direction bits for this cell.
 * @return Single-column stroke, or zero for a U-turn.
 */
static wchar_t route_glyph(unsigned links) {
    switch (links) {
        case NORTH | SOUTH: return CLI_CFG_GRAPH_VERTICAL;
        case EAST | WEST: return CLI_CFG_GRAPH_HORIZONTAL;
        case NORTH | EAST: return CLI_CFG_GRAPH_BOTTOM_LEFT;
        case NORTH | WEST: return CLI_CFG_GRAPH_BOTTOM_RIGHT;
        case SOUTH | EAST: return CLI_CFG_GRAPH_TOP_LEFT;
        case SOUTH | WEST: return CLI_CFG_GRAPH_TOP_RIGHT;
        default: return L'\0';
    }
}

/**
 * Check or paint an orthogonal route between two box ports.
 *
 * A successful probe checks every cell before painting begins. The two
 * endpoints must be unused horizontal borders, and every other cell must
 * be empty. This keeps each arrow distinct from boxes and other arrows.
 *
 * @param canvas Caller-owned diagram.
 * @param route Borrowed path with distinct endpoints and no self-crossings.
 * @param paint True to draw a successfully probed path.
 * @return True if the route fits.
 */
static bool trace_route(const graph_canvas_t *canvas, const graph_route_t *route, bool paint) {
    graph_point_t source = route->points[0];
    graph_point_t destination = route->points[route->count - 1];
    graph_point_t here = source;
    graph_point_t previous = here;
    // Keep previous across segment boundaries. At a bend the two neighboring
    // cells determine the corner glyph. Coincident waypoints need no steps.
    for (size_t i = 1; i < route->count; i++) {
        while (!same_point(here, route->points[i])) {
            graph_point_t next = step_towards(here, route->points[i]);
            wchar_t *slot = cell(canvas, here.x, here.y);
            bool at_source = same_point(here, source);
            wchar_t glyph;
            if (at_source)
                glyph = CLI_CFG_GRAPH_EXIT;
            else if (same_point(next, destination))
                glyph = CLI_CFG_GRAPH_ARROW;
            else
                glyph = route_glyph(direction(here, previous) | direction(here, next));

            if (paint)
                *slot = glyph;
            else if (glyph == L'\0' || *slot != (at_source ? CLI_CFG_GRAPH_HORIZONTAL : L' '))
                return false;
            previous = here;
            here = next;
        }
    }

    // The final border cell gets the entry junction under the arrowhead.
    wchar_t *last = cell(canvas, destination.x, destination.y);
    if (paint)
        *last = CLI_CFG_GRAPH_ENTRY;
    else if (*last != CLI_CFG_GRAPH_HORIZONTAL)
        return false;
    return true;
}

/**
 * Test whether a proposed label would overlap a stroke in this route.
 * @param route Borrowed path of horizontal and vertical segments.
 * @param point Candidate label position.
 * @return True if point is on one of the path segments.
 */
static bool route_contains(const graph_route_t *route, graph_point_t point) {
    for (size_t i = 1; i < route->count; i++) {
        graph_point_t a = route->points[i - 1];
        graph_point_t b = route->points[i];
        size_t left = a.x < b.x ? a.x : b.x;
        size_t right = a.x > b.x ? a.x : b.x;
        size_t top = a.y < b.y ? a.y : b.y;
        size_t bottom = a.y > b.y ? a.y : b.y;
        if (left <= point.x && point.x <= right && top <= point.y && point.y <= bottom)
            return true;
    }
    return false;
}

/**
 * Paint a route only if the strokes and any conditional marker fit.
 *
 * Charge the full candidate length for each of the two possible passes.
 * This bounds work even when long routes repeatedly collide.
 *
 * @param canvas Caller-owned diagram.
 * @param route Borrowed candidate path.
 * @param marker ASCII T or F, or zero for an unmarked route.
 * @param remaining Budget for route cell visits, set to zero on exhaustion.
 * @return True if the route was drawn. If false, the canvas is unchanged.
 */
static bool try_route(const graph_canvas_t *canvas, const graph_route_t *route, char marker,
                      size_t *remaining) {
    if (*remaining == 0 || cli_interrupt_requested())
        return false;
    size_t cells = 1;  // Count the starting cell plus one for each step.
    for (size_t i = 1; i < route->count; i++) {
        graph_point_t a = route->points[i - 1];
        graph_point_t b = route->points[i];
        cells += a.x > b.x ? a.x - b.x : b.x - a.x;
        cells += a.y > b.y ? a.y - b.y : b.y - a.y;
    }
    if (cells * 2 >= *remaining) {
        *remaining = 0;
        return false;
    }
    *remaining -= cells * 2;
    if (!trace_route(canvas, route, false))
        return false;
    graph_point_t source = route->points[0];
    graph_point_t label = {source.x + 1, source.y + 1};
    if (marker != '\0') {
        // Try both sides of the first cell below the source. Check the
        // candidate path too because it has yet to be painted on the canvas.
        if (*cell(canvas, label.x, label.y) != L' ' || route_contains(route, label))
            label.x = source.x - 1;
        if (*cell(canvas, label.x, label.y) != L' ' || route_contains(route, label))
            return false;
    }
    trace_route(canvas, route, true);
    if (marker != '\0')
        *cell(canvas, label.x, label.y) = (wchar_t)marker;
    return true;
}

/**
 * Pick a border port in preferred-side, center, opposite-side order.
 *
 * Favor the side facing the other box's center. Aligned centers use the
 * left side first.
 *
 * @param box Borrowed box with room for a port between its corners.
 * @param other_center Column of the other box's center.
 * @param index Candidate index from zero through two.
 * @return Column on the interior of the border.
 */
static size_t port_column(const graph_box_t *box, size_t other_center, size_t index) {
    size_t center = box->x + box->width / 2;
    size_t left = box->x + 1;
    size_t right = box->x + box->width - 2;
    if (index == 1)
        return center;
    bool near_right = other_center > center;
    return (index == 0 && near_right) || (index == 2 && !near_right) ? right : left;
}

/**
 * Draw the first usable route between a source and destination box.
 *
 * Try each pair of border columns in preference order. For each pair,
 * try paths through the row gap before trying the side margins. A side
 * path lets a loop leave below the source and enter above the target.
 * Prefer an aligned exit if the preferred entry column matches an inside
 * corner of the source. This avoids routing across another exit port.
 * If none fit, the source box still has the edge's destination label.
 *
 * @param canvas Caller-owned diagram with the boxes and prior edges drawn.
 * @param source Borrowed source box.
 * @param target Borrowed target box.
 * @param marker ASCII T or F for a conditional edge, otherwise zero.
 * @param remaining Shared budget for candidate route cell visits.
 */
static void draw_edge_route(const graph_canvas_t *canvas, const graph_box_t *source,
                            const graph_box_t *target, char marker, size_t *remaining) {
    const size_t source_bottom = source->y + source->height - 1;
    const size_t source_center = source->x + source->width / 2;
    const size_t preferred_entry = port_column(target, source_center, 0);
    size_t exit_reference = target->x + target->width / 2;
    if (preferred_entry == source->x + 1 || preferred_entry == source->x + source->width - 2)
        exit_reference = preferred_entry;
    // Another pair of ports may avoid a blocked path or a border cell
    // already occupied by an earlier edge.
    for (size_t i = 0; i < 3; i++) {
        size_t x = port_column(source, exit_reference, i);
        for (size_t j = 0; j < 3; j++) {
            size_t target_x = port_column(target, source_center, j);
            graph_point_t start = {x, source_bottom};
            graph_point_t end = {target_x, target->y};
            if (end.y > source_bottom) {
                // Try a horizontal turn on the first few rows below the
                // source, leaving a vertical step for the arrowhead.
                for (size_t gap = 1; gap < ROW_GAP; gap++) {
                    size_t channel = source_bottom + gap;
                    if (channel >= end.y - 1)
                        break;
                    // Down, across, then down again. With aligned ports,
                    // the middle segment has zero length.
                    graph_route_t route = {
                        .points = {start, {x, channel}, {target_x, channel}, end},
                        .count = 4
                    };
                    if (try_route(canvas, &route, marker, remaining))
                        return;
                }
            }

            // Turn toward the margin two rows below the exit, then back
            // toward the target two rows above its entry.
            const size_t exit_row = source_bottom + 2;
            const size_t entry_row = target->y - 2;
            // Turning out and back on the same row would retrace cells.
            if (entry_row == exit_row)
                continue;
            for (size_t side = 0; side < 2; side++) {
                size_t lane = side == 0 ? 0 : canvas->width - 1;
                // Follow the outermost column past intervening boxes.
                graph_route_t route = {
                    .points = {start, {x, exit_row}, {lane, exit_row},
                               {lane, entry_row}, {target_x, entry_row}, end},
                    .count = 6
                };
                if (try_route(canvas, &route, marker, remaining))
                    return;
            }
        }
    }
}

/**
 * Route the resolved edges in stable block and edge order.
 *
 * Each successful route occupies cells that subsequent routes have to
 * avoid. The order keeps those choices reproducible.
 *
 * @param canvas Caller-owned canvas containing all boxes.
 * @param graph Borrowed validated analysis graph.
 * @param boxes Borrowed positions indexed by analysis block ID.
 * @param err Optional diagnostic for cancellation or exhausting the budget.
 * @return SUCCESS or FAILURE.
 */
static int draw_routes(const graph_canvas_t *canvas, const analysis_cfg_t *graph,
                       const graph_box_t *boxes, err_t *err) {
    size_t remaining = MAX_ROUTE_CELLS;
    for (size_t i = 0; i < graph->block_count; i++) {
        if (graph_interrupted(err))
            return FAILURE;
        const analysis_cfg_block_t *block = &graph->blocks[i];
        for (size_t j = 0; j < block->edge_count; j++) {
            const analysis_cfg_edge_t *edge = &block->edges[j];
            if (edge->target != ANALYSIS_CFG_TARGET_BLOCK)
                continue;
            draw_edge_route(canvas, &boxes[i], &boxes[edge->block_index],
                            edge_marker(block, j), &remaining);
            if (remaining == 0) {
                err_set(err, ERR_BAD_INPUT,
                        "CFG diagram exceeds the routing limit. Use a smaller instruction limit");
                return FAILURE;
            }
        }
    }
    return SUCCESS;
}

/**
 * Write the canvas as UTF-8, trimming the unused outer rows and right margin.
 *
 * @param out Borrowed byte-oriented output stream.
 * @param canvas Borrowed initialized canvas under the checked UTF-8 locale.
 * @param err Optional output for stream and character conversion failures.
 * @return SUCCESS or FAILURE, possibly with partial output.
 */
static int print_canvas(FILE *out, const graph_canvas_t *canvas, err_t *err) {
    size_t blank_rows = 0;
    bool started = false;
    for (size_t y = 0; y < canvas->height; y++) {
        if (graph_interrupted(err))
            return FAILURE;
        size_t width = canvas->width;
        while (width > 0 && *cell(canvas, width - 1, y) == L' ')
            width--;
        if (width == 0) {
            // Keep blank rows between drawn rows. Delaying their write
            // here trims unused rows at both ends of the canvas.
            if (started)
                blank_rows++;
            continue;
        }
        started = true;
        for (; blank_rows > 0; blank_rows--) {
            if (fputc('\n', out) == EOF)
                goto io_error;
        }
        mbstate_t state = {0};
        for (size_t x = 0; x < width; x++) {
            char bytes[MB_LEN_MAX];
            size_t length = wcrtomb(bytes, *cell(canvas, x, y), &state);
            if (length == (size_t)-1 || fwrite(bytes, 1, length, out) != length)
                goto io_error;
        }
        if (fputc('\n', out) == EOF)
            goto io_error;
    }
    return SUCCESS;

io_error:
    errno_set(err, ERR_IO, "failed to write CFG diagram");
    return FAILURE;
}

/**
 * Check that the blocks partition the retained instructions in block order.
 * @param graph Borrowed CFG from the analysis builder.
 * @return True for a nonempty graph with contiguous slices.
 */
static bool valid_slices(const analysis_cfg_t *graph) {
    if (graph == NULL || graph->blocks == NULL || graph->instructions == NULL ||
        graph->block_count == 0 || graph->block_count > ANALYSIS_CFG_MAX_BLOCKS ||
        graph->instruction_count > ANALYSIS_CFG_MAX_INSTRUCTIONS)
        return false;
    size_t next = 0;
    for (size_t i = 0; i < graph->block_count; i++) {
        const analysis_cfg_block_t *block = &graph->blocks[i];
        if (block->first_instruction != next || block->instruction_count == 0 ||
            block->instruction_count > graph->instruction_count - next)
            return false;
        next += block->instruction_count;
    }
    return next == graph->instruction_count;
}

/**
 * Draw the retained basic blocks from an analysis CFG.
 *
 * @param out Borrowed byte-oriented destination, neither flushed nor closed.
 * @param ldr Borrowed image for import labels, or NULL.
 * @param graph Borrowed graph with an entry block and contiguous word slices.
 * @param columns Maximum width in terminal cells.
 * @param err Optional diagnostic for bounds, cancellation, allocation or I/O.
 * @return SUCCESS, or FAILURE. Failure during emission may leave partial output.
 */
int cli_fprint_cfg_graph(FILE *out, loader_t *ldr, const analysis_cfg_t *graph,
                         size_t columns, err_t *err) {
    if (out == NULL || !valid_slices(graph)) {
        err_set(err, ERR_BAD_INPUT, "CFG diagram requires a valid graph and output stream");
        return FAILURE;
    }
    if (columns < CLI_CFG_GRAPH_MIN_COLUMNS) {
        err_set(err, ERR_BAD_INPUT, "CFG diagram requires at least %d columns. Use a wider terminal",
                CLI_CFG_GRAPH_MIN_COLUMNS);
        return FAILURE;
    }
    if (graph_interrupted(err) || cli_cfg_graph_check_locale(err) != SUCCESS)
        return FAILURE;

    graph_box_t *boxes = calloc(graph->block_count, sizeof(*boxes));
    graph_layer_entry_t *order = malloc(graph->block_count * sizeof(*order));
    graph_canvas_t canvas = {0};
    int result = FAILURE;
    if (boxes == NULL || order == NULL)
        goto allocation_error;
    if (assign_layers(graph, boxes, order, err) != SUCCESS)
        goto cleanup;
    // Reserve both side margins and the box frame before measuring text.
    for (size_t i = 0; i < graph->block_count; i++) {
        if (capture_box(ldr, graph, i, &boxes[i], err) != SUCCESS)
            goto cleanup;
        measure_box(&boxes[i], columns - 2 * (SIDE_MARGIN + BOX_PADDING));
    }
    if (place_boxes(boxes, order, graph->block_count, columns, &canvas, err) != SUCCESS)
        goto cleanup;
    if (canvas.height > MAX_CELLS / canvas.width) {
        err_set(err, ERR_BAD_INPUT, "CFG diagram exceeds %d cells. Use a smaller instruction limit",
                MAX_CELLS);
        goto cleanup;
    }
    size_t count = canvas.height * canvas.width;
    canvas.cells = malloc(count * sizeof(*canvas.cells));
    if (canvas.cells == NULL)
        goto allocation_error;
    wmemset(canvas.cells, L' ', count);
    // Paint every box before probing edges so the router sees all borders.
    for (size_t i = 0; i < graph->block_count; i++) {
        if (graph_interrupted(err))
            goto cleanup;
        draw_box(&canvas, &boxes[i]);
    }
    if (draw_routes(&canvas, graph, boxes, err) != SUCCESS)
        goto cleanup;
    result = print_canvas(out, &canvas, err);
    goto cleanup;

allocation_error:
    errno_set(err, ERR_HEAP, "failed to allocate CFG diagram");
cleanup:
    if (boxes != NULL) {
        for (size_t i = 0; i < graph->block_count; i++)
            free(boxes[i].text);
    }
    free(boxes);
    free(order);
    free(canvas.cells);
    return result;
}

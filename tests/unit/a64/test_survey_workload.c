/* Test the example source directly; it has no separately maintained public API. */
#include <assert.h>
#include <limits.h>
#include <string.h>

#define SURVEY_NO_MAIN
#include "../../../examples/instruction_survey/workload.c"

/**
 * Check sorting/search and heap order against a concrete ascending sequence.
 */
static void test_arrays(void) {
    int32_t values[] = {7, -4, INT32_MAX, 0, -4, INT32_MIN};
    const int32_t expected[] = {INT32_MIN, -4, -4, 0, 7, INT32_MAX};
    int32_t heap[6];
    uint32_t words[] = {UINT32_MAX, 1, 4};

    for (size_t index = 0; index < 6; index++)
        survey_heap_push(heap, index, values[index]);
    for (size_t index = 0; index < 6; index++)
        assert(survey_heap_pop(heap, 6 - index) == expected[index]);
    survey_sort(values, 6);
    assert(memcmp(values, expected, sizeof(values)) == 0);
    assert(survey_search(values, 6, INT32_MIN) == 0);
    assert(survey_search(values, 6, INT32_MAX) == 5);
    assert(survey_search(values, 6, 123) == 6);
    assert(survey_search(NULL, 0, 0) == 0);
    survey_sort(NULL, 0);
    assert(survey_array_sum(words, 3) == 4);
    assert(survey_array_sum(NULL, 0) == 0);
}

/**
 * Check list ownership and tree searches, including empty and duplicate inputs.
 */
static void test_nodes(void) {
    survey_node_t tail = {-3, NULL};
    survey_node_t head = {7, &tail};
    survey_tree_t nodes[4] = {{.key = 4}, {.key = 1}, {.key = 8}, {.key = 4}};
    survey_tree_t *root = NULL;

    assert(survey_list_sum(&head) == 4);
    assert(survey_list_sum(NULL) == 0);
    assert(!survey_tree_contains(NULL, 4));
    for (size_t index = 0; index < 4; index++)
        survey_tree_insert(&root, &nodes[index]);
    assert(root == &nodes[0]);
    assert(root->left == &nodes[1]);
    assert(root->right == &nodes[2]);
    assert(root->right->left == &nodes[3]);
    assert(survey_tree_contains(root, 4));
    assert(survey_tree_contains(root, 1));
    assert(survey_tree_contains(root, 8));
    assert(!survey_tree_contains(root, 9));
}

/**
 * Check hash collisions, full-table behavior, updates, and preserved outputs.
 */
static void test_hash(void) {
    survey_hash_t table = {0};
    uint32_t value = 999;

    assert(!survey_hash_get(&table, 0, &value));
    assert(value == 999);
    for (uint32_t key = 0; key < SURVEY_CAPACITY; key++)
        assert(survey_hash_put(&table, key, key + 100));
    assert(!survey_hash_put(&table, SURVEY_CAPACITY, 0));
    assert(survey_hash_put(&table, 3, 42));
    for (uint32_t key = 0; key < SURVEY_CAPACITY; key++) {
        assert(survey_hash_get(&table, key, &value));
        assert(value == (key == 3 ? 42 : key + 100));
    }
    value = 999;
    assert(!survey_hash_get(&table, UINT32_MAX, &value));
    assert(value == 999);
}

/**
 * Check FIFO order across full/empty conditions and index wraparound.
 */
static void test_ring(void) {
    survey_ring_t ring = {0};
    uint16_t value = 999;

    assert(!survey_ring_pop(&ring, &value));
    assert(value == 999);
    for (uint16_t index = 0; index < SURVEY_CAPACITY; index++)
        assert(survey_ring_push(&ring, index));
    assert(!survey_ring_push(&ring, 99));
    for (uint16_t index = 0; index < 13; index++) {
        assert(survey_ring_pop(&ring, &value));
        assert(value == index);
    }
    for (uint16_t index = 0; index < 13; index++)
        assert(survey_ring_push(&ring, index + SURVEY_CAPACITY));
    for (uint16_t index = 13; index < SURVEY_CAPACITY + 13; index++) {
        assert(survey_ring_pop(&ring, &value));
        assert(value == index);
    }
    assert(ring.count == 0);
    assert(!survey_ring_pop(&ring, &value));
}

/**
 * Check shortest paths against hand-worked distances and disconnected vertices.
 */
static void test_paths(void) {
    uint16_t edges[36] = {
        0, 7, 9, 0, 0, 14,
        7, 0, 10, 15, 0, 0,
        9, 10, 0, 11, 0, 2,
        0, 15, 11, 0, 6, 0,
        0, 0, 0, 6, 0, 9,
        14, 0, 2, 0, 9, 0
    };
    uint32_t distances[6];
    const uint32_t expected[] = {0, 7, 9, 20, 20, 11};
    survey_dijkstra(edges, distances);
    assert(memcmp(distances, expected, sizeof(expected)) == 0);
    memset(edges, 0, sizeof(edges));
    survey_dijkstra(edges, distances);
    assert(distances[0] == 0);
    for (size_t index = 1; index < 6; index++)
        assert(distances[index] == UINT32_MAX);
}

/**
 * Verify algorithm results and boundaries independently of compiler inventories.
 *
 * @return Zero after all assertions pass.
 */
int main(void) {
    uint32_t state = 1;
    const uint8_t text[] = "123456789";
    const double left[] = {1, 2, 3};
    const double right[] = {4, 5, 6};

    test_arrays();
    test_nodes();
    test_hash();
    test_ring();
    test_paths();
    assert(survey_random(&state) == 270369);
    assert(survey_crc(text, 9) == UINT32_C(0xcbf43926));
    assert(survey_crc(NULL, 0) == 0);
    assert(survey_divide(-17, 5) == -5);
    assert(survey_divide(INT32_MIN, 0) == INT32_MIN);
    assert(survey_unsigned_divide(17, 5) == 5);
    assert(survey_unsigned_divide(UINT64_MAX, 0) == UINT64_MAX);
    assert(survey_dot(left, right, 3) == 32.0);
    assert(survey_dot(NULL, NULL, 0) == 0.0);
    puts("instruction survey workload tests passed");
    return 0;
}

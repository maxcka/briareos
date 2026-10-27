/*
 * Compiler-generated instruction survey for the decoder release scope.
 *
 * These deliberately small, bounded implementations exercise ordinary C data
 * structures without allocating memory. Public survey functions remain visible
 * at every optimization level, while their bodies can be optimized normally.
 * Runtime input and the printed checksum keep the work observable. This is a
 * coverage workload, not a performance benchmark or a complete application mix.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define SURVEY_FUNCTION __attribute__((noinline))
#define SURVEY_COUNT 32
#define SURVEY_CAPACITY 37

typedef struct survey_node {
    int32_t value;
    struct survey_node *next;
} survey_node_t;

typedef struct survey_tree {
    int32_t key;
    struct survey_tree *left;
    struct survey_tree *right;
} survey_tree_t;

typedef struct {
    uint32_t keys[SURVEY_CAPACITY];
    uint32_t values[SURVEY_CAPACITY];
    uint8_t occupied[SURVEY_CAPACITY];
} survey_hash_t;

typedef struct {
    uint16_t values[SURVEY_CAPACITY];
    size_t head;
    size_t tail;
    size_t count;
} survey_ring_t;

/**
 * Advance a deterministic unsigned random-number state.
 *
 * @param state Caller-owned state, updated with arithmetic modulo 2^32.
 * @return The next pseudorandom value; this is not a cryptographic generator.
 */
SURVEY_FUNCTION uint32_t survey_random(uint32_t *state) {
    uint32_t value = *state;
    value ^= value << 13;
    value ^= value >> 17;
    value ^= value << 5;
    *state = value;
    return value;
}

/**
 * Sort a caller-owned signed array in ascending order using insertion sort.
 *
 * @param values Array modified in place; valid for count elements.
 * @param count Number of elements, possibly zero.
 */
SURVEY_FUNCTION void survey_sort(int32_t *values, size_t count) {
    for (size_t index = 1; index < count; index++) {
        int32_t value = values[index];
        size_t position = index;
        while (position > 0 && values[position - 1] > value) {
            values[position] = values[position - 1];
            position--;
        }
        values[position] = value;
    }
}

/**
 * Find a key in a sorted signed array using binary search.
 *
 * @param values Read-only ascending array with count elements.
 * @param count Number of elements.
 * @param key Value to locate.
 * @return A matching index, or count if absent.
 */
SURVEY_FUNCTION size_t survey_search(const int32_t *values, size_t count, int32_t key) {
    size_t low = 0;
    size_t high = count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (values[middle] == key)
            return middle;
        if (values[middle] < key)
            low = middle + 1;
        else
            high = middle;
    }
    return count;
}

/**
 * Sum a finite singly linked list.
 *
 * @param node Head of a caller-owned acyclic list, or NULL.
 * @return Signed 64-bit sum; workload lengths and values cannot overflow it.
 */
SURVEY_FUNCTION int64_t survey_list_sum(const survey_node_t *node) {
    int64_t sum = 0;
    while (node != NULL) {
        sum += node->value;
        node = node->next;
    }
    return sum;
}

/**
 * Insert an unlinked caller-owned node into a binary search tree.
 *
 * @param root Address of the tree root, updated when the tree is empty.
 * @param node Node to insert; initialized here with NULL children.
 */
SURVEY_FUNCTION void survey_tree_insert(survey_tree_t **root, survey_tree_t *node) {
    node->left = NULL;
    node->right = NULL;
    while (*root != NULL) {
        if (node->key < (*root)->key)
            root = &(*root)->left;
        else
            root = &(*root)->right;
    }
    *root = node;
}

/**
 * Search an acyclic binary search tree.
 *
 * @param root Read-only root pointer, possibly NULL.
 * @param key Key to find.
 * @return Whether a matching node exists.
 */
SURVEY_FUNCTION bool survey_tree_contains(const survey_tree_t *root, int32_t key) {
    while (root != NULL) {
        if (root->key == key)
            return true;
        root = key < root->key ? root->left : root->right;
    }
    return false;
}

/**
 * Insert or update an entry using bounded linear probing.
 *
 * @param table Caller-owned, initially zeroed hash table.
 * @param key Unsigned lookup key.
 * @param value Payload to store.
 * @return true on insertion/update, or false if all slots are occupied.
 */
SURVEY_FUNCTION bool survey_hash_put(survey_hash_t *table, uint32_t key, uint32_t value) {
    size_t slot = (key * UINT32_C(2654435761)) % SURVEY_CAPACITY;
    for (size_t attempt = 0; attempt < SURVEY_CAPACITY; attempt++) {
        if (!table->occupied[slot] || table->keys[slot] == key) {
            table->occupied[slot] = 1;
            table->keys[slot] = key;
            table->values[slot] = value;
            return true;
        }
        slot = (slot + 1) % SURVEY_CAPACITY;
    }
    return false;
}

/**
 * Retrieve a hash-table entry using the insertion probe sequence.
 *
 * @param table Read-only table initialized with survey_hash_put().
 * @param key Key to find.
 * @param value Caller-owned output, unchanged if the key is absent.
 * @return true if found, or false if absent.
 */
SURVEY_FUNCTION bool survey_hash_get(const survey_hash_t *table, uint32_t key, uint32_t *value) {
    size_t slot = (key * UINT32_C(2654435761)) % SURVEY_CAPACITY;
    for (size_t attempt = 0; attempt < SURVEY_CAPACITY; attempt++) {
        if (!table->occupied[slot])
            return false;
        if (table->keys[slot] == key) {
            *value = table->values[slot];
            return true;
        }
        slot = (slot + 1) % SURVEY_CAPACITY;
    }
    return false;
}

/**
 * Append a 16-bit value to a bounded FIFO ring.
 *
 * @param ring Caller-owned ring, initially zeroed.
 * @param value Value to enqueue.
 * @return false without modification when full, otherwise true.
 */
SURVEY_FUNCTION bool survey_ring_push(survey_ring_t *ring, uint16_t value) {
    if (ring->count == SURVEY_CAPACITY)
        return false;
    ring->values[ring->head] = value;
    ring->head = (ring->head + 1) % SURVEY_CAPACITY;
    ring->count++;
    return true;
}

/**
 * Remove the oldest 16-bit value from a bounded FIFO ring.
 *
 * @param ring Caller-owned ring to update.
 * @param value Caller-owned output, unchanged when empty.
 * @return false when empty, otherwise true.
 */
SURVEY_FUNCTION bool survey_ring_pop(survey_ring_t *ring, uint16_t *value) {
    if (ring->count == 0)
        return false;
    *value = ring->values[ring->tail];
    ring->tail = (ring->tail + 1) % SURVEY_CAPACITY;
    ring->count--;
    return true;
}

/**
 * Append to a binary min-heap and restore its ordering upward.
 *
 * @param heap Caller-owned array with room for count + 1 signed values.
 * @param count Number of existing heap elements.
 * @param value New value to append.
 */
SURVEY_FUNCTION void survey_heap_push(int32_t *heap, size_t count, int32_t value) {
    size_t position = count;
    while (position > 0) {
        size_t parent = (position - 1) / 2;
        if (heap[parent] <= value)
            break;
        heap[position] = heap[parent];
        position = parent;
    }
    heap[position] = value;
}

/**
 * Remove the minimum heap value and restore ordering downward.
 *
 * @param heap Caller-owned nonempty binary min-heap.
 * @param count Number of elements before removal; must be positive.
 * @return Removed minimum; the remaining count - 1 entries form a heap.
 */
SURVEY_FUNCTION int32_t survey_heap_pop(int32_t *heap, size_t count) {
    int32_t result = heap[0];
    int32_t last = heap[count - 1];
    size_t position = 0;
    count--;
    while (position * 2 + 1 < count) {
        size_t child = position * 2 + 1;
        if (child + 1 < count && heap[child + 1] < heap[child])
            child++;
        if (last <= heap[child])
            break;
        heap[position] = heap[child];
        position = child;
    }
    heap[position] = last;
    return result;
}

/**
 * Compute a table-free CRC-32 over bytes, exercising narrow loads and masks.
 *
 * @param bytes Read-only byte sequence.
 * @param count Length in bytes.
 * @return CRC-32/ISO-HDLC with reflected polynomial 0xedb88320.
 */
SURVEY_FUNCTION uint32_t survey_crc(const uint8_t *bytes, size_t count) {
    uint32_t crc = UINT32_MAX;
    for (size_t index = 0; index < count; index++) {
        crc ^= bytes[index];
        for (unsigned int bit = 0; bit < 8; bit++) {
            uint32_t mask = 0U - (crc & 1U);
            crc = (crc >> 1) ^ (UINT32_C(0xedb88320) & mask);
        }
    }
    return ~crc;
}

/**
 * Compute shortest paths in a small dense graph with nonnegative edge costs.
 *
 * @param edges Row-major 6x6 matrix; zero means no edge.
 * @param distances Caller-owned six-element output for distances from node 0.
 */
SURVEY_FUNCTION void survey_dijkstra(const uint16_t *edges, uint32_t *distances) {
    bool visited[6] = {false};
    for (size_t node = 0; node < 6; node++)
        distances[node] = UINT32_MAX;
    distances[0] = 0;
    for (size_t pass = 0; pass < 6; pass++) {
        size_t best = 6;
        for (size_t node = 0; node < 6; node++) {
            if (!visited[node] && (best == 6 || distances[node] < distances[best]))
                best = node;
        }
        if (best == 6 || distances[best] == UINT32_MAX)
            break;
        visited[best] = true;
        for (size_t node = 0; node < 6; node++) {
            uint32_t cost = edges[best * 6 + node];
            uint32_t candidate = distances[best] + cost;
            if (cost != 0 && candidate < distances[node])
                distances[node] = candidate;
        }
    }
}

/**
 * Combine variable signed division and remainder without exceptional inputs.
 *
 * @param numerator Signed dividend, promoted before arithmetic.
 * @param denominator Positive divisor in the workload; zero maps to one.
 * @return Quotient plus remainder, testing division and multiply/subtract code.
 */
SURVEY_FUNCTION int64_t survey_divide(int32_t numerator, uint16_t denominator) {
    int64_t divisor = denominator == 0 ? 1 : denominator;
    return (int64_t)numerator / divisor + (int64_t)numerator % divisor;
}

/**
 * Combine variable unsigned division and remainder with a nonzero divisor.
 *
 * @param numerator Unsigned dividend.
 * @param denominator Divisor; zero maps to one.
 * @return Quotient plus remainder modulo 2^64.
 */
SURVEY_FUNCTION uint64_t survey_unsigned_divide(uint64_t numerator, uint32_t denominator) {
    uint64_t divisor = denominator == 0 ? 1 : denominator;
    return numerator / divisor + numerator % divisor;
}

/**
 * Sum a dense array with independent iterations suitable for auto-vectorization.
 *
 * @param values Read-only array of count unsigned words.
 * @param count Number of elements.
 * @return Sum modulo 2^32.
 */
SURVEY_FUNCTION uint32_t survey_array_sum(const uint32_t *values, size_t count) {
    uint32_t sum = 0;
    for (size_t index = 0; index < count; index++)
        sum += values[index];
    return sum;
}

#ifndef SURVEY_INTEGER_ONLY
/**
 * Compute a double-precision dot product to expose explicit floating-point use.
 *
 * @param left Read-only array of count doubles.
 * @param right Read-only array of count doubles.
 * @param count Number of elements.
 * @return Sum of corresponding products; no fast-math flags are used.
 */
SURVEY_FUNCTION double survey_dot(const double *left, const double *right, size_t count) {
    double sum = 0.0;
    for (size_t index = 0; index < count; index++)
        sum += left[index] * right[index];
    return sum;
}
#endif

/**
 * Exercise every data structure and algorithm using runtime-dependent values.
 *
 * @param seed Initial pseudorandom state, any 32-bit value.
 * @return Observable unsigned checksum; this is not a correctness oracle.
 */
SURVEY_FUNCTION uint64_t survey_run(uint32_t seed) {
    int32_t values[SURVEY_COUNT];
    uint32_t words[SURVEY_COUNT];
    survey_node_t nodes[SURVEY_COUNT];
    survey_tree_t tree_nodes[SURVEY_COUNT];
    survey_tree_t *root = NULL;
    survey_hash_t table = {0};
    survey_ring_t ring = {0};
    int32_t heap[SURVEY_COUNT];
    uint16_t edges[36] = {0};
    uint32_t distances[6];
    uint64_t checksum = 0;

    for (size_t index = 0; index < SURVEY_COUNT; index++) {
        words[index] = survey_random(&seed);
        values[index] = (int32_t)(words[index] & 0x7fffU) - 0x4000;
        nodes[index].value = values[index];
        nodes[index].next = index + 1 < SURVEY_COUNT ? &nodes[index + 1] : NULL;
        tree_nodes[index].key = values[index];
        survey_tree_insert(&root, &tree_nodes[index]);
        survey_hash_put(&table, (uint32_t)index, words[index]);
        survey_ring_push(&ring, (uint16_t)words[index]);
        survey_heap_push(heap, index, values[index]);
    }

    checksum += (uint64_t)survey_list_sum(nodes);
    survey_sort(values, SURVEY_COUNT);
    checksum += survey_search(values, SURVEY_COUNT, nodes[7].value);
    checksum += survey_tree_contains(root, nodes[11].value);
    for (size_t index = 0; index < SURVEY_COUNT; index++) {
        uint32_t payload = 0;
        uint16_t value = 0;
        survey_hash_get(&table, (uint32_t)index, &payload);
        survey_ring_pop(&ring, &value);
        checksum += payload + (uint64_t)value;
        checksum += (uint64_t)survey_heap_pop(heap, SURVEY_COUNT - index);
        checksum += (uint64_t)survey_divide(values[index], (uint16_t)(value | 1U));
        checksum += survey_unsigned_divide(payload, (uint32_t)value | 1U);
    }

    for (size_t row = 0; row < 6; row++) {
        for (size_t column = 0; column < 6; column++)
            edges[row * 6 + column] = (uint16_t)(survey_random(&seed) % 19U);
    }
    survey_dijkstra(edges, distances);
    for (size_t index = 0; index < 6; index++)
        checksum += distances[index];
    checksum += survey_crc((const uint8_t *)words, sizeof(words));
    checksum += survey_array_sum(words, SURVEY_COUNT);

#ifndef SURVEY_INTEGER_ONLY
    double left[8];
    double right[8];
    for (size_t index = 0; index < 8; index++) {
        left[index] = (double)values[index];
        right[index] = (double)(index + 1);
    }
    /* The bounded integer-valued dot product is exact in double precision. */
    checksum += (uint64_t)(int64_t)survey_dot(left, right, 8);
#endif
    return checksum;
}

#ifndef SURVEY_NO_MAIN
/**
 * Run the workload with an optional numeric seed and print its checksum.
 *
 * @param argc Number of process arguments.
 * @param argv Arguments; argv[1], when present, is parsed as an unsigned seed.
 * @return Zero after emitting the checksum, or one on output failure.
 */
int main(int argc, char **argv) {
    uint32_t seed = argc > 1 ? (uint32_t)strtoul(argv[1], NULL, 0) : 1;
    return printf("%llu\n", (unsigned long long)survey_run(seed)) < 0 ? 1 : 0;
}
#endif

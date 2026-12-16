/* Incremental BPE training shared by the byte and regex tokenizers. */
#include "internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Each byte starts in a fixed slot, in corpus order. A merge reuses the
 * left slot. The first list links live tokens within a chunk. The second
 * links all positions starting the same pair, across the entire corpus. */
typedef struct Symbol {
    int id;
    struct Symbol *prev, *next;
    struct Symbol *prev_match, *next_match;
} Symbol;

typedef struct Pair {
    TokenPair key;
    Symbol *first, *last;
    size_t count;
    size_t heap_index;
    struct Pair *next;
} Pair;

/* One record per active pair, indexed by both key and priority. */
typedef struct {
    Pair **buckets;
    Pair **heap;
    size_t size, capacity;
} PairIndex;

static bool precedes(const Pair *a, const Pair *b) {
    /* Both positions belong to the same array, even across chunks. */
    return a->count > b->count || (a->count == b->count && a->first < b->first);
}

static void swap_pairs(Pair **heap, size_t i, size_t j) {
    Pair *tmp = heap[i];
    heap[i] = heap[j];
    heap[j] = tmp;
    heap[i]->heap_index = i;
    heap[j]->heap_index = j;
}

/* Restore the max-heap after a count change, insertion or removal. */
static void repair_heap(PairIndex *index, size_t i) {
    Pair **heap = index->heap;
    while (i > 0 && precedes(heap[i], heap[(i - 1) / 2])) {
        swap_pairs(heap, i, (i - 1) / 2);
        i = (i - 1) / 2;
    }
    while (2 * i + 1 < index->size) {
        size_t child = 2 * i + 1;
        if (child + 1 < index->size && precedes(heap[child + 1], heap[child])) {
            child++;
        }
        if (!precedes(heap[child], heap[i])) break;
        swap_pairs(heap, i, child);
        i = child;
    }
}

static size_t bucket_for(TokenPair key, size_t capacity) {
    return (((size_t)key.first * 73856093) ^ ((size_t)key.second * 19349663)) % capacity;
}

static bool grow_index(PairIndex *index) {
    if (index->capacity > SIZE_MAX / sizeof(Pair *) / 2) return false;
    size_t capacity = index->capacity ? 2 * index->capacity : 256;
    Pair **heap = realloc(index->heap, capacity * sizeof(*heap));
    if (!heap) return false;
    index->heap = heap;
    Pair **buckets = calloc(capacity, sizeof(*buckets));
    if (!buckets) return false;

    for (size_t i = 0; i < index->size; i++) {
        Pair *pair = heap[i];
        size_t bucket = bucket_for(pair->key, capacity);
        pair->next = buckets[bucket];
        buckets[bucket] = pair;
    }
    free(index->buckets);
    index->buckets = buckets;
    index->capacity = capacity;
    return true;
}

static Pair **find_pair(PairIndex *index, TokenPair key) {
    Pair **link = &index->buckets[bucket_for(key, index->capacity)];
    while (*link && ((*link)->key.first != key.first || (*link)->key.second != key.second)) {
        link = &(*link)->next;
    }
    return link;
}

/* New pairs always contain the freshly minted ID, and merges run from
 * left to right. Appending therefore preserves order in every match list. */
static bool add_edge(PairIndex *index, Symbol *s) {
    if (!s || !s->next) return true;
    if (index->size == index->capacity && !grow_index(index)) return false;
    TokenPair key = {s->id, s->next->id};
    Pair **link = find_pair(index, key);
    Pair *pair = *link;
    if (!pair) {
        pair = calloc(1, sizeof(*pair));
        if (!pair) return false;
        pair->key = key;
        pair->heap_index = index->size;
        index->heap[index->size++] = pair;
        *link = pair;
    }

    s->prev_match = pair->last;
    s->next_match = NULL;
    if (pair->last) pair->last->next_match = s;
    else pair->first = s;
    pair->last = s;
    pair->count++;
    repair_heap(index, pair->heap_index);
    return true;
}

static void remove_edge(PairIndex *index, Symbol *s) {
    if (!s || !s->next) return;
    TokenPair key = {s->id, s->next->id};
    Pair **link = find_pair(index, key);
    Pair *pair = *link;
    if (s->prev_match) s->prev_match->next_match = s->next_match;
    else pair->first = s->next_match;
    if (s->next_match) s->next_match->prev_match = s->prev_match;
    else pair->last = s->prev_match;

    size_t i = pair->heap_index;
    if (--pair->count == 0) {
        *link = pair->next;
        free(pair);
        index->size--;
        if (i == index->size) return;
        index->heap[i] = index->heap[index->size];
        index->heap[i]->heap_index = i;
    }
    repair_heap(index, i);
}

static bool merge_occurrences(PairIndex *index, Symbol *left, int id) {
    while (left) {
        Symbol *right = left->next;
        Symbol *next_match = left->next_match;
        /* In "aaa", both "aa" occurrences count but only the first merges. */
        if (next_match == right) next_match = right->next_match;

        /* ... P A B Q ... becomes ... P X Q ... */
        remove_edge(index, left->prev);
        remove_edge(index, left);
        remove_edge(index, right);
        left->id = id;
        left->next = right->next;
        if (left->next) left->next->prev = left;
        if (!add_edge(index, left->prev) || !add_edge(index, left)) return false;
        left = next_match;
    }
    return true;
}

bool tokenizer_train_chunks(Tokenizer *tok, const char *const *chunks, size_t num_chunks,
                            size_t vocab_size, bool verbose) {
    if (!tok || !tok->merges || tok->num_merges || (!chunks && num_chunks) ||
        vocab_size < 256 || vocab_size - 256 > tok->merges_capacity) return false;
    size_t target = vocab_size - 256;
    if (!target) return true;

    size_t total = 0;
    for (size_t i = 0; i < num_chunks; i++) {
        if (!chunks[i]) return false;
        size_t len = strlen(chunks[i]);
        if (len > SIZE_MAX / sizeof(Symbol) - total) return false;
        if (len > 1) total += len;
    }
    if (!total) return true;

    Symbol *symbols = calloc(total, sizeof(*symbols));
    if (!symbols) return false;
    PairIndex index = {0};
    bool ok = false;
    size_t pos = 0;
    for (size_t i = 0; i < num_chunks; i++) {
        size_t len = strlen(chunks[i]);
        if (len < 2) continue;
        Symbol *prev = NULL;
        for (size_t j = 0; j < len; j++) {
            Symbol *s = &symbols[pos++];
            s->id = (unsigned char)chunks[i][j];
            s->prev = prev;
            if (prev) {
                prev->next = s;
                if (!add_edge(&index, prev)) goto cleanup;
            }
            prev = s;
        }
    }

    while (tok->num_merges < target && index.size) {
        Pair *best = index.heap[0];
        TokenPair key = best->key;
        size_t count = best->count;
        int id = 256 + (int)tok->num_merges;
        if (!merge_occurrences(&index, best->first, id)) goto cleanup;
        tok->merges[tok->num_merges++] = (MergeEntry){key, id};
        if (verbose) {
            printf("merge %zu/%zu: (%d, %d) -> %d had %zu occurrences\n",
                   tok->num_merges, target, key.first, key.second, id, count);
        }
    }
    ok = true;

cleanup:
    for (size_t i = 0; i < index.size; i++) free(index.heap[i]);
    free(index.heap);
    free(index.buckets);
    free(symbols);
    return ok;
}

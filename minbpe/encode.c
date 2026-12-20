/* Apply learned BPE merges to a single chunk. */
#include "internal.h"
#include <limits.h>
#include <stdlib.h>
#include <string.h>

static int merge_rank(const Tokenizer *tok, int left, int right) {
    size_t slot = pair_slot(tok->merges, tok->merge_index, tok->index_capacity,
                            (TokenPair){left, right});
    return tok->merge_index[slot];
}

/* Short chunks and frequent pairs are cheaper to merge in a linear pass.
 * For long, varied chunks maintain just one candidate per live left endpoint.
 * Position order never changes: the merged token takes the left slot. */
#define NONE UINT32_MAX
typedef struct {
    uint32_t prev, next, slot;
} Link;

typedef struct {
    Link *links;
    uint64_t *heap;
    size_t count;
} Queue;

/* Lower rank wins. For equal ranks, take the leftmost occurrence, including
 * overlapping pairs. New neighbors containing the merged ID can only have
 * higher ranks because every merge refers to earlier IDs. */
static uint64_t priority(int rank, uint32_t pos) {
    return ((uint64_t)rank << 32) | pos;
}

static void place(Queue *q, size_t slot, uint64_t key) {
    q->heap[slot] = key;
    q->links[(uint32_t)key].slot = (uint32_t)slot;
}

static void sift_down(Queue *q, size_t slot, uint64_t key) {
    while (slot < q->count / 2) {
        size_t child = 2 * slot + 1;
        if (child + 1 < q->count && q->heap[child + 1] < q->heap[child]) child++;
        if (key <= q->heap[child]) break;
        place(q, slot, q->heap[child]);
        slot = child;
    }
    place(q, slot, key);
}

/* Restore the heap after changing one priority. Update the reverse lookup
 * on every move so neighboring candidates can be replaced without a search. */
static void repair(Queue *q, size_t slot, uint64_t key) {
    while (slot && key < q->heap[(slot - 1) / 2]) {
        size_t parent = (slot - 1) / 2;
        place(q, slot, q->heap[parent]);
        slot = parent;
    }
    sift_down(q, slot, key);
}

static void update(Queue *q, uint32_t pos, int rank) {
    size_t slot = q->links[pos].slot;
    if (rank) {
        if (slot == NONE) slot = q->count++;
        repair(q, slot, priority(rank, pos));
    } else if (slot != NONE) {
        q->links[pos].slot = NONE;
        q->count--;
        if (slot < q->count) repair(q, slot, q->heap[q->count]);
    }
}

/* Returns zero only if the scratch space is unavailable. No IDs have been
 * changed in that case, so the allocation-free scan can finish the chunk. */
static size_t encode_long(const Tokenizer *tok, int *ids, size_t n) {
    if (n > UINT32_MAX || n > SIZE_MAX / sizeof(Link) || n > SIZE_MAX / sizeof(uint64_t))
        return 0;
    Queue q = {malloc(n * sizeof(Link)), malloc(n * sizeof(uint64_t)), 0};
    Link *links = q.links;
    if (!links || !q.heap) {
        free(links);
        free(q.heap);
        return 0;
    }
    for (uint32_t i = 0; i < n; i++) {
        links[i] = (Link){i ? i - 1 : NONE, i + 1 < n ? i + 1 : NONE, NONE};
        if (i + 1 < n) {
            int rank = merge_rank(tok, ids[i], ids[i + 1]);
            if (rank) {
                place(&q, q.count, priority(rank, i));
                q.count++;
            }
        }
    }
    for (size_t i = q.count / 2; i > 0; i--)
        sift_down(&q, i - 1, q.heap[i - 1]);

    while (q.count) {
        uint32_t left = (uint32_t)q.heap[0];
        uint32_t right = links[left].next;
        uint32_t prev = links[left].prev, next = links[right].next;
        int id = (int)(q.heap[0] >> 32);

        /* ... P A B Q ... becomes ... P X Q ... */
        update(&q, right, 0);
        ids[left] = id;
        links[left].next = next;
        if (next != NONE) links[next].prev = left;
        update(&q, left, next == NONE ? 0 : merge_rank(tok, id, ids[next]));
        if (prev != NONE) update(&q, prev, merge_rank(tok, ids[prev], id));
    }
    size_t written = 0;
    for (uint32_t i = 0; i != NONE; i = links[i].next) ids[written++] = ids[i];
    free(links);
    free(q.heap);
    return written;
}

size_t encode_chunk(const Tokenizer *tok, const uint8_t *bytes, size_t n,
                    const int *shuffle, int *ids) {
    for (size_t i = 0; i < n; i++) ids[i] = shuffle ? shuffle[bytes[i]] : bytes[i];
    bool try_heap = true;
    while (n >= 2 && tok->num_merges) {
        int best = INT_MAX;
        size_t matches = 0;
        for (size_t i = 1; i < n; i++) {
            int rank = merge_rank(tok, ids[i - 1], ids[i]);
            if (rank && rank < best) {
                best = rank;
                matches = 1;
            } else if (rank == best) {
                matches++;
            }
        }
        if (best == INT_MAX) break;

        /* Keep batching dense runs (such as spaces) in place. A sparse
         * winner would otherwise force many scans of almost the same data. */
        if (try_heap && n >= 128 && matches < n / 16) {
            size_t written = encode_long(tok, ids, n);
            if (written) return written;
            try_heap = false;
        }
        TokenPair pair = tok->merges[best - 256].pair;
        size_t written = 0;
        for (size_t i = 0; i < n; i++) {
            if (i + 1 < n && ids[i] == pair.first && ids[i + 1] == pair.second) {
                ids[written++] = best;
                i++;
            } else {
                ids[written++] = ids[i];
            }
        }
        n = written;
    }
    return n;
}

/* Each row starts a fresh BPE sequence. One byte can produce at most one
 * ID, so all rows fit in a single allocation without intermediate copies. */
static MinbpeStatus encode_records(EncodeSpec spec, const MinbpeText *inputs,
                                   MinbpeBatch *batch, size_t *failed_index) {
    if (!spec.base || (batch->count && !inputs)) return MINBPE_INVALID_ARGUMENT;
    if (spec.mode == ENCODE_INVALID) return MINBPE_INVALID_SPECIAL_MODE;
    if (batch->count > SIZE_MAX / sizeof(*inputs) || batch->count >= SIZE_MAX / sizeof(size_t))
        return MINBPE_OVERFLOW;
    if (spec.shuffle && !spec.base->num_merges) return MINBPE_MODEL_NOT_LOADED;

    size_t total = 0;
    for (size_t i = 0; i < batch->count; i++) {
        if (!inputs[i].data && inputs[i].len) {
            if (failed_index) *failed_index = i;
            return MINBPE_INVALID_ARGUMENT;
        }
        if (inputs[i].len > SIZE_MAX / sizeof(int) - total) {
            if (failed_index) *failed_index = i;
            return MINBPE_OVERFLOW;
        }
        total += inputs[i].len;
    }
    /* Scalar calls supply two offsets on the stack. */
    if (!batch->offsets) {
        batch->offsets = malloc((batch->count + 1) * sizeof(size_t));
        if (!batch->offsets) return MINBPE_OUT_OF_MEMORY;
    }
    batch->ids = malloc((total ? total : 1) * sizeof(int));
    if (!batch->ids) return MINBPE_OUT_OF_MEMORY;
    batch->offsets[0] = 0;
    if (spec.mode != ENCODE_BYTES) return regex_encode_into(spec, inputs, batch, failed_index);

    for (size_t i = 0; i < batch->count; i++) {
        size_t start = batch->offsets[i];
        size_t n = encode_chunk(spec.base, (const uint8_t *)inputs[i].data, inputs[i].len,
                                NULL, batch->ids + start);
        batch->offsets[i + 1] = start + n;
    }
    return MINBPE_OK;
}

int *minbpe_encode_string(EncodeSpec spec, const char *text, size_t *out_len) {
    if (!out_len) return NULL;
    *out_len = 0;
    if (!spec.base || !text) return NULL;
    int *ids;
    minbpe_encode_text(spec, text, strlen(text), &ids, out_len);
    return ids;
}

MinbpeStatus minbpe_encode_text(EncodeSpec spec, const char *text, size_t len,
                                int **out_ids, size_t *out_len) {
    if (out_ids) *out_ids = NULL;
    if (out_len) *out_len = 0;
    if (!out_ids || !out_len) return MINBPE_INVALID_ARGUMENT;

    const MinbpeText input = {text, len};
    size_t offsets[2];
    MinbpeBatch batch = {.offsets = offsets, .count = 1};
    MinbpeStatus status = encode_records(spec, &input, &batch, NULL);
    if (status != MINBPE_OK) {
        free(batch.ids);
        return status;
    }
    *out_ids = batch.ids;
    *out_len = offsets[1];
    return MINBPE_OK;
}

MinbpeStatus minbpe_encode_batch(EncodeSpec spec, const MinbpeText *inputs, size_t count,
                                 MinbpeBatch *out, size_t *failed_index) {
    if (failed_index) *failed_index = SIZE_MAX;
    if (!out) return MINBPE_INVALID_ARGUMENT;
    *out = (MinbpeBatch){0};

    MinbpeBatch batch = {.count = count};
    MinbpeStatus status = encode_records(spec, inputs, &batch, failed_index);
    if (status != MINBPE_OK) {
        minbpe_batch_free(&batch);
        return status;
    }
    *out = batch;
    return MINBPE_OK;
}

void minbpe_batch_free(MinbpeBatch *batch) {
    if (!batch) return;
    free(batch->ids);
    free(batch->offsets);
    *batch = (MinbpeBatch){0};
}

/*
 * base.c
 * Implementation of the base Tokenizer and helper functions.
 */

#include "internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>

char* read_file(const char *filename) {
    FILE *f = fopen(filename, "rb");
    if (!f) {
        fprintf(stderr, "Error: Could not open file %s\n", filename);
        return NULL;
    }

    /* Get file size */
    if (fseek(f, 0, SEEK_END) != 0) {
        fprintf(stderr, "Error: Could not seek in file %s\n", filename);
        fclose(f);
        return NULL;
    }
    long size = ftell(f);
    if (size < 0) {
        fprintf(stderr, "Error: Could not tell size of file %s\n", filename);
        fclose(f);
        return NULL;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fprintf(stderr, "Error: Could not rewind file %s\n", filename);
        fclose(f);
        return NULL;
    }

    /* Read file */
    char *content = (char*)malloc((size_t)size + 1);
    if (!content) {
        fprintf(stderr, "Error: Could not allocate memory to read file %s\n", filename);
        fclose(f);
        return NULL;
    }

    size_t read = fread(content, 1, (size_t)size, f);
    if (read != (size_t)size) {
        fprintf(stderr, "Error: Could not read entire file %s\n", filename);
        free(content);
        fclose(f);
        return NULL;
    }

    content[size] = '\0';

    fclose(f);
    return content;
}

/* Hash function for token pairs */
static size_t hash_pair(TokenPair pair, size_t capacity) {
    size_t hash = ((size_t)pair.first * 73856093) ^ ((size_t)pair.second * 19349663);
    return hash % capacity;
}

/* Create a statistics map */
StatsMap* stats_map_create(size_t capacity) {
    if (!capacity) return NULL;
    StatsMap *map = (StatsMap*)malloc(sizeof(StatsMap));
    if (!map) return NULL;

    map->buckets = (StatsEntry**)calloc(capacity, sizeof(StatsEntry*));
    if (!map->buckets) {
        free(map);
        return NULL;
    }

    map->size = 0;
    map->capacity = capacity;
    map->next_insertion_order = 0;
    return map;
}

/* Destroy a statistics map */
void stats_map_destroy(StatsMap *map) {
    if (!map) return;

    for (size_t i = 0; i < map->capacity; i++) {
        StatsEntry *entry = map->buckets[i];
        while (entry) {
            StatsEntry *next = entry->next;
            free(entry);
            entry = next;
        }
    }

    free(map->buckets);
    free(map);
}

/* Get count for a pair (returns 0 if not found) */
int stats_map_get(StatsMap *map, TokenPair pair) {
    size_t bucket = hash_pair(pair, map->capacity);
    StatsEntry *entry = map->buckets[bucket];

    while (entry) {
        if (entry->pair.first == pair.first && entry->pair.second == pair.second) {
            return entry->count;
        }
        entry = entry->next;
    }

    return 0;  // Not found
}

// Update statistics map by incrementing count for pair or creating new entry
void stats_map_update(StatsMap *map, TokenPair pair) {
    size_t bucket = hash_pair(pair, map->capacity);
    StatsEntry *entry = map->buckets[bucket];
    
    // First, try to find existing entry
    while (entry) {
        if (entry->pair.first == pair.first && entry->pair.second == pair.second) {
            entry->count++;  // Increment
            return;
        }
        entry = entry->next;
    }
    
    // If not found, create new entry with count = 1
    entry = (StatsEntry*)malloc(sizeof(StatsEntry));
    if (!entry) return;
    entry->pair = pair;
    entry->count = 1;
    entry->insertion_order = map->next_insertion_order++;
    entry->next = map->buckets[bucket];
    map->buckets[bucket] = entry;
    map->size++;
}

/* Get the pair with maximum count */
TokenPair stats_map_max_pair(StatsMap *map) {
    TokenPair max_pair = {-1, -1};
    int max_count = -1;
    int min_insertion_order = INT_MAX;

    for (size_t i = 0; i < map->capacity; i++) {
        StatsEntry *entry = map->buckets[i];
        while (entry) {
            if (entry->count > max_count) {
                max_count = entry->count;
                min_insertion_order = entry->insertion_order;
                max_pair = entry->pair;
            } else if (entry->count == max_count && entry->insertion_order < min_insertion_order) {
                min_insertion_order = entry->insertion_order;
                max_pair = entry->pair;
            }
            entry = entry->next;
        }
    }

    return max_pair;
}

/* Get statistics of consecutive pairs */
StatsMap* get_stats(const int *ids, size_t ids_len, StatsMap *counts) {
    if (counts == NULL) {
        counts = stats_map_create(4096);
    }

    if (!counts) return NULL;
    for (size_t i = 0; i + 1 < ids_len; i++) {
        TokenPair pair = {ids[i], ids[i + 1]};
        stats_map_update(counts, pair);
    }

    return counts;
}

/* Merge all occurrences of a pair with new token */
int* merge_tokens(const int *ids, size_t ids_len, TokenPair pair, int idx, size_t *out_len) {
    if (ids_len > SIZE_MAX / sizeof(int)) return NULL;
    int *newids = malloc((ids_len ? ids_len : 1) * sizeof(int));
    if (!newids) return NULL;
    size_t j = 0;
    size_t i = 0;

    while (i < ids_len) {
        if (i < ids_len - 1 && ids[i] == pair.first && ids[i + 1] == pair.second) {
            newids[j++] = idx;
            i += 2;
        } else {
            newids[j++] = ids[i];
            i++;
        }
    }

    *out_len = j;
    return newids;
}

/* Rendering is byte-length aware, including byte token 0. */
void render_token(const uint8_t *token, size_t len, char *out, size_t size) {
    if (!size) return;
    size_t used = 0;
    for (size_t i = 0; i < len; i++) {
        unsigned ch = token[i];
        if (ch < 32 || ch == 127) {
            if (size - used <= 6) break;
            snprintf(out + used, 7, "\\u%04x", ch);
            used += 6;
        } else {
            if (size - used <= 1) break;
            out[used++] = (char)ch;
        }
    }
    out[used] = '\0';
}

void replace_control_characters(const char *s, char *out, size_t size) {
    render_token((const uint8_t *)s, strlen(s), out, size);
}

VocabEntry *vocab_find_by_idx(Tokenizer *tok, int idx) {
    if (idx < 0) return NULL;
    size_t regular = 256 + tok->num_merges;
    if ((size_t)idx < regular && (size_t)idx < tok->vocab_size) return &tok->vocab[idx];
    for (size_t i = regular; i < tok->vocab_size; i++) {
        if (tok->vocab[i].idx == idx) return &tok->vocab[i];
    }
    return NULL;
}

void tokenizer_clear(Tokenizer *tok) {
    free(tok->vocab);
    free(tok->vocab_bytes);
    free(tok->merge_index);
    free(tok->merges);
    free(tok->special_tokens);
    *tok = (Tokenizer){0};
}

bool tokenizer_init(Tokenizer *tok) {
    *tok = (Tokenizer){0};
    tok->merges_capacity = MAX_MERGES;
    tok->merges = calloc(MAX_MERGES, sizeof(*tok->merges));
    tok->special_tokens = calloc(MAX_SPECIAL_TOKENS, sizeof(*tok->special_tokens));
    if (!tok->merges || !tok->special_tokens || !tokenizer_build_vocab(tok)) {
        tokenizer_clear(tok);
        return false;
    }
    return true;
}

Tokenizer *tokenizer_create(void) {
    Tokenizer *tok = malloc(sizeof(*tok));
    if (tok && !tokenizer_init(tok)) {
        free(tok);
        return NULL;
    }
    return tok;
}

void tokenizer_destroy(Tokenizer *tok) {
    if (tok) tokenizer_clear(tok);
    free(tok);
}

void tokenizer_swap(Tokenizer *a, Tokenizer *b) {
    Tokenizer tmp = *a;
    *a = *b;
    *b = tmp;
}

/* Linear probing at <= 50% load. IDs 256 and above index the merge array. */
static size_t pair_slot(const MergeEntry *merges, const int *index, size_t capacity,
                        TokenPair pair) {
    size_t slot = hash_pair(pair, capacity);
    while (index[slot]) {
        TokenPair other = merges[index[slot] - 256].pair;
        if (other.first == pair.first && other.second == pair.second) break;
        slot = (slot + 1) % capacity;
    }
    return slot;
}

static bool specials_valid(const Tokenizer *tok) {
    for (size_t i = 0; i < tok->num_special_tokens; i++) {
        const SpecialToken *s = &tok->special_tokens[i];
        if (s->idx < (int)(256 + tok->num_merges) || !s->token[0] ||
            strpbrk(s->token, "\r\n")) return false;
        for (size_t j = 0; j < i; j++) {
            const SpecialToken *prev = &tok->special_tokens[j];
            if (s->idx == prev->idx || !strcmp(s->token, prev->token)) return false;
        }
    }
    return true;
}

/* Build both derived tables off to the side so a failed rebuild is reversible. */
bool tokenizer_build_vocab(Tokenizer *tok) {
    if (!tok || tok->num_merges > tok->merges_capacity ||
        tok->num_special_tokens > MAX_SPECIAL_TOKENS || !specials_valid(tok)) return false;
    size_t regular = 256 + tok->num_merges;
    size_t size = regular + tok->num_special_tokens;
    size_t capacity = 1;
    while (capacity < 2 * tok->num_merges) capacity *= 2;
    int *index = calloc(capacity, sizeof(*index));
    VocabEntry *vocab = calloc(size, sizeof(*vocab));
    if (!index || !vocab) goto fail;

    /* Validate every reference and bound the total before allocating bytes. */
    size_t total = 0;
    for (size_t i = 0; i < size; i++) {
        VocabEntry *entry = &vocab[i];
        entry->idx = (int)i;
        if (i < 256) {
            entry->length = 1;
        } else if (i < regular) {
            MergeEntry merge = tok->merges[i - 256];
            TokenPair pair = merge.pair;
            if (merge.idx != (int)i || (size_t)pair.first >= i || (size_t)pair.second >= i)
                goto fail;
            size_t slot = pair_slot(tok->merges, index, capacity, pair);
            if (index[slot]) goto fail;
            index[slot] = merge.idx;
            size_t left = vocab[pair.first].length, right = vocab[pair.second].length;
            if (left > SIZE_MAX - right) goto fail;
            entry->length = left + right;
        } else {
            const SpecialToken *s = &tok->special_tokens[i - regular];
            entry->idx = s->idx;
            entry->length = strlen(s->token);
        }
        if (entry->length > MAX_VOCAB_BYTES - total) goto fail;
        total += entry->length;
    }

    uint8_t *bytes = malloc(total);
    if (!bytes) goto fail;
    size_t pos = 0;
    for (size_t i = 0; i < size; i++) {
        uint8_t *dest = vocab[i].bytes = bytes + pos;
        if (i < 256) {
            *dest = (uint8_t)i;
        } else if (i < regular) {
            TokenPair pair = tok->merges[i - 256].pair;
            const VocabEntry *left = &vocab[pair.first], *right = &vocab[pair.second];
            memcpy(dest, left->bytes, left->length);
            memcpy(dest + left->length, right->bytes, right->length);
        } else {
            memcpy(dest, tok->special_tokens[i - regular].token, vocab[i].length);
        }
        pos += vocab[i].length;
    }

    free(tok->vocab);
    free(tok->vocab_bytes);
    free(tok->merge_index);
    tok->vocab = vocab;
    tok->vocab_bytes = bytes;
    tok->vocab_size = tok->vocab_capacity = size;
    tok->merge_index = index;
    tok->index_capacity = capacity;
    return true;
fail:
    free(vocab);
    free(index);
    return false;
}

bool tokenizer_fit(Tokenizer *tok, const char *const *chunks, size_t num_chunks,
                   size_t vocab_size, bool verbose) {
    if (!tok || vocab_size < 256 || vocab_size > 256 + MAX_MERGES) return false;
    Tokenizer *next = tokenizer_create();
    if (!next) return false;
    memcpy(next->pattern, tok->pattern, sizeof(next->pattern));
    next->num_special_tokens = tok->num_special_tokens;
    memcpy(next->special_tokens, tok->special_tokens,
           tok->num_special_tokens * sizeof(*tok->special_tokens));
    bool ok = tokenizer_train_chunks(next, chunks, num_chunks, vocab_size, verbose)
              && tokenizer_build_vocab(next);
    if (ok) tokenizer_swap(tok, next);
    tokenizer_destroy(next);
    return ok;
}

int *allocate_ids(size_t len) {
    if (len > SIZE_MAX / sizeof(int)) return NULL;
    return malloc((len ? len : 1) * sizeof(int));
}

/* Each step applies the lowest-ranked available merge left to right in place. */
size_t encode_chunk(const Tokenizer *tok, const uint8_t *bytes, size_t n,
                    const int *shuffle, int *ids) {
    for (size_t i = 0; i < n; i++) ids[i] = shuffle ? shuffle[bytes[i]] : bytes[i];
    while (n >= 2 && tok->num_merges) {
        int best = INT_MAX;
        for (size_t i = 1; i < n; i++) {
            TokenPair pair = {ids[i - 1], ids[i]};
            size_t slot = pair_slot(tok->merges, tok->merge_index, tok->index_capacity, pair);
            int rank = tok->merge_index[slot];
            if (rank && rank < best) best = rank;
        }
        if (best == INT_MAX) break;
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

char *decode_ids(Tokenizer *tok, const int *ids, size_t n, const int *inverse) {
    if (!tok || (n && !ids)) return NULL;
    size_t len = 0;
    for (size_t i = 0; i < n; i++) {
        const VocabEntry *entry = vocab_find_by_idx(tok, ids[i]);
        if (!entry || entry->length >= SIZE_MAX - len) return NULL;
        len += entry->length;
    }
    char *out = malloc(len + 1);
    if (!out) return NULL;
    size_t pos = 0;
    for (size_t i = 0; i < n; i++) {
        const VocabEntry *entry = vocab_find_by_idx(tok, ids[i]);
        /* Specials are already literal text, never shuffled byte IDs. */
        if (inverse && (size_t)ids[i] < 256 + tok->num_merges) {
            for (size_t j = 0; j < entry->length; j++)
                out[pos++] = (char)inverse[entry->bytes[j]];
        } else {
            memcpy(out + pos, entry->bytes, entry->length);
            pos += entry->length;
        }
    }
    out[pos] = '\0';
    return out;
}

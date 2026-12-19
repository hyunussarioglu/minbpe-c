#ifndef MINBPE_INTERNAL_H
#define MINBPE_INTERNAL_H

#include "base.h"
#include "regex.h"

/* Helpers shared by training, loading and the concrete tokenizers. */
bool regex_prepare_pattern(Tokenizer *tok);
void regex_free_pattern(struct MinbpePattern *pattern);
bool tokenizer_save_new(Tokenizer *tok, const char *file_prefix);
bool cl100k_specials_present(Tokenizer *base);
bool cl100k_load_shuffle(Tokenizer *base, const char *path, int shuffle[256], int inverse[256]);
void tokenizer_swap(Tokenizer *a, Tokenizer *b);
bool tokenizer_train_chunks(Tokenizer *tok, const char *text, const size_t *ends,
                            size_t num_chunks, size_t vocab_size, bool verbose);

/* Initialize and release an embedded base without freeing its owner. */
bool tokenizer_init(Tokenizer *tok);
void tokenizer_clear(Tokenizer *tok);
bool tokenizer_fit(Tokenizer *tok, const char *text, const size_t *ends,
                   size_t num_chunks, size_t vocab_size, bool verbose);

static inline size_t pair_hash(TokenPair pair) {
    return ((size_t)pair.first * 73856093) ^ ((size_t)pair.second * 19349663);
}

/* The merge index is a power of two and at most half full. */
static inline size_t pair_slot(const MergeEntry *merges, const int *index, size_t capacity,
                               TokenPair pair) {
    size_t mask = capacity - 1;
    size_t slot = pair_hash(pair) & mask;
    while (index[slot]) {
        TokenPair other = merges[index[slot] - 256].pair;
        if (other.first == pair.first && other.second == pair.second) break;
        slot = (slot + 1) & mask;
    }
    return slot;
}

/* A chunk of n bytes needs at most n output IDs. Shuffle tables are optional. */
size_t encode_chunk(const Tokenizer *tok, const uint8_t *bytes, size_t n,
                    const int *shuffle, int *ids);
int *allocate_ids(size_t len);
char *decode_ids(Tokenizer *tok, const int *ids, size_t n, const int *inverse,
                 size_t *out_len);
int *regex_encode(RegexTokenizer *tok, const char *text, const char *allowed_special,
                  const int *shuffle, size_t *out_len);

#endif

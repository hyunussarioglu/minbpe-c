#ifndef MINBPE_INTERNAL_H
#define MINBPE_INTERNAL_H

#include "base.h"
#include "regex.h"

/* Helpers shared by training, loading and the concrete tokenizers. */
void tokenizer_swap(Tokenizer *a, Tokenizer *b);
bool tokenizer_train_chunks(Tokenizer *tok, const char *const *chunks, size_t num_chunks,
                            size_t vocab_size, bool verbose);

/* Initialize and release an embedded base without freeing its owner. */
bool tokenizer_init(Tokenizer *tok);
void tokenizer_clear(Tokenizer *tok);
bool tokenizer_fit(Tokenizer *tok, const char *const *chunks, size_t num_chunks,
                   size_t vocab_size, bool verbose);

/* A chunk of n bytes needs at most n output IDs. Shuffle tables are optional. */
size_t encode_chunk(const Tokenizer *tok, const uint8_t *bytes, size_t n,
                    const int *shuffle, int *ids);
int *allocate_ids(size_t len);
char *decode_ids(Tokenizer *tok, const int *ids, size_t n, const int *inverse);
int *regex_encode(RegexTokenizer *tok, const char *text, const char *allowed_special,
                  const int *shuffle, size_t *out_len);

#endif

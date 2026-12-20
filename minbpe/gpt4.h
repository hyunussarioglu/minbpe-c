/*
 * Pretrained cl100k_base and o200k_base tokenizers. Both use regex splitting,
 * byte permutations and the same BPE engine. The GPT4Tokenizer name is kept
 * for compatibility. Training and saving are unsupported.
 */

#ifndef MINBPE_GPT4_H
#define MINBPE_GPT4_H

#include "regex.h"

typedef struct {
    /* Embed RegexTokenizer as the first field so we can reuse its helpers. */
    RegexTokenizer regex;

    /* GPT-4 byte permutation tables: real byte -> shuffled id, and inverse. */
    int byte_shuffle[256];
    int inverse_byte_shuffle[256];
} GPT4Tokenizer;

/* Creation / destruction */
GPT4Tokenizer* gpt4_tokenizer_create(void);
void gpt4_tokenizer_destroy(GPT4Tokenizer *tok);

/* Load a .model and its 256-entry .byteshuffle table. Use the gpt4 pair
 * for cl100k_base or the o200k_base pair for o200k_base. The model contents
 * select the encoding. On failure any previously loaded model stays active. */
bool gpt4_tokenizer_load(GPT4Tokenizer *tok,
                         const char *model_file,
                         const char *shuffle_file);

/* Pretrained-only: these just print an error. */
void gpt4_tokenizer_train(GPT4Tokenizer *tok,
                          const char *text,
                          size_t vocab_size,
                          bool verbose);
void gpt4_tokenizer_save(GPT4Tokenizer *tok, const char *file_prefix);

/* After a successful load, ordinary and special IDs can be decoded together.
 * Caller owns the returned buffers. NULL indicates failure. */
int* gpt4_tokenizer_encode(GPT4Tokenizer *tok,
                           const char *text,
                           const char *allowed_special,
                           size_t *out_len);

char* gpt4_tokenizer_decode(GPT4Tokenizer *tok,
                            const int *ids,
                            size_t ids_len);

/* See base.h for result ownership and errors. Encode valid UTF-8 using
 * allowed_special "none" (also NULL), "none_raise" or "all". */
MinbpeStatus gpt4_tokenizer_encode_n(const GPT4Tokenizer *tok, const char *text, size_t len,
    const char *allowed_special, int **out_ids, size_t *out_len);
MinbpeStatus gpt4_tokenizer_decode_n(const GPT4Tokenizer *tok, const int *ids, size_t count,
    char **out_text, size_t *out_len);
MinbpeStatus gpt4_tokenizer_encode_batch(const GPT4Tokenizer *tok, const MinbpeText *inputs,
    size_t count, const char *allowed_special, MinbpeBatch *out, size_t *failed_index);

#endif /* MINBPE_GPT4_H */


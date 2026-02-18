/*
 * gpt4.h
 * Pretrained GPT-4 / cl100k_base tokenizer wrapper.
 *
 * This mirrors the Python GPT4Tokenizer: it is a thin wrapper around the
 * RegexTokenizer that:
 *  - uses the GPT-4 regex split pattern,
 *  - loads pretrained merges and special tokens from a .model file, and
 *  - applies the historical byte_shuffle / inverse_byte_shuffle mapping.
 *
 * The GPT4Tokenizer is PRETRAINED-ONLY: it cannot be trained or saved.
 * You must generate and ship a compatible .model file and a 256-entry
 * byte shuffle table (see README for details).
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

/* Load pretrained GPT-4 data:
 *  - model_file: merges + specials in tokenizer_save() format
 *  - shuffle_file: 256 integers (one per line) giving byte_shuffle[b]
 */
bool gpt4_tokenizer_load(GPT4Tokenizer *tok,
                         const char *model_file,
                         const char *shuffle_file);

/* Pretrained-only: these just print an error. */
void gpt4_tokenizer_train(GPT4Tokenizer *tok,
                          const char *text,
                          size_t vocab_size,
                          bool verbose);
void gpt4_tokenizer_save(GPT4Tokenizer *tok, const char *file_prefix);

/* Encoding / decoding, matching Python GPT4Tokenizer semantics.
 *
 * Note: decode() is only defined for sequences WITHOUT special tokens,
 * just like the Python implementation. For sequences that may contain
 * special tokens, use RegexTokenizer's decode instead.
 */
int* gpt4_tokenizer_encode(GPT4Tokenizer *tok,
                           const char *text,
                           const char *allowed_special,
                           size_t *out_len);

char* gpt4_tokenizer_decode(GPT4Tokenizer *tok,
                            const int *ids,
                            size_t ids_len);

#endif /* MINBPE_GPT4_H */


/*
 * regex.h
 * Regex-based Byte Pair Encoding tokenizer.
 * Handles regex splitting pattern and special tokens.
 *
 * Uses PCRE2 library for full regex support.
 */

#ifndef MINBPE_REGEX_H
#define MINBPE_REGEX_H

#include "base.h"

/* RegexTokenizer structure */
typedef struct {
    Tokenizer base;
} RegexTokenizer;

/* Function prototypes */
RegexTokenizer* regex_tokenizer_create(const char *pattern);
void regex_tokenizer_destroy(RegexTokenizer *tok);
bool regex_tokenizer_train(RegexTokenizer *tok, const char *text, size_t vocab_size, bool verbose);
bool regex_tokenizer_register_special_tokens(RegexTokenizer *tok, const char **tokens, const int *indices, size_t num_tokens);
int* regex_tokenizer_encode(RegexTokenizer *tok, const char *text, const char *allowed_special, size_t *out_len);
int* regex_tokenizer_encode_ordinary(RegexTokenizer *tok, const char *text, size_t *out_len);
char* regex_tokenizer_decode(RegexTokenizer *tok, const int *ids, size_t ids_len);

/* See base.h for result ownership and errors. Encode valid UTF-8 using
 * allowed_special "none" (also NULL), "none_raise" or "all". */
MinbpeStatus regex_tokenizer_encode_n(const RegexTokenizer *tok, const char *text, size_t len,
    const char *allowed_special, int **out_ids, size_t *out_len);
MinbpeStatus regex_tokenizer_decode_n(const RegexTokenizer *tok, const int *ids, size_t count,
    char **out_text, size_t *out_len);
MinbpeStatus regex_tokenizer_encode_batch(const RegexTokenizer *tok, const MinbpeText *inputs,
    size_t count, const char *allowed_special, MinbpeBatch *out, size_t *failed_index);

/* Internal helpers */
bool regex_pattern_valid(const char *pattern);
int* regex_encode_chunk(RegexTokenizer *tok, const uint8_t *text_bytes, size_t len, size_t *out_len);
bool regex_split_text(const char *text, const char *pattern, char ***chunks, size_t *num_chunks);
int* regex_tokenizer_encode_with_specials(RegexTokenizer *tok, const char *text, size_t *out_len);

#endif /* MINBPE_REGEX_H */

/*
 * basic.h
 * Minimal (byte-level) Byte Pair Encoding tokenizer.
 * Does not handle regex splitting or special tokens.
 */

#ifndef MINBPE_BASIC_H
#define MINBPE_BASIC_H

#include "base.h"

/* BasicTokenizer structure */
typedef struct {
    Tokenizer base;
} BasicTokenizer;

/* Function prototypes */
BasicTokenizer* basic_tokenizer_create(void);
void basic_tokenizer_destroy(BasicTokenizer *tok);
bool basic_tokenizer_train(BasicTokenizer *tok, const char *text, size_t vocab_size, bool verbose);
int* basic_tokenizer_encode(BasicTokenizer *tok, const char *text, size_t *out_len);
char* basic_tokenizer_decode(BasicTokenizer *tok, const int *ids, size_t ids_len);

/* See base.h for result ownership and errors. Basic accepts arbitrary bytes. */
MinbpeStatus basic_tokenizer_encode_n(const BasicTokenizer *tok, const char *text, size_t len,
    int **out_ids, size_t *out_len);
MinbpeStatus basic_tokenizer_decode_n(const BasicTokenizer *tok, const int *ids, size_t count,
    char **out_text, size_t *out_len);
MinbpeStatus basic_tokenizer_encode_batch(const BasicTokenizer *tok, const MinbpeText *inputs,
    size_t count, MinbpeBatch *out, size_t *failed_index);

#endif /* MINBPE_BASIC_H */

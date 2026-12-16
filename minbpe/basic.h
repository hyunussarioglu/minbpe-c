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

#endif /* MINBPE_BASIC_H */

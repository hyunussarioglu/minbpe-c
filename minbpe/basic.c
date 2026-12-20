#include "basic.h"
#include "internal.h"
#include <stdlib.h>

BasicTokenizer *basic_tokenizer_create(void) {
    BasicTokenizer *tok = malloc(sizeof(*tok));
    if (tok && !tokenizer_init(&tok->base)) {
        free(tok);
        return NULL;
    }
    return tok;
}

void basic_tokenizer_destroy(BasicTokenizer *tok) {
    if (tok) tokenizer_clear(&tok->base);
    free(tok);
}

bool basic_tokenizer_train(BasicTokenizer *tok, const char *text, size_t vocab_size,
                           bool verbose) {
    return tok && text && tokenizer_fit(&tok->base, text, NULL, 1, vocab_size, verbose);
}

static EncodeSpec basic_spec(const BasicTokenizer *tok) {
    return (EncodeSpec){.base = tok ? &tok->base : NULL};
}

MinbpeStatus basic_tokenizer_encode_n(const BasicTokenizer *tok, const char *text, size_t len,
    int **out_ids, size_t *out_len) {
    return minbpe_encode_text(basic_spec(tok), text, len, out_ids, out_len);
}

MinbpeStatus basic_tokenizer_encode_batch(const BasicTokenizer *tok, const MinbpeText *inputs,
    size_t count, MinbpeBatch *out, size_t *failed_index) {
    return minbpe_encode_batch(basic_spec(tok), inputs, count, out, failed_index);
}

MinbpeStatus basic_tokenizer_decode_n(const BasicTokenizer *tok, const int *ids, size_t count,
    char **out_text, size_t *out_len) {
    return decode_ids(tok ? &tok->base : NULL, ids, count, NULL, out_text, out_len);
}

int *basic_tokenizer_encode(BasicTokenizer *tok, const char *text, size_t *out_len) {
    return minbpe_encode_string(basic_spec(tok), text, out_len);
}

char *basic_tokenizer_decode(BasicTokenizer *tok, const int *ids, size_t n) {
    char *text;
    size_t len;
    basic_tokenizer_decode_n(tok, ids, n, &text, &len);
    return text;
}

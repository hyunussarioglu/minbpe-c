#include "basic.h"
#include "internal.h"
#include <stdlib.h>
#include <string.h>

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

int *basic_tokenizer_encode(BasicTokenizer *tok, const char *text, size_t *out_len) {
    if (!out_len) return NULL;
    *out_len = 0;
    if (!tok || !text) return NULL;
    size_t n = strlen(text);
    int *ids = allocate_ids(n);
    if (ids) *out_len = encode_chunk(&tok->base, (const uint8_t *)text, n, NULL, ids);
    return ids;
}

char *basic_tokenizer_decode(BasicTokenizer *tok, const int *ids, size_t n) {
    return tok ? decode_ids(&tok->base, ids, n, NULL, NULL) : NULL;
}

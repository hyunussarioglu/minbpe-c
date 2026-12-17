#include "gpt4.h"
#include "internal.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

GPT4Tokenizer *gpt4_tokenizer_create(void) {
    GPT4Tokenizer *tok = calloc(1, sizeof(*tok));
    if (tok && !tokenizer_init(&tok->regex.base)) {
        free(tok);
        return NULL;
    }
    return tok;
}

void gpt4_tokenizer_destroy(GPT4Tokenizer *tok) {
    if (tok) tokenizer_clear(&tok->regex.base);
    free(tok);
}

/* Read exactly one permutation of 0..255. Reject partial or duplicate tables. */
static bool read_shuffle(FILE *file, int shuffle[256], int inverse[256]) {
    bool seen[256] = {false};
    int ch = fgetc(file);
    for (int b = 0; b < 256; b++) {
        while (isspace(ch)) ch = fgetc(file);
        if (!isdigit(ch)) return false;
        int value = 0;
        do {
            value = 10 * value + (ch - '0');
            if (value > 255) return false;
            ch = fgetc(file);
        } while (isdigit(ch));
        if (seen[value]) return false;
        seen[value] = true;
        shuffle[b] = value;
        inverse[value] = b;
    }
    while (isspace(ch)) ch = fgetc(file);
    return ch == EOF && !ferror(file);
}

bool cl100k_specials_present(Tokenizer *base) {
    static const SpecialToken expected[] = {
        {"<|endoftext|>", 100257}, {"<|fim_prefix|>", 100258},
        {"<|fim_middle|>", 100259}, {"<|fim_suffix|>", 100260},
        {"<|endofprompt|>", 100276}
    };
    for (size_t i = 0; i < sizeof(expected) / sizeof(expected[0]); i++) {
        const VocabEntry *entry = vocab_find_by_idx(base, expected[i].idx);
        if (!entry || entry->length != strlen(expected[i].token) ||
            memcmp(entry->bytes, expected[i].token, entry->length)) return false;
    }
    return true;
}

/* The v1 format has no merge count. Validate cl100k_base before using
 * the byte permutation, including when the CLI detects it by its specials. */
bool cl100k_load_shuffle(Tokenizer *base, const char *path, int shuffle[256], int inverse[256]) {
    if (base->num_merges != 100000 || !base->pattern[0] || !cl100k_specials_present(base))
        return false;
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    bool ok = read_shuffle(file, shuffle, inverse);
    return fclose(file) == 0 && ok;
}

bool gpt4_tokenizer_load(GPT4Tokenizer *tok, const char *model_file, const char *shuffle_file) {
    if (!tok || !model_file || !shuffle_file) return false;
    Tokenizer next = {0};
    if (!tokenizer_load(&next, model_file)) return false;
    int shuffle[256], inverse[256];
    if (!cl100k_load_shuffle(&next, shuffle_file, shuffle, inverse)) {
        tokenizer_clear(&next);
        return false;
    }
    tokenizer_swap(&tok->regex.base, &next);
    tokenizer_clear(&next);
    memcpy(tok->byte_shuffle, shuffle, sizeof(shuffle));
    memcpy(tok->inverse_byte_shuffle, inverse, sizeof(inverse));
    return true;
}

void gpt4_tokenizer_train(GPT4Tokenizer *tok, const char *text, size_t vocab_size, bool verbose) {
    (void)tok;
    (void)text;
    (void)vocab_size;
    (void)verbose;
    fprintf(stderr, "Error: GPT4Tokenizer is pretrained and cannot be trained.\n");
}

void gpt4_tokenizer_save(GPT4Tokenizer *tok, const char *file_prefix) {
    (void)tok;
    (void)file_prefix;
    fprintf(stderr, "Error: GPT4Tokenizer cannot be saved.\n");
}

int *gpt4_tokenizer_encode(GPT4Tokenizer *tok, const char *text, const char *allowed_special,
                           size_t *out_len) {
    if (!tok || !tok->regex.base.num_merges) {
        if (out_len) *out_len = 0;
        return NULL;
    }
    return regex_encode(&tok->regex, text, allowed_special, tok->byte_shuffle, out_len);
}

char *gpt4_tokenizer_decode(GPT4Tokenizer *tok, const int *ids, size_t n) {
    if (!tok || !tok->regex.base.num_merges) return NULL;
    return decode_ids(&tok->regex.base, ids, n, tok->inverse_byte_shuffle, NULL);
}

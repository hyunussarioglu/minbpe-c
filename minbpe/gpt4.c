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

static bool has_specials(const Tokenizer *base, const SpecialToken *expected, size_t count) {
    if (base->num_special_tokens < count) return false;
    for (size_t i = 0; i < count; i++) {
        size_t j = 0;
        while (j < base->num_special_tokens && base->special_tokens[j].idx != expected[i].idx) j++;
        if (j == base->num_special_tokens ||
            strcmp(base->special_tokens[j].token, expected[i].token)) return false;
    }
    return true;
}

/* The v1 header has no encoding name or merge count. Recognize the reserved
 * IDs even in a truncated model so the CLI never treats it as raw byte BPE. */
ModelKind pretrained_kind(const Tokenizer *base) {
    static const SpecialToken cl100k[] = {
        {"<|endoftext|>", 100257}, {"<|fim_prefix|>", 100258},
        {"<|fim_middle|>", 100259}, {"<|fim_suffix|>", 100260},
        {"<|endofprompt|>", 100276}
    };
    static const SpecialToken o200k[] = {
        {"<|endoftext|>", 199999}, {"<|endofprompt|>", 200018}
    };
    static const SpecialToken r50k[] = {{"<|endoftext|>", 50256}};
    if (has_specials(base, cl100k, sizeof(cl100k) / sizeof(*cl100k)))
        return base->num_merges == 100000 && base->pattern[0] ? MODEL_CL100K : MODEL_INVALID;
    /* A custom model may reuse both o200k special IDs. Check its pattern
     * too. Only o200k_base currently exceeds the training limit. */
    size_t count = sizeof(o200k) / sizeof(*o200k);
    bool specials = has_specials(base, o200k, count);
    bool pattern = !strcmp(base->pattern, O200K_SPLIT_PATTERN);
    if (base->num_merges > MAX_MERGES || (pattern && specials)) {
        if (!pattern || !specials || base->num_special_tokens != count ||
            base->num_merges != 199742) return MODEL_INVALID;
        return MODEL_O200K;
    }
    /* A custom model can have 50,000 merges and the same end-of-text ID.
     * GPT-2 starts by merging " t" after byte shuffling. The raw bytes
     * 0xdc 0x53 cannot occur together in a UTF-8 training corpus. */
    bool first_pair = base->num_merges && base->merges[0].pair.first == 220 &&
                      base->merges[0].pair.second == 83;
    bool r50k_pattern = !strcmp(base->pattern, R50K_SPLIT_PATTERN);
    bool r50k_special = has_specials(base, r50k, 1);
    if (r50k_pattern && r50k_special && base->num_merges == 50000)
        return first_pair && base->num_special_tokens == 1 ? MODEL_R50K : MODEL_INVALID;
    if (first_pair && (r50k_pattern || r50k_special)) return MODEL_INVALID;
    return MODEL_CUSTOM;
}

bool pretrained_read_shuffle(const char *path, int shuffle[256], int inverse[256]) {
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
    ModelKind kind = pretrained_kind(&next);
    if (kind == MODEL_CUSTOM || kind == MODEL_INVALID ||
        !pretrained_read_shuffle(shuffle_file, shuffle, inverse)) {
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

static EncodeSpec gpt4_spec(const GPT4Tokenizer *tok, const char *allowed_special) {
    return (EncodeSpec){
        .base = tok ? &tok->regex.base : NULL,
        .shuffle = tok ? tok->byte_shuffle : NULL,
        .mode = regex_encode_mode(allowed_special)
    };
}

MinbpeStatus gpt4_tokenizer_encode_n(const GPT4Tokenizer *tok, const char *text, size_t len,
    const char *allowed_special, int **out_ids, size_t *out_len) {
    return minbpe_encode_text(gpt4_spec(tok, allowed_special), text, len, out_ids, out_len);
}

MinbpeStatus gpt4_tokenizer_encode_batch(const GPT4Tokenizer *tok, const MinbpeText *inputs,
    size_t count, const char *allowed_special, MinbpeBatch *out, size_t *failed_index) {
    return minbpe_encode_batch(gpt4_spec(tok, allowed_special), inputs, count, out, failed_index);
}

MinbpeStatus gpt4_tokenizer_decode_n(const GPT4Tokenizer *tok, const int *ids, size_t count,
    char **out_text, size_t *out_len) {
    return decode_ids(tok ? &tok->regex.base : NULL, ids, count,
                      tok ? tok->inverse_byte_shuffle : NULL, out_text, out_len);
}

int *gpt4_tokenizer_encode(GPT4Tokenizer *tok, const char *text, const char *allowed_special,
                           size_t *out_len) {
    return minbpe_encode_string(gpt4_spec(tok, allowed_special), text, out_len);
}

char *gpt4_tokenizer_decode(GPT4Tokenizer *tok, const int *ids, size_t n) {
    char *text;
    size_t len;
    gpt4_tokenizer_decode_n(tok, ids, n, &text, &len);
    return text;
}

/*
 * gpt4.c
 * Implementation of the pretrained GPT-4 / cl100k_base tokenizer.
 *
 * This is a light wrapper around RegexTokenizer that:
 *  - fixes the pattern to the GPT-4 split regex,
 *  - loads pretrained merges + special tokens from a .model file,
 *  - applies the GPT-4 byte_shuffle / inverse_byte_shuffle mapping
 *    before / after BPE.
 *
 * It is PRETRAINED-ONLY: there is no train() or save() API.
 *
 * IMPORTANT: You must generate a compatible "gpt4.model" (in the same
 * text format as tokenizer_save()) and a "gpt4.byteshuffle" text file
 * with 256 integer values (one per line) giving byte_shuffle[b].
 * See README for details.
 */

#include "gpt4.h"
#include "base.h"
#include "regex.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>

/* Same GPT-4 split pattern as in regex.c */
static const char* GPT4_SPLIT_PATTERN =
    "'(?i:[sdmt]|ll|ve|re)|[^\\r\\n\\p{L}\\p{N}]?+\\p{L}+|\\p{N}{1,3}| ?[^\\s\\p{L}\\p{N}]++[\\r\\n]*|\\s*[\\r\\n]|\\s+(?!\\S)|\\s+";

GPT4Tokenizer* gpt4_tokenizer_create(void) {
    GPT4Tokenizer *tok = (GPT4Tokenizer*)calloc(1, sizeof(GPT4Tokenizer));
    if (!tok) return NULL;

    /* Initialize embedded RegexTokenizer base. */
    Tokenizer *base = tokenizer_create();
    if (!base) {
        free(tok);
        return NULL;
    }
    memcpy(&tok->regex.base, base, sizeof(Tokenizer));
    free(base);

    /* Fix pattern to GPT-4 pattern. */
    snprintf(tok->regex.base.pattern,
             sizeof(tok->regex.base.pattern),
             "%s",
             GPT4_SPLIT_PATTERN);

    return tok;
}

void gpt4_tokenizer_destroy(GPT4Tokenizer *tok) {
    if (!tok) return;
    /* Reuse RegexTokenizer destruction logic on embedded regex. */
    regex_tokenizer_destroy(&tok->regex);
}

/* Load 256 integers (one per line) into byte_shuffle and build inverse. */
static bool load_byte_shuffle(const char *shuffle_file,
                              int byte_shuffle[256],
                              int inverse_byte_shuffle[256]) {
    FILE *f = fopen(shuffle_file, "r");
    if (!f) {
        fprintf(stderr, "Error: could not open %s\n", shuffle_file);
        return false;
    }

    for (int b = 0; b < 256; b++) {
        int v;
        if (fscanf(f, "%d", &v) != 1) {
            fprintf(stderr, "Error: invalid shuffle file format in %s\n", shuffle_file);
            fclose(f);
            return false;
        }
        byte_shuffle[b] = v;
    }
    fclose(f);

    /* Build inverse table. */
    for (int b = 0; b < 256; b++) {
        int v = byte_shuffle[b];
        if (v < 0 || v >= 256) {
            fprintf(stderr, "Error: shuffle value out of range: %d\n", v);
            return false;
        }
        inverse_byte_shuffle[v] = b;
    }

    return true;
}

bool gpt4_tokenizer_load(GPT4Tokenizer *tok,
                         const char *model_file,
                         const char *shuffle_file) {
    if (!tok) return false;

    /* 1) Load merges + specials into the embedded RegexTokenizer base. */
    tokenizer_load((Tokenizer*)&tok->regex.base, model_file);

    /* 2) Load byte shuffle mapping. */
    if (!load_byte_shuffle(shuffle_file,
                           tok->byte_shuffle,
                           tok->inverse_byte_shuffle)) {
        return false;
    }

    return true;
}

void gpt4_tokenizer_train(GPT4Tokenizer *tok,
                          const char *text,
                          size_t vocab_size,
                          bool verbose) {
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

/* Encode a single chunk, applying GPT-4 byte permutation first. */
static int* gpt4_encode_chunk(GPT4Tokenizer *tok,
                              const uint8_t *text_bytes,
                              size_t len,
                              size_t *out_len) {
    uint8_t *shuffled = (uint8_t*)malloc(len);
    if (!shuffled) return NULL;

    for (size_t i = 0; i < len; i++) {
        shuffled[i] = (uint8_t)tok->byte_shuffle[text_bytes[i]];
    }

    int *ids = regex_encode_chunk(&tok->regex, shuffled, len, out_len);
    free(shuffled);
    return ids;
}

/* Ordinary encode (no special token splitting), with GPT-4 shuffle. */
static int* gpt4_encode_ordinary(GPT4Tokenizer *tok,
                                 const char *text,
                                 size_t *out_len) {
    char **chunks = NULL;
    size_t num_chunks = 0;

    regex_split_text(text, tok->regex.base.pattern, &chunks, &num_chunks);

    int *all_ids = NULL;
    size_t total_len = 0;

    for (size_t i = 0; i < num_chunks; i++) {
        size_t chunk_ids_len = 0;
        int *chunk_ids = gpt4_encode_chunk(tok,
                                           (const uint8_t*)chunks[i],
                                           strlen(chunks[i]),
                                           &chunk_ids_len);
        if (!chunk_ids) {
            free(chunks[i]);
            continue;
        }

        all_ids = (int*)realloc(all_ids, (total_len + chunk_ids_len) * sizeof(int));
        memcpy(all_ids + total_len, chunk_ids, chunk_ids_len * sizeof(int));
        total_len += chunk_ids_len;

        free(chunk_ids);
        free(chunks[i]);
    }

    free(chunks);

    if (total_len == 0 && !all_ids) {
        /* Ensure we return a non-NULL pointer even for empty sequences. */
        all_ids = (int*)calloc(1, sizeof(int));
    }

    *out_len = total_len;
    return all_ids;
}

/* Encode with full special token handling, mirroring regex_tokenizer_encode_with_specials
 * but using gpt4_encode_ordinary() for non-special spans.
 */
static int* gpt4_encode_with_specials(GPT4Tokenizer *tok,
                                      const char *text,
                                      size_t *out_len) {
    size_t text_len = strlen(text);
    size_t capacity = 4096;
    int *result = (int*)malloc(capacity * sizeof(int));
    size_t result_len = 0;

    if (text_len == 0) {
        *out_len = 0;
        return result;
    }

    size_t current_pos = 0;

    while (current_pos < text_len) {
        /* Find the next special token occurrence. */
        size_t earliest_start = text_len;
        size_t earliest_len = 0;
        int earliest_token_idx = -1;

        for (size_t i = 0; i < tok->regex.base.num_special_tokens; i++) {
            const char *token = tok->regex.base.special_tokens[i].token;
            size_t token_len = strlen(token);

            const char *found = strstr(text + current_pos, token);
            if (found != NULL) {
                size_t start = (size_t)(found - text);
                if (start < earliest_start) {
                    earliest_start = start;
                    earliest_len = token_len;
                    earliest_token_idx = tok->regex.base.special_tokens[i].idx;
                }
            }
        }

        if (earliest_token_idx == -1) {
            /* No more specials: encode the remainder as ordinary text. */
            size_t segment_len = text_len - current_pos;
            char *segment = (char*)malloc(segment_len + 1);
            memcpy(segment, text + current_pos, segment_len);
            segment[segment_len] = '\0';

            size_t segment_ids_len = 0;
            int *segment_ids = gpt4_encode_ordinary(tok, segment, &segment_ids_len);

            if (result_len + segment_ids_len > capacity) {
                capacity = (result_len + segment_ids_len) * 2;
                result = (int*)realloc(result, capacity * sizeof(int));
            }
            memcpy(result + result_len, segment_ids, segment_ids_len * sizeof(int));
            result_len += segment_ids_len;

            free(segment_ids);
            free(segment);
            break;
        }

        /* Encode text before the special token. */
        if (earliest_start > current_pos) {
            size_t segment_len = earliest_start - current_pos;
            char *segment = (char*)malloc(segment_len + 1);
            memcpy(segment, text + current_pos, segment_len);
            segment[segment_len] = '\0';

            size_t segment_ids_len = 0;
            int *segment_ids = gpt4_encode_ordinary(tok, segment, &segment_ids_len);

            if (result_len + segment_ids_len > capacity) {
                capacity = (result_len + segment_ids_len) * 2;
                result = (int*)realloc(result, capacity * sizeof(int));
            }
            memcpy(result + result_len, segment_ids, segment_ids_len * sizeof(int));
            result_len += segment_ids_len;

            free(segment_ids);
            free(segment);
        }

        /* Append the special token id. */
        if (result_len + 1 > capacity) {
            capacity = (result_len + 1) * 2;
            result = (int*)realloc(result, capacity * sizeof(int));
        }
        result[result_len++] = earliest_token_idx;

        current_pos = earliest_start + earliest_len;
    }

    *out_len = result_len;
    return result;
}

int* gpt4_tokenizer_encode(GPT4Tokenizer *tok,
                           const char *text,
                           const char *allowed_special,
                           size_t *out_len) {
    if (!allowed_special || strcmp(allowed_special, "none") == 0) {
        return gpt4_encode_ordinary(tok, text, out_len);
    }

    if (strcmp(allowed_special, "none_raise") == 0) {
        /* Check for any special tokens in the text and error if found. */
        for (size_t i = 0; i < tok->regex.base.num_special_tokens; i++) {
            if (strstr(text, tok->regex.base.special_tokens[i].token)) {
                fprintf(stderr, "Error: Special token found in text but not allowed\n");
                *out_len = 0;
                return NULL;
            }
        }
        return gpt4_encode_ordinary(tok, text, out_len);
    }

    if (strcmp(allowed_special, "all") == 0) {
        return gpt4_encode_with_specials(tok, text, out_len);
    }

    fprintf(stderr, "Error: Unknown allowed_special value for GPT4Tokenizer: %s\n",
            allowed_special);
    *out_len = 0;
    return NULL;
}

char* gpt4_tokenizer_decode(GPT4Tokenizer *tok,
                            const int *ids,
                            size_t ids_len) {
    /* Like Python GPT4Tokenizer.decode: we ignore special tokens and just
     * reconstruct bytes from the vocab, then un-permute.
     *
     * This is only well-defined if ids does NOT contain any special token
     * ids, since those are not part of the vocab trained from merges.
     */
    size_t total_len = 0;

    for (size_t i = 0; i < ids_len; i++) {
        VocabEntry *entry = vocab_find_by_idx((Tokenizer*)&tok->regex.base, ids[i]);
        if (entry) {
            total_len += entry->length;
        } else {
            fprintf(stderr, "Warning: Token ID %d not found in GPT-4 vocabulary\n", ids[i]);
        }
    }

    uint8_t *perm_bytes = (uint8_t*)malloc(total_len);
    size_t pos = 0;

    for (size_t i = 0; i < ids_len; i++) {
        VocabEntry *entry = vocab_find_by_idx((Tokenizer*)&tok->regex.base, ids[i]);
        if (!entry) continue;
        memcpy(perm_bytes + pos, entry->bytes, entry->length);
        pos += entry->length;
    }

    uint8_t *real_bytes = (uint8_t*)malloc(total_len);
    for (size_t i = 0; i < total_len; i++) {
        real_bytes[i] = (uint8_t)tok->inverse_byte_shuffle[perm_bytes[i]];
    }
    free(perm_bytes);

    char *out = (char*)malloc(total_len + 1);
    memcpy(out, real_bytes, total_len);
    out[total_len] = '\0';
    free(real_bytes);

    return out;
}


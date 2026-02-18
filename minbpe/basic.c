/*
 * basic.c
 * Implementation of BasicTokenizer
 */

#include "basic.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>

/* Create a BasicTokenizer */
BasicTokenizer* basic_tokenizer_create(void) {
    BasicTokenizer *tok = (BasicTokenizer*)malloc(sizeof(BasicTokenizer));
    if (!tok) return NULL;

    Tokenizer *base = tokenizer_create();
    if (!base) {
        free(tok);
        return NULL;
    }

    memcpy(&tok->base, base, sizeof(Tokenizer));
    free(base);

    return tok;
}

/* Destroy a BasicTokenizer */
void basic_tokenizer_destroy(BasicTokenizer *tok) {
    if (!tok) return;

    /* Free vocab entries */
    for (size_t i = 0; i < tok->base.vocab_size; i++) {
        if (tok->base.vocab[i].bytes) {
            free(tok->base.vocab[i].bytes);
        }
    }

    free(tok->base.vocab);
    free(tok->base.merges);
    free(tok->base.special_tokens);
    free(tok);
}

/* Train the BasicTokenizer */
void basic_tokenizer_train(BasicTokenizer *tok, const char *text, size_t vocab_size, bool verbose) {
    if (vocab_size < 256) {
        fprintf(stderr, "Error: vocab_size must be at least 256\n");
        return;
    }

    size_t num_merges = vocab_size - 256;

    /* Convert text to UTF-8 bytes */
    size_t text_len = strlen(text);
    int *ids = (int*)malloc(text_len * sizeof(int));
    for (size_t i = 0; i < text_len; i++) {
        ids[i] = (unsigned char)text[i];
    }
    size_t ids_len = text_len;

    /* Initialize vocab with byte tokens */
    tok->base.vocab_size = 0;
    for (int i = 0; i < 256; i++) {
        tok->base.vocab[i].idx = i;
        tok->base.vocab[i].bytes = (uint8_t*)malloc(1);
        tok->base.vocab[i].bytes[0] = (uint8_t)i;
        tok->base.vocab[i].length = 1;
        tok->base.vocab_size++;
    }

    /* Perform merges */
    for (size_t i = 0; i < num_merges; i++) {
        /* Get statistics */
        StatsMap *stats = get_stats(ids, ids_len, NULL);

        /* Find pair with highest count */
        TokenPair max_pair = stats_map_max_pair(stats);

        if (max_pair.first == -1) {
            stats_map_destroy(stats);
            break;
        }

        /* Mint new token */
        int idx = 256 + (int)i;

        /* Merge tokens */
        size_t new_len;
        int *new_ids = merge_tokens(ids, ids_len, max_pair, idx, &new_len);
        free(ids);
        ids = new_ids;
        ids_len = new_len;

        /* Save merge */
        tok->base.merges[tok->base.num_merges].pair = max_pair;
        tok->base.merges[tok->base.num_merges].idx = idx;
        tok->base.num_merges++;

        /* Update vocab */
        VocabEntry *entry0 = vocab_find_by_idx(&tok->base, max_pair.first);
        VocabEntry *entry1 = vocab_find_by_idx(&tok->base, max_pair.second);
        if (!entry0 || !entry1) {
            fprintf(stderr, "Error: Could not find vocab entries for token pair (%d, %d)\n",
                    max_pair.first, max_pair.second);
            return;
        }
        size_t len0 = entry0->length;
        size_t len1 = entry1->length;

        tok->base.vocab[tok->base.vocab_size].idx = idx;
        tok->base.vocab[tok->base.vocab_size].length = len0 + len1;
        tok->base.vocab[tok->base.vocab_size].bytes = (uint8_t*)malloc(len0 + len1);
        memcpy(tok->base.vocab[tok->base.vocab_size].bytes, entry0->bytes, len0);
        memcpy(tok->base.vocab[tok->base.vocab_size].bytes + len0, entry1->bytes, len1);
        tok->base.vocab_size++;

        if (verbose) {
            int count = stats_map_get(stats, max_pair);
            printf("merge %zu/%zu: (%d, %d) -> %d had %d occurrences\n",
                   i + 1, num_merges, max_pair.first, max_pair.second, idx, count);
        }

        stats_map_destroy(stats);
    }

    free(ids);
}

/* Encode text to tokens */
int* basic_tokenizer_encode(BasicTokenizer *tok, const char *text, size_t *out_len) {
    /* Convert text to UTF-8 bytes */
    size_t text_len = strlen(text);
    int *ids = (int*)malloc(text_len * sizeof(int));
    for (size_t i = 0; i < text_len; i++) {
        ids[i] = (unsigned char)text[i];
    }
    size_t ids_len = text_len;

    /* Apply merges */
    while (ids_len >= 2) {
        /* Find pair with lowest merge index */
        StatsMap *stats = get_stats(ids, ids_len, NULL);

        TokenPair best_pair = {-1, -1};
        int best_idx = INT_MAX;

        /* Iterate through all pairs in stats */
        for (size_t i = 0; i < stats->capacity; i++) {
            StatsEntry *entry = stats->buckets[i];
            while (entry) {
                /* Check if this pair is in merges */
                for (size_t j = 0; j < tok->base.num_merges; j++) {
                    if (tok->base.merges[j].pair.first == entry->pair.first &&
                        tok->base.merges[j].pair.second == entry->pair.second) {
                        if (tok->base.merges[j].idx < best_idx) {
                            best_idx = tok->base.merges[j].idx;
                            best_pair = entry->pair;
                        }
                        break;
                    }
                }
                entry = entry->next;
            }
        }

        stats_map_destroy(stats);

        if (best_pair.first == -1) {
            break;
        }

        /* Apply the merge */
        size_t new_len;
        int *new_ids = merge_tokens(ids, ids_len, best_pair, best_idx, &new_len);
        free(ids);
        ids = new_ids;
        ids_len = new_len;
    }

    *out_len = ids_len;
    return ids;
}

/* Decode tokens to text */
char* basic_tokenizer_decode(BasicTokenizer *tok, const int *ids, size_t ids_len) {
    /* Calculate total length */
    size_t total_len = 0;
    for (size_t i = 0; i < ids_len; i++) {
        int idx = ids[i];
        VocabEntry *entry = vocab_find_by_idx(&tok->base, idx);
        if (entry) {
            total_len += entry->length;
        } else {
            fprintf(stderr, "Warning: Token ID %d not found in vocabulary\n", idx);
        }
    }

    /* Allocate output buffer */
    char *output = (char*)malloc(total_len + 1);
    size_t out_pos = 0;

    /* Decode each token */
    for (size_t i = 0; i < ids_len; i++) {
        int idx = ids[i];
        VocabEntry *entry = vocab_find_by_idx(&tok->base, idx);
        if (entry) {
            memcpy(output + out_pos, entry->bytes, entry->length);
            out_pos += entry->length;
        } else {
            fprintf(stderr, "Warning: Token ID %d not found in vocabulary\n", idx);
        }
    }

    output[out_pos] = '\0';
    return output;
}

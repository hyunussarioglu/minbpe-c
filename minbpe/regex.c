/*
 * regex.c
 * Implementation of RegexTokenizer
 *
 * Uses PCRE2 library for full regex support in production.
 */

#include "regex.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <limits.h>

/* Define PCRE2 code unit width before including pcre2.h */
#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>

/* Default GPT-4 split pattern */
static const char* GPT4_SPLIT_PATTERN =
    "'(?i:[sdmt]|ll|ve|re)|[^\\r\\n\\p{L}\\p{N}]?+\\p{L}+|\\p{N}{1,3}| ?[^\\s\\p{L}\\p{N}]++[\\r\\n]*|\\s*[\\r\\n]|\\s+(?!\\S)|\\s+";

/* PCRE2-based text splitting */
void regex_split_text(const char *text, const char *pattern, char ***chunks, size_t *num_chunks) {
    int error_code;
    PCRE2_SIZE error_offset;
    pcre2_code *re;
    pcre2_match_data *match_data;
    PCRE2_SIZE *ovector;
    size_t capacity = 4096;

    *chunks = (char**)malloc(capacity * sizeof(char*));
    *num_chunks = 0;

    /* Compile the regex pattern */
    re = pcre2_compile((PCRE2_SPTR)pattern, PCRE2_ZERO_TERMINATED,
                      PCRE2_UTF | PCRE2_UCP, &error_code, &error_offset, NULL);
    if (re == NULL) {
        fprintf(stderr, "PCRE2 compilation failed at offset %d: error %d\n",
                (int)error_offset, error_code);
        return;
    }

    /* Create match data block */
    match_data = pcre2_match_data_create_from_pattern(re, NULL);
    if (match_data == NULL) {
        fprintf(stderr, "Failed to create match data\n");
        pcre2_code_free(re);
        return;
    }

    size_t text_len = strlen(text);
    size_t start_offset = 0;

    /* Find all matches */
    while (start_offset < text_len) {
        int rc = pcre2_match(re, (PCRE2_SPTR)text, text_len, start_offset,
                           PCRE2_NOTEMPTY, match_data, NULL);

        if (rc < 0) {
            /* No more matches or error */
            if (rc != PCRE2_ERROR_NOMATCH) {
                fprintf(stderr, "PCRE2 matching error: %d\n", rc);
            }
            /* If no match found, include the remaining character(s) as a single chunk */
            if (start_offset < text_len) {
                size_t chunk_len = text_len - start_offset;
                (*chunks)[*num_chunks] = (char*)malloc(chunk_len + 1);
                memcpy((*chunks)[*num_chunks], text + start_offset, chunk_len);
                (*chunks)[*num_chunks][chunk_len] = '\0';
                (*num_chunks)++;
            }
            break;
        }

        ovector = pcre2_get_ovector_pointer(match_data);
        size_t match_start = ovector[0];
        size_t match_end = ovector[1];

        /* Extract the matched chunk */
        size_t chunk_len = match_end - match_start;
        (*chunks)[*num_chunks] = (char*)malloc(chunk_len + 1);
        memcpy((*chunks)[*num_chunks], text + match_start, chunk_len);
        (*chunks)[*num_chunks][chunk_len] = '\0';
        (*num_chunks)++;

        if (*num_chunks >= capacity) {
            capacity *= 2;
            *chunks = (char**)realloc(*chunks, capacity * sizeof(char*));
        }

        /* Move to next position */
        start_offset = match_end;

        /* Prevent infinite loops on zero-length matches */
        if (match_start == match_end) {
            start_offset++;
            if (start_offset > text_len) break;
        }
    }

    /* Cleanup */
    pcre2_match_data_free(match_data);
    pcre2_code_free(re);
}

/* Create a RegexTokenizer */
RegexTokenizer* regex_tokenizer_create(const char *pattern) {
    RegexTokenizer *tok = (RegexTokenizer*)malloc(sizeof(RegexTokenizer));
    if (!tok) return NULL;

    Tokenizer *base = tokenizer_create();
    if (!base) {
        free(tok);
        return NULL;
    }

    memcpy(&tok->base, base, sizeof(Tokenizer));
    free(base);

    /* Set pattern */
    if (pattern) {
        snprintf(tok->base.pattern, sizeof(tok->base.pattern), "%s", pattern);
    } else {
        snprintf(tok->base.pattern, sizeof(tok->base.pattern), "%s", GPT4_SPLIT_PATTERN);
    }

    return tok;
}

/* Destroy RegexTokenizer */
void regex_tokenizer_destroy(RegexTokenizer *tok) {
    if (!tok) return;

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

/* Register special tokens */
void regex_tokenizer_register_special_tokens(RegexTokenizer *tok, const char **tokens, 
                                             const int *indices, size_t num_tokens) {
    for (size_t i = 0; i < num_tokens && tok->base.num_special_tokens < MAX_SPECIAL_TOKENS; i++) {
        snprintf(tok->base.special_tokens[tok->base.num_special_tokens].token,
                 sizeof(tok->base.special_tokens[0].token), "%s", tokens[i]);
        tok->base.special_tokens[tok->base.num_special_tokens].idx = indices[i];
        tok->base.num_special_tokens++;
    }

    /* Rebuild vocab to include special tokens */
    tokenizer_build_vocab(&tok->base);
}

/* Train the RegexTokenizer */
void regex_tokenizer_train(RegexTokenizer *tok, const char *text, size_t vocab_size, bool verbose) {
    if (vocab_size < 256) {
        fprintf(stderr, "Error: vocab_size must be at least 256\n");
        return;
    }

    size_t num_merges = vocab_size - 256;

    /* Split text into chunks */
    char **chunks;
    size_t num_chunks;
    regex_split_text(text, tok->base.pattern, &chunks, &num_chunks);

    /* Convert chunks to token IDs */
    int **chunk_ids = (int**)malloc(num_chunks * sizeof(int*));
    size_t *chunk_lens = (size_t*)malloc(num_chunks * sizeof(size_t));

    for (size_t i = 0; i < num_chunks; i++) {
        size_t chunk_len = strlen(chunks[i]);
        chunk_ids[i] = (int*)malloc(chunk_len * sizeof(int));
        for (size_t j = 0; j < chunk_len; j++) {
            chunk_ids[i][j] = (unsigned char)chunks[i][j];
        }
        chunk_lens[i] = chunk_len;
    }

    /* Initialize vocab */
    tok->base.vocab_size = 256;
    for (int i = 0; i < 256; i++) {
        tok->base.vocab[i].idx = i;
        tok->base.vocab[i].bytes = (uint8_t*)malloc(1);
        tok->base.vocab[i].bytes[0] = (uint8_t)i;
        tok->base.vocab[i].length = 1;
    }

    /* Perform merges */
    for (size_t i = 0; i < num_merges; i++) {
        /* Get statistics across all chunks */
        StatsMap *stats = stats_map_create(4096);

        for (size_t j = 0; j < num_chunks; j++) {
            get_stats(chunk_ids[j], chunk_lens[j], stats);
        }

        /* Find pair with highest count */
        TokenPair max_pair = stats_map_max_pair(stats);

        if (max_pair.first == -1) {
            stats_map_destroy(stats);
            break;
        }

        /* Mint new token */
        int idx = 256 + (int)i;

        /* Merge in all chunks */
        for (size_t j = 0; j < num_chunks; j++) {
            size_t new_len;
            int *new_ids = merge_tokens(chunk_ids[j], chunk_lens[j], max_pair, idx, &new_len);
            free(chunk_ids[j]);
            chunk_ids[j] = new_ids;
            chunk_lens[j] = new_len;
        }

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
        memcpy(tok->base.vocab[tok->base.vocab_size].bytes,
               entry0->bytes, len0);
        memcpy(tok->base.vocab[tok->base.vocab_size].bytes + len0,
               entry1->bytes, len1);
        tok->base.vocab_size++;

        if (verbose) {
            int count = stats_map_get(stats, max_pair);
            printf("merge %zu/%zu: (%d, %d) -> %d had %d occurrences\n",
                   i + 1, num_merges, max_pair.first, max_pair.second, idx, count);
        }

        stats_map_destroy(stats);
    }

    /* Cleanup */
    for (size_t j = 0; j < num_chunks; j++) {
        free(chunks[j]);
        free(chunk_ids[j]);
    }
    free(chunks);
    free(chunk_ids);
    free(chunk_lens);
}

/* Encode a single chunk */
int* regex_encode_chunk(RegexTokenizer *tok, const uint8_t *text_bytes, size_t len, size_t *out_len) {
    int *ids = (int*)malloc(len * sizeof(int));
    for (size_t i = 0; i < len; i++) {
        ids[i] = text_bytes[i];
    }
    size_t ids_len = len;

    /* Apply merges */
    while (ids_len >= 2) {
        StatsMap *stats = get_stats(ids, ids_len, NULL);

        TokenPair best_pair = {-1, -1};
        int best_idx = INT_MAX;

        for (size_t i = 0; i < stats->capacity; i++) {
            StatsEntry *entry = stats->buckets[i];
            while (entry) {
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

        if (best_pair.first == -1) break;

        size_t new_len;
        int *new_ids = merge_tokens(ids, ids_len, best_pair, best_idx, &new_len);
        free(ids);
        ids = new_ids;
        ids_len = new_len;
    }

    *out_len = ids_len;
    return ids;
}

/* Encode without special tokens */
int* regex_tokenizer_encode_ordinary(RegexTokenizer *tok, const char *text, size_t *out_len) {
    /* Split text */
    char **chunks;
    size_t num_chunks;
    regex_split_text(text, tok->base.pattern, &chunks, &num_chunks);

    /* Encode each chunk */
    int *all_ids = NULL;
    size_t total_len = 0;

    for (size_t i = 0; i < num_chunks; i++) {
        size_t chunk_len;
        int *chunk_ids = regex_encode_chunk(tok, (uint8_t*)chunks[i], strlen(chunks[i]), &chunk_len);

        all_ids = (int*)realloc(all_ids, (total_len + chunk_len) * sizeof(int));
        memcpy(all_ids + total_len, chunk_ids, chunk_len * sizeof(int));
        total_len += chunk_len;

        free(chunk_ids);
        free(chunks[i]);
    }

    free(chunks);

    /* Handle empty input - ensure we have a valid pointer for empty arrays */
    if (total_len == 0 && all_ids == NULL) {
        all_ids = (int*)calloc(1, sizeof(int));  /* Allocate space for at least one int, but set length to 0 */
    }

    *out_len = total_len;
    return all_ids;
}

/* Encode with special token handling */
int* regex_tokenizer_encode(RegexTokenizer *tok, const char *text,
                           const char *allowed_special, size_t *out_len) {
    /* Handle different allowed_special modes */
    if (allowed_special && strcmp(allowed_special, "none_raise") == 0) {
        /* Check for special tokens in text */
        for (size_t i = 0; i < tok->base.num_special_tokens; i++) {
            if (strstr(text, tok->base.special_tokens[i].token)) {
                fprintf(stderr, "Error: Special token found in text but not allowed\n");
                *out_len = 0;
                return NULL;
            }
        }
        return regex_tokenizer_encode_ordinary(tok, text, out_len);
    }

    if (!allowed_special || strcmp(allowed_special, "none") == 0) {
        /* No special token handling */
        return regex_tokenizer_encode_ordinary(tok, text, out_len);
    }

    if (strcmp(allowed_special, "all") == 0) {
        /* Full special token handling - split on special tokens */
        return regex_tokenizer_encode_with_specials(tok, text, out_len);
    }

    /* Unknown allowed_special value */
    fprintf(stderr, "Error: Unknown allowed_special value: %s\n", allowed_special);
    *out_len = 0;
    return NULL;
}

/* Encode text with full special token splitting */
int* regex_tokenizer_encode_with_specials(RegexTokenizer *tok, const char *text, size_t *out_len) {
    size_t text_len = strlen(text);
    size_t capacity = 4096;
    int *result = (int*)malloc(capacity * sizeof(int));
    size_t result_len = 0;

    /* Handle empty input */
    if (text_len == 0) {
        *out_len = 0;
        return result;
    }

    size_t current_pos = 0;

    while (current_pos < text_len) {
        /* Find the next special token */
        size_t earliest_start = text_len;
        size_t earliest_len = 0;
        int earliest_token_idx = -1;

        for (size_t i = 0; i < tok->base.num_special_tokens; i++) {
            const char *token = tok->base.special_tokens[i].token;
            size_t token_len = strlen(token);

            /* Search for this token starting from current_pos */
            const char *found = strstr(text + current_pos, token);
            if (found != NULL) {
                size_t start = (found - text);
                if (start < earliest_start) {
                    earliest_start = start;
                    earliest_len = token_len;
                    earliest_token_idx = tok->base.special_tokens[i].idx;
                }
            }
        }

        if (earliest_token_idx == -1) {
            /* No more special tokens found, encode the rest */
            size_t segment_len = text_len - current_pos;
            char *segment = (char*)malloc(segment_len + 1);
            memcpy(segment, text + current_pos, segment_len);
            segment[segment_len] = '\0';

            size_t segment_ids_len;
            int *segment_ids = regex_tokenizer_encode_ordinary(tok, segment, &segment_ids_len);

            /* Add to result */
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

        /* Encode text before the special token */
        if (earliest_start > current_pos) {
            size_t segment_len = earliest_start - current_pos;
            char *segment = (char*)malloc(segment_len + 1);
            memcpy(segment, text + current_pos, segment_len);
            segment[segment_len] = '\0';

            size_t segment_ids_len;
            int *segment_ids = regex_tokenizer_encode_ordinary(tok, segment, &segment_ids_len);

            /* Add to result */
            if (result_len + segment_ids_len > capacity) {
                capacity = (result_len + segment_ids_len) * 2;
                result = (int*)realloc(result, capacity * sizeof(int));
            }
            memcpy(result + result_len, segment_ids, segment_ids_len * sizeof(int));
            result_len += segment_ids_len;

            free(segment_ids);
            free(segment);
        }

        /* Add the special token */
        if (result_len + 1 > capacity) {
            capacity = (result_len + 1) * 2;
            result = (int*)realloc(result, capacity * sizeof(int));
        }
        result[result_len++] = earliest_token_idx;

        /* Move past the special token */
        current_pos = earliest_start + earliest_len;
    }

    *out_len = result_len;
    return result;
}

/* Decode tokens to text */
char* regex_tokenizer_decode(RegexTokenizer *tok, const int *ids, size_t ids_len) {
    size_t total_len = 0;

    /* Calculate total length */
    for (size_t i = 0; i < ids_len; i++) {
        int idx = ids[i];

        /* Check special tokens first */
        bool found = false;
        for (size_t j = 0; j < tok->base.num_special_tokens; j++) {
            if (tok->base.special_tokens[j].idx == idx) {
                total_len += strlen(tok->base.special_tokens[j].token);
                found = true;
                break;
            }
        }

        if (!found) {
            /* Check vocab */
            VocabEntry *entry = vocab_find_by_idx(&tok->base, idx);
            if (entry) {
                total_len += entry->length;
            } else {
                fprintf(stderr, "Warning: Token ID %d not found in vocabulary\n", idx);
            }
        }
    }

    /* Allocate and fill output */
    char *output = (char*)malloc(total_len + 1);
    size_t out_pos = 0;

    for (size_t i = 0; i < ids_len; i++) {
        int idx = ids[i];

        /* Check special tokens */
        bool found = false;
        for (size_t j = 0; j < tok->base.num_special_tokens; j++) {
            if (tok->base.special_tokens[j].idx == idx) {
                size_t len = strlen(tok->base.special_tokens[j].token);
                memcpy(output + out_pos, tok->base.special_tokens[j].token, len);
                out_pos += len;
                found = true;
                break;
            }
        }

        if (!found) {
            /* Check vocab */
            VocabEntry *entry = vocab_find_by_idx(&tok->base, idx);
            if (entry) {
                memcpy(output + out_pos, entry->bytes, entry->length);
                out_pos += entry->length;
            }
            /* Note: We skip missing tokens silently in the copying phase */
        }
    }

    output[out_pos] = '\0';
    return output;
}

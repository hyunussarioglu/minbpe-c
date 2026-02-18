/*
 * base.c
 * Implementation of the base Tokenizer and helper functions.
 */

#include "base.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <limits.h>

char* read_file(const char *filename) {
    FILE *f = fopen(filename, "r");
    if (!f) {
        fprintf(stderr, "Error: Could not open file %s\n", filename);
        return NULL;
    }

    /* Get file size */
    if (fseek(f, 0, SEEK_END) != 0) {
        fprintf(stderr, "Error: Could not seek in file %s\n", filename);
        fclose(f);
        return NULL;
    }
    long size = ftell(f);
    if (size < 0) {
        fprintf(stderr, "Error: Could not tell size of file %s\n", filename);
        fclose(f);
        return NULL;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fprintf(stderr, "Error: Could not rewind file %s\n", filename);
        fclose(f);
        return NULL;
    }

    /* Read file */
    char *content = (char*)malloc((size_t)size + 1);
    if (!content) {
        fprintf(stderr, "Error: Could not allocate memory to read file %s\n", filename);
        fclose(f);
        return NULL;
    }

    size_t read = fread(content, 1, (size_t)size, f);
    if (read != (size_t)size) {
        fprintf(stderr, "Error: Could not read entire file %s\n", filename);
        free(content);
        fclose(f);
        return NULL;
    }

    content[size] = '\0';

    fclose(f);
    return content;
}

/* Hash function for token pairs */
static size_t hash_pair(TokenPair pair, size_t capacity) {
    size_t hash = ((size_t)pair.first * 73856093) ^ ((size_t)pair.second * 19349663);
    return hash % capacity;
}

/* Create a statistics map */
StatsMap* stats_map_create(size_t capacity) {
    StatsMap *map = (StatsMap*)malloc(sizeof(StatsMap));
    if (!map) return NULL;

    map->buckets = (StatsEntry**)calloc(capacity, sizeof(StatsEntry*));
    if (!map->buckets) {
        free(map);
        return NULL;
    }

    map->size = 0;
    map->capacity = capacity;
    map->next_insertion_order = 0;
    return map;
}

/* Destroy a statistics map */
void stats_map_destroy(StatsMap *map) {
    if (!map) return;

    for (size_t i = 0; i < map->capacity; i++) {
        StatsEntry *entry = map->buckets[i];
        while (entry) {
            StatsEntry *next = entry->next;
            free(entry);
            entry = next;
        }
    }

    free(map->buckets);
    free(map);
}

/* Get count for a pair (returns 0 if not found) */
int stats_map_get(StatsMap *map, TokenPair pair) {
    size_t bucket = hash_pair(pair, map->capacity);
    StatsEntry *entry = map->buckets[bucket];

    while (entry) {
        if (entry->pair.first == pair.first && entry->pair.second == pair.second) {
            return entry->count;
        }
        entry = entry->next;
    }

    return 0;  // Not found
}

// Update statistics map by incrementing count for pair or creating new entry
void stats_map_update(StatsMap *map, TokenPair pair) {
    size_t bucket = hash_pair(pair, map->capacity);
    StatsEntry *entry = map->buckets[bucket];
    
    // First, try to find existing entry
    while (entry) {
        if (entry->pair.first == pair.first && entry->pair.second == pair.second) {
            entry->count++;  // Increment
            return;
        }
        entry = entry->next;
    }
    
    // If not found, create new entry with count = 1
    entry = (StatsEntry*)malloc(sizeof(StatsEntry));
    entry->pair = pair;
    entry->count = 1;
    entry->insertion_order = map->next_insertion_order++;
    entry->next = map->buckets[bucket];
    map->buckets[bucket] = entry;
    map->size++;
}

/* Get the pair with maximum count */
TokenPair stats_map_max_pair(StatsMap *map) {
    TokenPair max_pair = {-1, -1};
    int max_count = -1;
    int min_insertion_order = INT_MAX;

    for (size_t i = 0; i < map->capacity; i++) {
        StatsEntry *entry = map->buckets[i];
        while (entry) {
            if (entry->count > max_count) {
                max_count = entry->count;
                min_insertion_order = entry->insertion_order;
                max_pair = entry->pair;
            } else if (entry->count == max_count && entry->insertion_order < min_insertion_order) {
                min_insertion_order = entry->insertion_order;
                max_pair = entry->pair;
            }
            entry = entry->next;
        }
    }

    return max_pair;
}

/* Get statistics of consecutive pairs */
StatsMap* get_stats(const int *ids, size_t ids_len, StatsMap *counts) {
    if (counts == NULL) {
        counts = stats_map_create(4096);
    }

    for (size_t i = 0; i < ids_len - 1; i++) {
        TokenPair pair = {ids[i], ids[i + 1]};
        stats_map_update(counts, pair);
    }

    return counts;
}

/* Merge all occurrences of a pair with new token */
int* merge_tokens(const int *ids, size_t ids_len, TokenPair pair, int idx, size_t *out_len) {
    int *newids = (int*)malloc(ids_len * sizeof(int));
    size_t j = 0;
    size_t i = 0;

    while (i < ids_len) {
        if (i < ids_len - 1 && ids[i] == pair.first && ids[i + 1] == pair.second) {
            newids[j++] = idx;
            i += 2;
        } else {
            newids[j++] = ids[i];
            i++;
        }
    }

    *out_len = j;
    return newids;
}

/* Replace control characters with escape sequences */
void replace_control_characters(const char *s, char *out, size_t out_size) {
    size_t out_idx = 0;

    for (size_t i = 0; s[i] && out_idx < out_size - 1; i++) {
        unsigned char ch = (unsigned char)s[i];

        /* Check if it's a control character */
        if (ch < 32 || ch == 127) {
            /* Write escape sequence */
            int written = snprintf(out + out_idx, out_size - out_idx, "\\u%04x", ch);
            if (written > 0) {
                out_idx += written;
            }
        } else {
            out[out_idx++] = ch;
        }
    }

    out[out_idx] = '\0';
}

/* Render token bytes as string */
void render_token(const uint8_t *token, size_t token_len, char *out, size_t out_size) {
    /* Try to decode as UTF-8 */
    char temp[256];
    size_t temp_idx = 0;

    for (size_t i = 0; i < token_len && temp_idx < sizeof(temp) - 1; i++) {
        temp[temp_idx++] = token[i];
    }
    temp[temp_idx] = '\0';

    replace_control_characters(temp, out, out_size);
}

/* Find vocab entry by token ID */
VocabEntry* vocab_find_by_idx(Tokenizer *tok, int idx) {
    for (size_t i = 0; i < tok->vocab_size; i++) {
        if (tok->vocab[i].idx == idx) {
            return &tok->vocab[i];
        }
    }
    return NULL;
}

/* Create a new tokenizer */
Tokenizer* tokenizer_create(void) {
    Tokenizer *tok = (Tokenizer*)calloc(1, sizeof(Tokenizer));
    if (!tok) return NULL;

    /* Allocate merges */
    tok->merges_capacity = MAX_MERGES;
    tok->merges = (MergeEntry*)calloc(tok->merges_capacity, sizeof(MergeEntry));

    /* Allocate special tokens */
    tok->special_tokens = (SpecialToken*)calloc(MAX_SPECIAL_TOKENS, sizeof(SpecialToken));

    /* Allocate vocab */
    tok->vocab_capacity = MAX_VOCAB_SIZE;
    tok->vocab = (VocabEntry*)calloc(tok->vocab_capacity, sizeof(VocabEntry));

    /* Initialize with 256 byte tokens */
    tokenizer_build_vocab(tok);

    return tok;
}

/* Destroy a tokenizer */
void tokenizer_destroy(Tokenizer *tok) {
    if (!tok) return;

    /* Free vocab entries */
    for (size_t i = 0; i < tok->vocab_size; i++) {
        if (tok->vocab[i].bytes) {
            free(tok->vocab[i].bytes);
        }
    }

    free(tok->vocab);
    free(tok->merges);
    free(tok->special_tokens);
    free(tok);
}

/* Build vocabulary from merges */
void tokenizer_build_vocab(Tokenizer *tok) {
    /* First 256 tokens are individual bytes */
    tok->vocab_size = 0;

    for (int i = 0; i < 256; i++) {
        tok->vocab[i].idx = i;
        tok->vocab[i].bytes = (uint8_t*)malloc(1);
        tok->vocab[i].bytes[0] = (uint8_t)i;
        tok->vocab[i].length = 1;
        tok->vocab_size++;
    }

    /* Add merged tokens */
    for (size_t i = 0; i < tok->num_merges; i++) {
        /* Find vocab entries for p0 and p1 */
        VocabEntry *token0 = vocab_find_by_idx(tok, tok->merges[i].pair.first);
        VocabEntry *token1 = vocab_find_by_idx(tok, tok->merges[i].pair.second);

        if (token0 && token1) {
            tok->vocab[tok->vocab_size].idx = tok->merges[i].idx;
            tok->vocab[tok->vocab_size].length = token0->length + token1->length;
            tok->vocab[tok->vocab_size].bytes = (uint8_t*)malloc(tok->vocab[tok->vocab_size].length);
            memcpy(tok->vocab[tok->vocab_size].bytes, token0->bytes, token0->length);
            memcpy(tok->vocab[tok->vocab_size].bytes + token0->length, token1->bytes, token1->length);
            tok->vocab_size++;
        }
    }

    /* Add special tokens */
    for (size_t i = 0; i < tok->num_special_tokens; i++) {
        if (tok->vocab_size >= tok->vocab_capacity) break;
        size_t len = strlen(tok->special_tokens[i].token);
        tok->vocab[tok->vocab_size].idx = tok->special_tokens[i].idx;
        tok->vocab[tok->vocab_size].length = len;
        tok->vocab[tok->vocab_size].bytes = (uint8_t*)malloc(len);
        memcpy(tok->vocab[tok->vocab_size].bytes, tok->special_tokens[i].token, len);
        tok->vocab_size++;
    }
}

/* Save tokenizer to files */
void tokenizer_save(Tokenizer *tok, const char *file_prefix) {
    char model_file[256];
    char vocab_file[256];

    snprintf(model_file, sizeof(model_file), "%s.model", file_prefix);
    snprintf(vocab_file, sizeof(vocab_file), "%s.vocab", file_prefix);

    /* Write model file */
    FILE *f = fopen(model_file, "w");
    if (!f) {
        fprintf(stderr, "Error: Could not open %s for writing\n", model_file);
        return;
    }

    fprintf(f, "minbpe v1\n");
    fprintf(f, "%s\n", tok->pattern);
    fprintf(f, "%zu\n", tok->num_special_tokens);

    for (size_t i = 0; i < tok->num_special_tokens; i++) {
        fprintf(f, "%s %d\n", tok->special_tokens[i].token, tok->special_tokens[i].idx);
    }

    for (size_t i = 0; i < tok->num_merges; i++) {
        fprintf(f, "%d %d\n", tok->merges[i].pair.first, tok->merges[i].pair.second);
    }

    fclose(f);

    /* Write vocab file */
    f = fopen(vocab_file, "w");
    if (!f) {
        fprintf(stderr, "Error: Could not open %s for writing\n", vocab_file);
        return;
    }

    for (size_t i = 0; i < tok->vocab_size; i++) {
        char rendered[256];
        char rendered0[256];
        char rendered1[256];
        render_token(tok->vocab[i].bytes, tok->vocab[i].length, rendered, sizeof(rendered));
        size_t j = 0;
        while (j < tok->num_merges && tok->merges[j].idx != tok->vocab[i].idx) {
            j++;
        }
        if (j < tok->num_merges) {
            VocabEntry *token0 = vocab_find_by_idx(tok, tok->merges[j].pair.first);
            VocabEntry *token1 = vocab_find_by_idx(tok, tok->merges[j].pair.second);

            render_token(token0->bytes, token0->length, rendered0, sizeof(rendered0));
            render_token(token1->bytes, token1->length, rendered1, sizeof(rendered1));
            fprintf(f, "[%s][%s] -> [%s] %d\n", rendered0, rendered1, rendered, tok->vocab[i].idx);
        }
        else
            fprintf(f, "[%s] %d\n", rendered, tok->vocab[i].idx);
    }

    fclose(f);
}

/* Load tokenizer from model file */
void tokenizer_load(Tokenizer *tok, const char *model_file) {
    FILE *f = fopen(model_file, "r");
    if (!f) {
        fprintf(stderr, "Error: Could not open %s for reading\n", model_file);
        return;
    }

    char line[256];

    /* Read version */
    if (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\n")] = 0;
        if (strcmp(line, "minbpe v1") != 0) {
            fprintf(stderr, "Error: Invalid model version\n");
            fclose(f);
            return;
        }
    }

    /* Read pattern */
    if (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\n")] = 0;
        snprintf(tok->pattern, sizeof(tok->pattern), "%s", line);
    }

    /* Read special tokens */
    if (fgets(line, sizeof(line), f)) {
        tok->num_special_tokens = atoi(line);
    }

    for (size_t i = 0; i < tok->num_special_tokens; i++) {
        if (fgets(line, sizeof(line), f)) {
            char token[64];
            int idx;
            sscanf(line, "%s %d", token, &idx);
            snprintf(tok->special_tokens[i].token, sizeof(tok->special_tokens[i].token), "%s", token);
            tok->special_tokens[i].idx = idx;
        }
    }

    /* Read merges */
    tok->num_merges = 0;
    int idx = 256;
    while (fgets(line, sizeof(line), f)) {
        int idx1, idx2;
        if (sscanf(line, "%d %d", &idx1, &idx2) == 2) {
            tok->merges[tok->num_merges].pair.first = idx1;
            tok->merges[tok->num_merges].pair.second = idx2;
            tok->merges[tok->num_merges].idx = idx;
            tok->num_merges++;
            idx++;
        }
    }

    fclose(f);

    /* Rebuild vocabulary */
    tokenizer_build_vocab(tok);
}

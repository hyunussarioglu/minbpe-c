/*
 * base.h
 * Contains the base Tokenizer structure and common helper functions.
 * The base also contains the save/load functionality.
 */

#ifndef MINBPE_BASE_H
#define MINBPE_BASE_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* Maximum buffer sizes */
#define MAX_PATTERN_LENGTH 256
#define MAX_SPECIAL_TOKENS 16
#define MAX_MERGES 130816
#define MAX_VOCAB_SIZE 131072 // 256 + MAX_MERGES + MAX_SPECIAL_TOKENS

/* Pair structure for consecutive token pairs */
typedef struct {
    int first;
    int second;
} TokenPair;

/* Hash map entry for pair statistics */
typedef struct StatsEntry {
    TokenPair pair;
    int count;
    int insertion_order;  /* Order in which this pair was first inserted */
    struct StatsEntry *next;
} StatsEntry;

/* Hash map for statistics */
typedef struct {
    StatsEntry **buckets;
    size_t size;
    size_t capacity;
    int next_insertion_order;  /* Counter for insertion order */
} StatsMap;

/* Merge entry in the merges dictionary */
typedef struct {
    TokenPair pair;
    int idx;
} MergeEntry;

/* Special token entry */
typedef struct {
    char token[64];
    int idx;
} SpecialToken;

/* Vocab entry - maps token ID to byte sequence */
typedef struct {
    int idx;
    uint8_t *bytes;
    size_t length;
} VocabEntry;

/* Base Tokenizer structure */
typedef struct {
    /* Merges dictionary: (int, int) -> int */
    MergeEntry *merges;
    size_t num_merges;
    size_t merges_capacity;

    /* Pattern for regex splitting */
    char pattern[MAX_PATTERN_LENGTH];

    /* Special tokens: str -> int */
    SpecialToken *special_tokens;
    size_t num_special_tokens;

    /* Vocabulary: int -> bytes */
    VocabEntry *vocab;
    size_t vocab_size;
    size_t vocab_capacity;
} Tokenizer;

/* Function prototypes */

/* Helper functions */
char* read_file(const char *filename);
StatsMap* get_stats(const int *ids, size_t ids_len, StatsMap *counts);
int* merge_tokens(const int *ids, size_t ids_len, TokenPair pair, int idx, size_t *out_len);
void replace_control_characters(const char *s, char *out, size_t out_size);
void render_token(const uint8_t *token, size_t token_len, char *out, size_t out_size);
VocabEntry* vocab_find_by_idx(Tokenizer *tok, int idx);

/* Stats map functions */
StatsMap* stats_map_create(size_t capacity);
void stats_map_destroy(StatsMap *map);
int stats_map_get(StatsMap *map, TokenPair pair);
void stats_map_update(StatsMap *map, TokenPair pair);
TokenPair stats_map_max_pair(StatsMap *map);

/* Tokenizer functions */
Tokenizer* tokenizer_create(void);
void tokenizer_destroy(Tokenizer *tok);
void tokenizer_build_vocab(Tokenizer *tok);
void tokenizer_save(Tokenizer *tok, const char *file_prefix);
void tokenizer_load(Tokenizer *tok, const char *model_file);

/* Virtual functions - to be implemented by subclasses */
void tokenizer_train(Tokenizer *tok, const char *text, size_t vocab_size, bool verbose);
int* tokenizer_encode(Tokenizer *tok, const char *text, size_t *out_len);
char* tokenizer_decode(Tokenizer *tok, const int *ids, size_t ids_len);

#endif /* MINBPE_BASE_H */

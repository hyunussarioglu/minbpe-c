/*
 * base.h
 * Contains the base Tokenizer structure and common helper functions.
 * The base also contains the save/load functionality.
 */

#ifndef MINBPE_BASE_H
#define MINBPE_BASE_H

#include "version.h"
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* Maximum buffer sizes */
#define MAX_PATTERN_LENGTH 256
#define MAX_SPECIAL_TOKENS 16
#define MAX_MERGES 130816 /* Training limit and initial merge allocation. */
#define MAX_MODEL_MERGES (199998 - 256) /* Includes o200k_base when loading. */
#define MAX_VOCAB_SIZE (256 + MAX_MODEL_MERGES + MAX_SPECIAL_TOKENS)
/* A small model can specify exponentially long tokens via repeated doubling. */
#ifndef MAX_VOCAB_BYTES
#define MAX_VOCAB_BYTES (64u * 1024u * 1024u)
#endif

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
    uint8_t *vocab_bytes; /* Owns all byte slices in vocab. */
    size_t vocab_size;
    size_t vocab_capacity;

    /* Open-addressed pair -> token ID index. Zero marks an empty slot. */
    int *merge_index;
    size_t index_capacity;

    /* Owned, immutable PCRE2 pattern for regex-based tokenizers. */
    struct MinbpePattern *compiled_pattern;
} Tokenizer;

/* Per-call results for the length-aware and batch API. */
typedef enum {
    MINBPE_OK = 0,
    MINBPE_INVALID_ARGUMENT,
    MINBPE_INVALID_UTF8,
    MINBPE_INVALID_SPECIAL_MODE,
    MINBPE_DISALLOWED_SPECIAL,
    MINBPE_UNKNOWN_ID,
    MINBPE_MODEL_NOT_LOADED,
    MINBPE_REGEX_ERROR,
    MINBPE_OVERFLOW,
    MINBPE_OUT_OF_MEMORY
} MinbpeStatus;

/* Returns a static message. No global error state is used. */
const char *minbpe_status_string(MinbpeStatus status);

/* A borrowed span of len bytes. Embedded NUL bytes are ordinary data. */
typedef struct {
    const char *data;
    size_t len;
} MinbpeText;

/* Row i occupies ids[offsets[i]..offsets[i+1]). offsets has count + 1
 * entries, starting at zero. offsets[count] is the total number of IDs. */
typedef struct {
    int *ids;
    size_t *offsets;
    size_t count;
} MinbpeBatch;

/* Release both arrays and reset the batch. Safe on NULL or a zeroed batch. */
void minbpe_batch_free(MinbpeBatch *batch);

/* Contracts for *_encode_n, *_decode_n and *_encode_batch in the tokenizer headers:
 * - Input pointers may be NULL only for zero lengths. Lengths count bytes for
 *   text and elements for IDs. No input terminator is required.
 * - Scalar results belong to the caller. Use free() even for empty results.
 *   Decoded text includes an extra trailing NUL excluded from its byte count.
 * - Batch inputs are independent. Free a successful result before reusing it.
 *   Optional failed_index receives the zero-based failing row, or SIZE_MAX on
 *   success or a batch-wide error. All other output pointers are required.
 * - Failures clear the supplied result pointers and lengths or batch fields.
 */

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

/* Loading replaces the model only on success. Save writes .vocab and .model. */
Tokenizer* tokenizer_create(void);
void tokenizer_destroy(Tokenizer *tok);
bool tokenizer_build_vocab(Tokenizer *tok);
bool tokenizer_save(Tokenizer *tok, const char *file_prefix);
bool tokenizer_load(Tokenizer *tok, const char *model_file);

#endif /* MINBPE_BASE_H */

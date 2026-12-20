#include "internal.h"
#include <stdlib.h>
#include <string.h>

#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>

/* Keep the v1 pattern verbatim when saving. PCRE2's \s also includes
 * U+180E, which is not Unicode White_Space. Spell out the class only
 * for built-in patterns so custom regexes keep PCRE2 semantics. */
#define GPT4_PREFIX "'(?i:[sdmt]|ll|ve|re)|[^\\r\\n\\p{L}\\p{N}]?+\\p{L}+|\\p{N}{1,3}| ?[^"
#define WS_CHARS "\\p{Z}\\x09-\\x0D\\x{85}"
#define WS "[" WS_CHARS "]"

static const char GPT4_SPLIT_PATTERN[] =
    GPT4_PREFIX "\\s\\p{L}\\p{N}]++[\\r\\n]*|\\s*[\\r\\n]|\\s+(?!\\S)|\\s+";
static const char GPT4_PCRE_PATTERN[] =
    GPT4_PREFIX WS_CHARS "\\p{L}\\p{N}]++[\\r\\n]*|" WS "*[\\r\\n]|"
    WS "+(?![^" WS_CHARS "])|" WS "+";

/* The two o200k word alternatives share the optional contraction suffix.
 * Factoring it out leaves the serialized pattern within the v1 byte limit. */
#define LEAD "[^\\r\\n\\p{L}\\p{N}]?"
#define UPPER "[\\p{Lu}\\p{Lt}\\p{Lm}\\p{Lo}\\p{M}]"
#define LOWER "[\\p{Ll}\\p{Lm}\\p{Lo}\\p{M}]"
#define O200K_PREFIX "(?:" LEAD UPPER "*" LOWER "+|" LEAD UPPER "+" LOWER "*)" \
                     "(?i:'s|'t|'re|'ve|'m|'ll|'d)?|\\p{N}{1,3}| ?[^"
const char O200K_SPLIT_PATTERN[] =
    O200K_PREFIX "\\s\\p{L}\\p{N}]+[\\r\\n/]*|\\s*[\\r\\n]+|\\s+(?!\\S)|\\s+";
static const char O200K_PCRE_PATTERN[] =
    O200K_PREFIX WS_CHARS "\\p{L}\\p{N}]+[\\r\\n/]*|" WS "*[\\r\\n]+|"
    WS "+(?![^" WS_CHARS "])|" WS "+";

/* GPT-2 contractions are case-sensitive. Numbers may span any number of digits. */
#define R50K_PREFIX "'(?:[sdmt]|ll|ve|re)| ?\\p{L}++| ?\\p{N}++| ?[^"
const char R50K_SPLIT_PATTERN[] =
    R50K_PREFIX "\\s\\p{L}\\p{N}]++|\\s++$|\\s+(?!\\S)|\\s";
static const char R50K_PCRE_PATTERN[] =
    R50K_PREFIX WS_CHARS "\\p{L}\\p{N}]++|" WS "++$|" WS "+(?![^" WS_CHARS "])|" WS;

static const char *builtin_pattern(const char *pattern) {
    if (!strcmp(pattern, GPT4_SPLIT_PATTERN)) return GPT4_PCRE_PATTERN;
    if (!strcmp(pattern, O200K_SPLIT_PATTERN)) return O200K_PCRE_PATTERN;
    if (!strcmp(pattern, R50K_SPLIT_PATTERN)) return R50K_PCRE_PATTERN;
    return NULL;
}

static pcre2_code *compile_pattern(const char *pattern) {
    int error;
    PCRE2_SIZE offset;
    const char *builtin = builtin_pattern(pattern);
    if (builtin) pattern = builtin;
    /* Forbid \C so a match can never end in the middle of a UTF-8 character. */
    return pcre2_compile((PCRE2_SPTR)pattern, PCRE2_ZERO_TERMINATED,
                         PCRE2_UTF | PCRE2_UCP | PCRE2_NEVER_BACKSLASH_C,
                         &error, &offset, NULL);
}

bool regex_pattern_valid(const char *pattern) {
    if (!pattern || strlen(pattern) >= MAX_PATTERN_LENGTH)
        return false;
    pcre2_code *re = compile_pattern(pattern);
    if (!re) return false;
    pcre2_code_free(re);
    return true;
}

/* A matched special skips the ordinary UTF-8 check. Validate its spelling
 * once when building the vocabulary, treating metacharacters literally. */
bool regex_special_valid(const char *name) {
    if (!*name || strpbrk(name, "\r\n")) return false;
    while (*name && (unsigned char)*name < 128) name++;
    if (!*name) return true;
    int error;
    PCRE2_SIZE offset;
    pcre2_code *literal = pcre2_compile((PCRE2_SPTR)name, PCRE2_ZERO_TERMINATED,
                                        PCRE2_UTF | PCRE2_LITERAL, &error, &offset, NULL);
    if (!literal) return false;
    pcre2_code_free(literal);
    return true;
}

struct MinbpePattern {
    pcre2_code *code;
    char source[MAX_PATTERN_LENGTH];
};

void regex_free_pattern(struct MinbpePattern *pattern) {
    if (!pattern) return;
    pcre2_code_free(pattern->code);
    free(pattern);
}

static const pcre2_code *cached_pattern(const Tokenizer *tok) {
    const struct MinbpePattern *pattern = tok->compiled_pattern;
    if (pattern && !strncmp(pattern->source, tok->pattern, sizeof(tok->pattern)))
        return pattern->code;
    return NULL;
}

/* Only create, load and train may replace the tokenizer's compiled code. */
bool regex_prepare_pattern(Tokenizer *tok) {
    if (cached_pattern(tok)) return true;
    if (!memchr(tok->pattern, 0, sizeof(tok->pattern))) return false;
    struct MinbpePattern *pattern = malloc(sizeof(*pattern));
    if (!pattern) return false;
    pattern->code = compile_pattern(tok->pattern);
    if (!pattern->code) {
        free(pattern);
        return false;
    }
#ifndef MINBPE_NO_JIT
    /* PCRE2 uses the interpreter if JIT is unavailable. Restrict JIT to
     * built-in patterns so custom patterns retain their match limits. */
    if (builtin_pattern(tok->pattern))
        (void)pcre2_jit_compile(pattern->code, PCRE2_JIT_COMPLETE);
#endif
    strcpy(pattern->source, tok->pattern);
    regex_free_pattern(tok->compiled_pattern);
    tok->compiled_pattern = pattern;
    return true;
}

/* Both encoding and training visit slices of the original input. */
typedef MinbpeStatus (*ChunkVisitor)(const char *text, size_t len, void *context);

static MinbpeStatus visit_chunks(const char *text, size_t len, const pcre2_code *re,
                                 pcre2_match_data *data, ChunkVisitor visit, void *context) {
    size_t pos = 0;
    uint32_t options = PCRE2_NOTEMPTY;
    while (pos < len) {
        int rc = pcre2_match(re, (PCRE2_SPTR)text, len, pos, options, data, NULL);
        if (rc == PCRE2_ERROR_JIT_STACKLIMIT) {
            /* Retry this match and finish this subject with the interpreter. */
            options |= PCRE2_NO_JIT;
            rc = pcre2_match(re, (PCRE2_SPTR)text, len, pos, options, data, NULL);
        }
        if (rc == PCRE2_ERROR_NOMATCH) return visit(text + pos, len - pos, context);
        if (rc <= PCRE2_ERROR_UTF8_ERR1 && rc >= PCRE2_ERROR_UTF8_ERR21)
            return MINBPE_INVALID_UTF8;
        if (rc == PCRE2_ERROR_NOMEMORY) return MINBPE_OUT_OF_MEMORY;
        if (rc < 0) return MINBPE_REGEX_ERROR;
        /* The first successful match validated the entire immutable subject.
         * Following offsets come from this same UTF-aware pattern. */
        options |= PCRE2_NO_UTF_CHECK;
        PCRE2_SIZE *range = pcre2_get_ovector_pointer(data);
        size_t start = range[0], end = range[1];
        if (start < pos || end <= start || end > len) return MINBPE_REGEX_ERROR;
        if (start > pos) {
            MinbpeStatus gap = visit(text + pos, start - pos, context);
            if (gap != MINBPE_OK) return gap;
        }
        MinbpeStatus status = visit(text + start, end - start, context);
        if (status != MINBPE_OK) return status;
        pos = end;
    }
    return MINBPE_OK;
}

/* Adjacent spans cover the entire subject, including unmatched text.
 * One exclusive end per chunk is enough to recover every boundary. */
typedef struct {
    const char *start;
    size_t *ends;
    size_t count, capacity;
} Boundaries;

static MinbpeStatus record_end(const char *text, size_t len, void *context) {
    Boundaries *chunks = context;
    if (chunks->count == chunks->capacity) {
        if (chunks->capacity > SIZE_MAX / 2 / sizeof(size_t)) return MINBPE_OVERFLOW;
        size_t capacity = chunks->capacity ? chunks->capacity * 2 : 64;
        size_t *ends = realloc(chunks->ends, capacity * sizeof(*ends));
        if (!ends) return MINBPE_OUT_OF_MEMORY;
        chunks->ends = ends;
        chunks->capacity = capacity;
    }
    chunks->ends[chunks->count++] = (size_t)(text - chunks->start) + len;
    return MINBPE_OK;
}

static bool split_boundaries(const char *text, const pcre2_code *re, Boundaries *chunks) {
    pcre2_match_data *data = pcre2_match_data_create_from_pattern(re, NULL);
    bool ok = data && visit_chunks(text, strlen(text), re, data, record_end, chunks) == MINBPE_OK;
    pcre2_match_data_free(data);
    return ok;
}

/* Keep the existing helper for callers requesting owned strings. Training
 * takes the boundary array directly and never creates these copies. */
bool regex_split_text(const char *text, const char *pattern, char ***chunks, size_t *num_chunks) {
    *chunks = NULL;
    *num_chunks = 0;
    Boundaries spans = {.start = text};
    pcre2_code *re = compile_pattern(pattern);
    if (!re) return false;
    bool ok = split_boundaries(text, re, &spans);
    pcre2_code_free(re);
    if (!ok) {
        free(spans.ends);
        return false;
    }
    char **items = calloc(spans.count, sizeof(*items));
    if (spans.count && !items) {
        free(spans.ends);
        return false;
    }
    size_t start = 0;
    for (size_t i = 0; i < spans.count; i++) {
        size_t len = spans.ends[i] - start;
        items[i] = malloc(len + 1);
        if (!items[i]) {
            while (i) free(items[--i]);
            free(items);
            free(spans.ends);
            return false;
        }
        memcpy(items[i], text + start, len);
        items[i][len] = 0;
        start = spans.ends[i];
    }
    free(spans.ends);
    *chunks = items;
    *num_chunks = spans.count;
    return true;
}

RegexTokenizer *regex_tokenizer_create(const char *pattern) {
    if (!pattern) pattern = GPT4_SPLIT_PATTERN;
    if (strlen(pattern) >= MAX_PATTERN_LENGTH) return NULL;
    RegexTokenizer *tok = malloc(sizeof(*tok));
    if (!tok || !tokenizer_init(&tok->base)) {
        free(tok);
        return NULL;
    }
    strcpy(tok->base.pattern, pattern);
    if (!regex_prepare_pattern(&tok->base)) {
        regex_tokenizer_destroy(tok);
        return NULL;
    }
    return tok;
}

void regex_tokenizer_destroy(RegexTokenizer *tok) {
    if (tok) tokenizer_clear(&tok->base);
    free(tok);
}

bool regex_tokenizer_register_special_tokens(RegexTokenizer *tok, const char **tokens,
                                             const int *indices, size_t n) {
    if (!tok || (n && (!tokens || !indices))) return false;
    Tokenizer *base = &tok->base;
    size_t old_count = base->num_special_tokens;
    if (n > MAX_SPECIAL_TOKENS - old_count) return false;
    for (size_t i = 0; i < n; i++) {
        SpecialToken *s = &base->special_tokens[old_count + i];
        if (!tokens[i] || strlen(tokens[i]) >= sizeof(s->token)) return false;
        strcpy(s->token, tokens[i]);
        s->idx = indices[i];
    }
    base->num_special_tokens += n;
    if (tokenizer_build_vocab(base)) return true;
    base->num_special_tokens = old_count;
    return false;
}

bool regex_tokenizer_train(RegexTokenizer *tok, const char *text, size_t vocab_size, bool verbose) {
    if (!tok || !text || vocab_size < 256 || vocab_size > 256 + MAX_MERGES) return false;
    Boundaries spans = {.start = text};
    bool ok = regex_prepare_pattern(&tok->base) &&
              split_boundaries(text, tok->base.compiled_pattern->code, &spans) &&
              tokenizer_fit(&tok->base, text, spans.ends, spans.count, vocab_size, verbose);
    free(spans.ends);
    return ok;
}

int *regex_encode_chunk(RegexTokenizer *tok, const uint8_t *bytes, size_t len, size_t *out_len) {
    EncodeSpec spec = {.base = tok ? &tok->base : NULL};
    int *ids;
    minbpe_encode_text(spec, (const char *)bytes, len, &ids, out_len);
    return ids;
}

typedef struct {
    EncodeSpec spec;
    int *ids;
    size_t used;
} Encoder;

static MinbpeStatus append_ids(const char *text, size_t len, void *context) {
    Encoder *enc = context;
    enc->used += encode_chunk(enc->spec.base, (const uint8_t *)text, len, enc->spec.shuffle,
                              enc->ids + enc->used);
    return MINBPE_OK;
}

/* Match only within this span, including for adjacent non-terminated rows. */
static const SpecialToken *special_at(const Tokenizer *tok, const char *text, size_t remaining) {
    const SpecialToken *best = NULL;
    size_t longest = 0;
    for (size_t i = 0; i < tok->num_special_tokens; i++) {
        const SpecialToken *s = &tok->special_tokens[i];
        if (s->token[0] != *text) continue;
        size_t len = strlen(s->token);
        if (len <= remaining && len > longest && !memcmp(text, s->token, len)) {
            longest = len;
            best = s;
        }
    }
    return best;
}

EncodeMode regex_encode_mode(const char *allowed_special) {
    if (!allowed_special || !strcmp(allowed_special, "none")) return ENCODE_ORDINARY;
    if (!strcmp(allowed_special, "all")) return ENCODE_SPECIAL;
    if (!strcmp(allowed_special, "none_raise")) return ENCODE_REJECT_SPECIAL;
    return ENCODE_INVALID;
}

static MinbpeStatus encode_row(Encoder *enc, MinbpeText input, const pcre2_code *re,
                               pcre2_match_data *data) {
    if (!input.len) return MINBPE_OK;
    const char *text = input.data;
    size_t start = 0;
    if (enc->spec.mode != ENCODE_ORDINARY && enc->spec.base->num_special_tokens) {
        for (size_t pos = 0; pos < input.len; ) {
            const SpecialToken *s = special_at(enc->spec.base, text + pos, input.len - pos);
            if (!s) {
                pos++;
                continue;
            }
            if (enc->spec.mode == ENCODE_REJECT_SPECIAL) return MINBPE_DISALLOWED_SPECIAL;
            MinbpeStatus status = visit_chunks(text + start, pos - start, re, data, append_ids, enc);
            if (status != MINBPE_OK) return status;
            enc->ids[enc->used++] = s->idx;
            pos += strlen(s->token);
            start = pos;
        }
    }
    return visit_chunks(text + start, input.len - start, re, data, append_ids, enc);
}

MinbpeStatus regex_encode_into(EncodeSpec spec, const MinbpeText *inputs,
                               MinbpeBatch *batch, size_t *failed_index) {
    /* Callers can edit the public pattern. Use a temporary on a mismatch
     * so parallel encodes never replace each other's code or match state. */
    const pcre2_code *re = cached_pattern(spec.base);
    pcre2_code *temporary = NULL;
    if (!re) {
        if (!memchr(spec.base->pattern, 0, sizeof(spec.base->pattern))) return MINBPE_REGEX_ERROR;
        temporary = compile_pattern(spec.base->pattern);
        if (!temporary) return MINBPE_REGEX_ERROR;
        re = temporary;
    }

    /* Match data belongs to this call. Each row starts with a new subject
     * and fresh UTF-8 validation, even when the previous row was valid. */
    pcre2_match_data *data = pcre2_match_data_create_from_pattern(re, NULL);
    MinbpeStatus status = data ? MINBPE_OK : MINBPE_OUT_OF_MEMORY;
    Encoder enc = {spec, batch->ids, 0};
    for (size_t i = 0; data && i < batch->count; i++) {
        status = encode_row(&enc, inputs[i], re, data);
        if (status != MINBPE_OK) {
            if (failed_index) *failed_index = i;
            break;
        }
        batch->offsets[i + 1] = enc.used;
    }
    pcre2_match_data_free(data);
    pcre2_code_free(temporary);
    return status;
}

static EncodeSpec regex_spec(const RegexTokenizer *tok, const char *allowed_special) {
    return (EncodeSpec){
        .base = tok ? &tok->base : NULL,
        .mode = regex_encode_mode(allowed_special)
    };
}

MinbpeStatus regex_tokenizer_encode_n(const RegexTokenizer *tok, const char *text, size_t len,
    const char *allowed_special, int **out_ids, size_t *out_len) {
    return minbpe_encode_text(regex_spec(tok, allowed_special), text, len, out_ids, out_len);
}

MinbpeStatus regex_tokenizer_encode_batch(const RegexTokenizer *tok, const MinbpeText *inputs,
    size_t count, const char *allowed_special, MinbpeBatch *out, size_t *failed_index) {
    return minbpe_encode_batch(regex_spec(tok, allowed_special), inputs, count, out, failed_index);
}

MinbpeStatus regex_tokenizer_decode_n(const RegexTokenizer *tok, const int *ids, size_t count,
    char **out_text, size_t *out_len) {
    return decode_ids(tok ? &tok->base : NULL, ids, count, NULL, out_text, out_len);
}

int *regex_tokenizer_encode(RegexTokenizer *tok, const char *text, const char *allowed_special,
                            size_t *out_len) {
    return minbpe_encode_string(regex_spec(tok, allowed_special), text, out_len);
}

int *regex_tokenizer_encode_ordinary(RegexTokenizer *tok, const char *text, size_t *out_len) {
    return regex_tokenizer_encode(tok, text, "none", out_len);
}

int *regex_tokenizer_encode_with_specials(RegexTokenizer *tok, const char *text, size_t *out_len) {
    return regex_tokenizer_encode(tok, text, "all", out_len);
}

char *regex_tokenizer_decode(RegexTokenizer *tok, const int *ids, size_t n) {
    char *text;
    size_t len;
    regex_tokenizer_decode_n(tok, ids, n, &text, &len);
    return text;
}

#include "internal.h"
#include <stdlib.h>
#include <string.h>

#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>

/* Keep the v1 pattern verbatim when saving. PCRE2's \s also includes
 * U+180E, which is not Unicode White_Space. Spell out the class only
 * when compiling the built-in pattern so custom regexes keep PCRE2 semantics. */
#define GPT4_PREFIX "'(?i:[sdmt]|ll|ve|re)|[^\\r\\n\\p{L}\\p{N}]?+\\p{L}+|\\p{N}{1,3}| ?[^"
#define WS_CHARS "\\p{Z}\\x09-\\x0D\\x{85}"
#define WS "[" WS_CHARS "]"

static const char GPT4_SPLIT_PATTERN[] =
    GPT4_PREFIX "\\s\\p{L}\\p{N}]++[\\r\\n]*|\\s*[\\r\\n]|\\s+(?!\\S)|\\s+";
static const char GPT4_PCRE_PATTERN[] =
    GPT4_PREFIX WS_CHARS "\\p{L}\\p{N}]++[\\r\\n]*|" WS "*[\\r\\n]|"
    WS "+(?![^" WS_CHARS "])|" WS "+";

static pcre2_code *compile_pattern(const char *pattern) {
    int error;
    PCRE2_SIZE offset;
    if (!strcmp(pattern, GPT4_SPLIT_PATTERN)) pattern = GPT4_PCRE_PATTERN;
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
     * the built-in pattern so custom patterns retain their match limits. */
    if (!strcmp(tok->pattern, GPT4_SPLIT_PATTERN))
        (void)pcre2_jit_compile(pattern->code, PCRE2_JIT_COMPLETE);
#endif
    strcpy(pattern->source, tok->pattern);
    regex_free_pattern(tok->compiled_pattern);
    tok->compiled_pattern = pattern;
    return true;
}

/* Both encoding and training visit slices of the original input. */
typedef bool (*ChunkVisitor)(const char *text, size_t len, void *context);

static bool visit_chunks(const char *text, size_t len, const pcre2_code *re,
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
        if (rc < 0) return false;
        /* The first successful match validated the entire immutable subject.
         * Following offsets come from this same UTF-aware pattern. */
        options |= PCRE2_NO_UTF_CHECK;
        PCRE2_SIZE *range = pcre2_get_ovector_pointer(data);
        size_t start = range[0], end = range[1];
        if (start < pos || end <= start || end > len) return false;
        if (start > pos && !visit(text + pos, start - pos, context)) return false;
        if (!visit(text + start, end - start, context)) return false;
        pos = end;
    }
    return true;
}

/* Adjacent spans cover the entire subject, including unmatched text.
 * One exclusive end per chunk is enough to recover every boundary. */
typedef struct {
    const char *start;
    size_t *ends;
    size_t count, capacity;
} Boundaries;

static bool record_end(const char *text, size_t len, void *context) {
    Boundaries *chunks = context;
    if (chunks->count == chunks->capacity) {
        if (chunks->capacity > SIZE_MAX / 2 / sizeof(size_t)) return false;
        size_t capacity = chunks->capacity ? chunks->capacity * 2 : 64;
        size_t *ends = realloc(chunks->ends, capacity * sizeof(*ends));
        if (!ends) return false;
        chunks->ends = ends;
        chunks->capacity = capacity;
    }
    chunks->ends[chunks->count++] = (size_t)(text - chunks->start) + len;
    return true;
}

static bool split_boundaries(const char *text, const pcre2_code *re, Boundaries *chunks) {
    pcre2_match_data *data = pcre2_match_data_create_from_pattern(re, NULL);
    bool ok = data && visit_chunks(text, strlen(text), re, data, record_end, chunks);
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
    if (!out_len) return NULL;
    *out_len = 0;
    if (!tok || (len && !bytes)) return NULL;
    int *ids = allocate_ids(len);
    if (ids) *out_len = encode_chunk(&tok->base, bytes, len, NULL, ids);
    return ids;
}

typedef struct {
    const Tokenizer *base;
    const int *shuffle;
    int *ids;
    size_t used;
} Encoder;

static bool append_ids(const char *text, size_t len, void *context) {
    Encoder *enc = context;
    enc->used += encode_chunk(enc->base, (const uint8_t *)text, len, enc->shuffle,
                              enc->ids + enc->used);
    return true;
}

/* Literal specials split the subject before the regex. At a shared prefix,
 * prefer the longest registered token, independent of registration order. */
static const SpecialToken *special_at(const Tokenizer *tok, const char *text) {
    const SpecialToken *best = NULL;
    size_t longest = 0;
    for (size_t i = 0; i < tok->num_special_tokens; i++) {
        const SpecialToken *s = &tok->special_tokens[i];
        if (s->token[0] != *text) continue;
        size_t len = strlen(s->token);
        if (len > longest && !strncmp(text, s->token, len)) {
            longest = len;
            best = s;
        }
    }
    return best;
}

int *regex_encode(RegexTokenizer *tok, const char *text, const char *allowed_special,
                  const int *shuffle, size_t *out_len) {
    if (!out_len) return NULL;
    *out_len = 0;
    if (!tok || !text) return NULL;
    if (!allowed_special) allowed_special = "none";
    bool allow = !strcmp(allowed_special, "all");
    bool reject = !strcmp(allowed_special, "none_raise");
    if (!allow && !reject && strcmp(allowed_special, "none")) return NULL;

    /* Callers can edit the public pattern. Use a temporary on a mismatch
     * so parallel encodes never replace each other's code or match state. */
    const pcre2_code *re = cached_pattern(&tok->base);
    pcre2_code *temporary = NULL;
    if (!re) {
        if (!memchr(tok->base.pattern, 0, sizeof(tok->base.pattern))) return NULL;
        temporary = compile_pattern(tok->base.pattern);
        if (!temporary) return NULL;
        re = temporary;
    }
    pcre2_match_data *data = pcre2_match_data_create_from_pattern(re, NULL);
    size_t len = strlen(text);
    Encoder enc = {&tok->base, shuffle, allocate_ids(len), 0};
    bool ok = data && enc.ids;
    size_t start = 0;
    if (ok && (allow || reject) && tok->base.num_special_tokens) {
        for (size_t pos = 0; pos < len; ) {
            const SpecialToken *s = special_at(&tok->base, text + pos);
            if (!s) {
                pos++;
                continue;
            }
            if (reject || !visit_chunks(text + start, pos - start, re, data, append_ids, &enc)) {
                ok = false;
                break;
            }
            enc.ids[enc.used++] = s->idx;
            pos += strlen(s->token);
            start = pos;
        }
    }
    if (ok) ok = visit_chunks(text + start, len - start, re, data, append_ids, &enc);
    pcre2_match_data_free(data);
    pcre2_code_free(temporary);
    if (!ok) {
        free(enc.ids);
        return NULL;
    }
    *out_len = enc.used;
    return enc.ids;
}

int *regex_tokenizer_encode(RegexTokenizer *tok, const char *text, const char *allowed_special,
                            size_t *out_len) {
    return regex_encode(tok, text, allowed_special, NULL, out_len);
}

int *regex_tokenizer_encode_ordinary(RegexTokenizer *tok, const char *text, size_t *out_len) {
    return regex_tokenizer_encode(tok, text, "none", out_len);
}

int *regex_tokenizer_encode_with_specials(RegexTokenizer *tok, const char *text, size_t *out_len) {
    return regex_tokenizer_encode(tok, text, "all", out_len);
}

char *regex_tokenizer_decode(RegexTokenizer *tok, const int *ids, size_t n) {
    return tok ? decode_ids(&tok->base, ids, n, NULL, NULL) : NULL;
}

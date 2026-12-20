/* The v1 model stores token IDs implicitly in merge order, starting at 256. */
#define _POSIX_C_SOURCE 200809L
#include "internal.h"

#include <fcntl.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Return 1 for a complete line, 0 for EOF and -1 for invalid data or I/O
 * errors. Accept LF, CRLF and a final line without a newline. */
static int read_line(FILE *file, char *line, size_t capacity) {
    size_t len = 0;
    int c;
    while ((c = fgetc(file)) != EOF && c != '\n') {
        if (c == '\r') {
            if (fgetc(file) != '\n') return -1;
            break;
        }
        if (c == '\0' || len + 1 >= capacity) return -1;
        line[len++] = (char)c;
    }
    if (ferror(file)) return -1;
    line[len] = '\0';
    return c == EOF && len == 0 ? 0 : 1;
}

static bool parse_number(const char *text, int *result) {
    if (*text < '0' || *text > '9') return false;
    char *end;
    errno = 0;
    long value = strtol(text, &end, 10);
    if (errno || *end || value > INT_MAX) return false;
    *result = (int)value;
    return true;
}

static bool read_model(FILE *file, Tokenizer *tok) {
    char line[256];
    if (read_line(file, line, sizeof(line)) != 1 || strcmp(line, "minbpe v1") != 0)
        return false;
    if (read_line(file, tok->pattern, sizeof(tok->pattern)) != 1) return false;

    int count;
    if (read_line(file, line, sizeof(line)) != 1 || !parse_number(line, &count) ||
        count > MAX_SPECIAL_TOKENS)
        return false;
    if ((tok->pattern[0] || count) && !regex_prepare_pattern(tok)) return false;

    for (int i = 0; i < count; i++) {
        if (read_line(file, line, sizeof(line)) != 1) return false;
        /* The token itself may contain spaces, including trailing spaces. */
        char *separator = strrchr(line, ' ');
        SpecialToken *special = &tok->special_tokens[i];
        if (!separator || separator == line || !parse_number(separator + 1, &special->idx))
            return false;
        size_t len = (size_t)(separator - line);
        if (len >= sizeof(special->token)) return false;
        memcpy(special->token, line, len);
        special->token[len] = '\0';
        tok->num_special_tokens++;
    }

    int status;
    while ((status = read_line(file, line, sizeof(line))) == 1) {
        /* Only larger pretrained models need more than the training limit. */
        if (tok->num_merges == tok->merges_capacity) {
            if (tok->num_merges >= MAX_MODEL_MERGES) return false;
            MergeEntry *larger = realloc(tok->merges, MAX_MODEL_MERGES * sizeof(*larger));
            if (!larger) return false;
            tok->merges = larger;
            tok->merges_capacity = MAX_MODEL_MERGES;
        }
        char *separator = strchr(line, ' ');
        if (!separator) return false;
        *separator = '\0';
        MergeEntry *merge = &tok->merges[tok->num_merges];
        if (!parse_number(line, &merge->pair.first) ||
            !parse_number(separator + 1, &merge->pair.second))
            return false;
        merge->idx = 256 + (int)tok->num_merges;
        tok->num_merges++;
    }
    return status == 0;
}

bool tokenizer_load(Tokenizer *tok, const char *model_file) {
    if (!tok || !model_file) return false;
    FILE *file = fopen(model_file, "rb");
    if (!file) return false;

    /* Validate and build the entire replacement before touching the caller. */
    Tokenizer *next = tokenizer_create();
    bool ok = next && read_model(file, next);
    if (fclose(file) != 0) ok = false;
    if (ok) ok = tokenizer_build_vocab(next);
    if (ok) tokenizer_swap(tok, next);
    tokenizer_destroy(next);
    return ok;
}

static bool write_model(FILE *file, const Tokenizer *tok) {
    if (fprintf(file, "minbpe v1\n%s\n%zu\n", tok->pattern, tok->num_special_tokens) < 0)
        return false;
    for (size_t i = 0; i < tok->num_special_tokens; i++) {
        const SpecialToken *special = &tok->special_tokens[i];
        if (fprintf(file, "%s %d\n", special->token, special->idx) < 0) return false;
    }
    for (size_t i = 0; i < tok->num_merges; i++) {
        TokenPair pair = tok->merges[i].pair;
        if (fprintf(file, "%d %d\n", pair.first, pair.second) < 0) return false;
    }
    return true;
}

static bool write_token(FILE *file, const VocabEntry *entry, char *buf, size_t size) {
    render_token(entry->bytes, entry->length, buf, size);
    return fprintf(file, "[%s]", buf) >= 0;
}

static bool write_vocab(FILE *file, const Tokenizer *tok) {
    /* Each byte can expand to a six-character escape. Reuse one buffer. */
    size_t longest = 0;
    for (size_t i = 0; i < tok->vocab_size; i++) {
        if (tok->vocab[i].length > longest) longest = tok->vocab[i].length;
    }
    if (longest > (SIZE_MAX - 1) / 6) return false;
    size_t size = longest * 6 + 1;
    char *buf = malloc(size);
    if (!buf) return false;

    bool ok = true;
    for (size_t i = 0; ok && i < tok->vocab_size; i++) {
        if (i >= 256 && i < 256 + tok->num_merges) {
            TokenPair pair = tok->merges[i - 256].pair;
            ok = write_token(file, &tok->vocab[pair.first], buf, size) &&
                 write_token(file, &tok->vocab[pair.second], buf, size) &&
                 fputs(" -> ", file) != EOF;
        }
        ok = ok && write_token(file, &tok->vocab[i], buf, size) &&
             fprintf(file, " %d\n", tok->vocab[i].idx) >= 0;
    }
    free(buf);
    return ok;
}

static char *output_path(const char *prefix, const char *suffix) {
    size_t length = strlen(prefix);
    size_t extra = strlen(suffix) + 1;
    if (length > SIZE_MAX - extra) return NULL;
    char *path = malloc(length + extra);
    if (!path) return NULL;
    memcpy(path, prefix, length);
    memcpy(path + length, suffix, extra);
    return path;
}

/* Exclusive creation protects an existing file even if it appears mid-save. */
static FILE *create_output(const char *path) {
#ifdef _WIN32
    int fd = _open(path, _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY, 0666);
    if (fd < 0) return NULL;
    FILE *file = _fdopen(fd, "wb");
    if (!file) _close(fd);
#else
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) return NULL;
    FILE *file = fdopen(fd, "wb");
    if (!file) close(fd);
#endif
    if (!file) remove(path);
    return file;
}

static bool write_file(const Tokenizer *tok, const char *path, bool exclusive,
                       bool (*write_contents)(FILE *, const Tokenizer *)) {
    FILE *file = exclusive ? create_output(path) : fopen(path, "wb");
    if (!file) return false;
    bool ok = write_contents(file, tok);
    if (fclose(file)) ok = false;
    if (!ok && exclusive) remove(path);
    return ok;
}

static bool save(Tokenizer *tok, const char *file_prefix, bool exclusive) {
    if (!tok || !file_prefix || !*file_prefix) return false;
    /* The v1 format has no way to escape literal line breaks. */
    if (!memchr(tok->pattern, 0, sizeof(tok->pattern)) || strpbrk(tok->pattern, "\r\n")) return false;
    for (size_t i = 0; i < tok->num_special_tokens; i++) {
        const char *name = tok->special_tokens[i].token;
        if (!*name || strpbrk(name, "\r\n")) return false;
    }
    char *vocab = output_path(file_prefix, ".vocab");
    char *model = output_path(file_prefix, ".model");
    bool ok = vocab && model && write_file(tok, vocab, exclusive, write_vocab);
    if (ok) {
        ok = write_file(tok, model, exclusive, write_model);
        if (!ok && exclusive) remove(vocab);
    }
    free(vocab);
    free(model);
    return ok;
}

bool tokenizer_save(Tokenizer *tok, const char *file_prefix) {
    return save(tok, file_prefix, false);
}

bool tokenizer_save_new(Tokenizer *tok, const char *file_prefix) {
    return save(tok, file_prefix, true);
}

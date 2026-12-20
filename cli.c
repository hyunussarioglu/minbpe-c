/* Command line interface to the three tokenizers. */
#define _XOPEN_SOURCE 700
#include "minbpe/basic.h"
#include "minbpe/internal.h"
#include "minbpe/version.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

typedef enum { TRAIN, ENCODE, DECODE, COUNT } Command;

typedef struct {
    Command command;
    const char *input, *model, *prefix;
    EncodeMode mode;
    bool basic, force, lines;
    int size, count;
    char **args;
} Options;

static void usage(FILE *out) {
    fputs("Usage: minbpe train  [--type basic|regex] [--vocab-size N] [--output PREFIX]\n"
          "                     [--input FILE] [--force]\n"
          "       minbpe encode [--model MODEL] [--allowed-special none|none_raise|all]\n"
          "                     [--lines] [--input FILE | [--] TEXT]\n"
          "       minbpe count  [--model MODEL] [--allowed-special none|none_raise|all]\n"
          "                     [--lines] [--input FILE | [--] TEXT]\n"
          "       minbpe decode [--model MODEL] [--lines] [--input FILE | ID ...]\n"
          "       minbpe --help | --version\n\n"
          "Omit input or use --input - to read stdin. Use -- before text starting with '-'.\n"
          "Train writes PREFIX.model and PREFIX.vocab. Defaults are regex, 512, tokenizer.\n"
          "Use --force to replace existing files.\n"
          "MODEL is cl100k_base (default, alias gpt4), o200k_base, r50k_base (alias gpt2)\n"
          "or a .model file.\n"
          "MINBPE_MODEL_DIR overrides the directory containing the bundled model files.\n"
          "Encode prints decimal IDs. Special tokens are literal by default (none),\n"
          "rejected with none_raise or recognized with all. Count prints the number of IDs.\n"
          "With --lines, read one record per line from a file or stdin. LF and CRLF\n"
          "delimit records. Decode writes raw bytes and adds LF after each record in line mode.\n", out);
}

static bool help(const char *arg) {
    return !strcmp(arg, "--help") || !strcmp(arg, "-h");
}

static bool parse_options(Options *opt, int argc, char **argv) {
    if (!strcmp(argv[1], "train")) opt->command = TRAIN;
    else if (!strcmp(argv[1], "encode")) opt->command = ENCODE;
    else if (!strcmp(argv[1], "decode")) opt->command = DECODE;
    else if (!strcmp(argv[1], "count")) opt->command = COUNT;
    else return false;

    int i = 2;
    while (i < argc && argv[i][0] == '-') {
        const char *key = argv[i++];
        if (!strcmp(key, "--")) break;
        if (opt->command == TRAIN && !strcmp(key, "--force")) {
            opt->force = true;
            continue;
        }
        if (opt->command != TRAIN && !strcmp(key, "--lines")) {
            opt->lines = true;
            continue;
        }
        if (i == argc || !*argv[i] || !strncmp(argv[i], "--", 2)) return false;
        const char *value = argv[i++];
        if (!strcmp(key, "--input")) opt->input = value;
        else if (opt->command == TRAIN) {
            if (!strcmp(key, "--output")) opt->prefix = value;
            else if (!strcmp(key, "--type")) {
                if (strcmp(value, "basic") && strcmp(value, "regex")) return false;
                opt->basic = !strcmp(value, "basic");
            } else if (!strcmp(key, "--vocab-size")) {
                char *end;
                errno = 0;
                long n = strtol(value, &end, 10);
                if (!isdigit((unsigned char)*value) || errno || *end || n < 256 ||
                    n > 256 + MAX_MERGES) {
                    fprintf(stderr, "minbpe: vocabulary size must be 256 through %d\n",
                            256 + MAX_MERGES);
                    return false;
                }
                opt->size = (int)n;
            } else return false;
        } else if (!strcmp(key, "--model")) opt->model = value;
        else if ((opt->command == ENCODE || opt->command == COUNT) &&
                 !strcmp(key, "--allowed-special")) {
            opt->mode = regex_encode_mode(value);
            if (opt->mode == ENCODE_INVALID) return false;
        } else return false;
    }
    opt->args = argv + i;
    opt->count = argc - i;
    if (opt->lines || opt->input || opt->command == TRAIN) return !opt->count;
    return opt->command == DECODE || opt->count <= 1;
}

/* The CLI reads a complete C string. Pipes need not be seekable. */
static char *read_input(const char *path) {
    bool use_stdin = !path || !strcmp(path, "-");
    FILE *in = use_stdin ? stdin : fopen(path, "rb");
    if (!in) {
        perror(path);
        return NULL;
    }
    const char *error = "could not buffer input";
    size_t len = 0, capacity = 8192;
    char *data = malloc(capacity);
    while (data) {
        size_t n = fread(data + len, 1, capacity - 1 - len, in);
        if (ferror(in) || memchr(data + len, 0, n)) {
            error = ferror(in) ? "input read failed" : "input contains a NUL byte";
            free(data);
            data = NULL;
            break;
        }
        len += n;
        if (feof(in)) {
            data[len] = '\0';
            break;
        }
        if (len == capacity - 1) {
            char *next = capacity <= SIZE_MAX / 2 ? realloc(data, capacity * 2) : NULL;
            if (!next) free(data);
            data = next;
            capacity *= 2;
        }
    }
    if (!use_stdin) fclose(in);
    if (!data) fprintf(stderr, "minbpe: %s\n", error);
    return data;
}

static bool train(const Options *opt, const char *text) {
    BasicTokenizer *basic = NULL;
    RegexTokenizer *regex = NULL;
    Tokenizer *base = NULL;
    if (opt->basic) {
        basic = basic_tokenizer_create();
        if (basic_tokenizer_train(basic, text, opt->size, false)) base = &basic->base;
    } else {
        regex = regex_tokenizer_create(NULL);
        if (regex_tokenizer_train(regex, text, opt->size, false)) base = &regex->base;
    }
    bool ok = false;
    if (!base) fprintf(stderr, "minbpe: training failed\n");
    else {
        ok = opt->force ? tokenizer_save(base, opt->prefix) :
                          tokenizer_save_new(base, opt->prefix);
        if (!ok)
            fprintf(stderr, "minbpe: cannot save '%s.model' and '%s.vocab'%s\n",
                    opt->prefix, opt->prefix,
                    opt->force ? "" : " (use --force to replace existing files)");
    }
    basic_tokenizer_destroy(basic);
    regex_tokenizer_destroy(regex);
    return ok;
}

static bool encode(RegexTokenizer *tok, const int *shuffle, const char *text,
                   const Options *opt) {
    size_t n;
    bool split = tok->base.pattern[0] || tok->base.num_special_tokens;
    EncodeSpec spec = {&tok->base, shuffle, split ? opt->mode : ENCODE_BYTES};
    int *ids;
    MinbpeStatus status = minbpe_encode_text(spec, text, strlen(text), &ids, &n);
    if (status != MINBPE_OK) {
        fprintf(stderr, "minbpe: %s\n", minbpe_status_string(status));
        return false;
    }
    bool ok = true;
    if (opt->command == COUNT) {
        ok = printf("%zu\n", n) >= 0;
    } else {
        for (size_t i = 0; ok && i < n; i++)
            ok = printf("%s%d", i ? " " : "", ids[i]) >= 0;
        if (ok) ok = putchar('\n') != EOF;
    }
    free(ids);
    return ok;
}

static bool decode(Tokenizer *base, const int *inverse, const Options *opt, const char *text) {
    int *ids = NULL;
    size_t n = 0, capacity = 0;
    for (int i = 0; i < (opt->count ? opt->count : 1); i++) {
        const char *p = opt->count ? opt->args[i] : text;
        while (*p) {
            if (isspace((unsigned char)*p)) {
                p++;
                continue;
            }
            char *end;
            errno = 0;
            long id = strtol(p, &end, 10);
            if (!isdigit((unsigned char)*p) || errno || id > INT_MAX ||
                (*end && !isspace((unsigned char)*end))) {
                fprintf(stderr, "minbpe: expected whitespace-separated decimal token IDs\n");
                free(ids);
                return false;
            }
            if (n == capacity) {
                size_t next = capacity ? 2 * capacity : 128;
                int *more = next > capacity && next <= SIZE_MAX / sizeof(int) ?
                            realloc(ids, next * sizeof(int)) : NULL;
                if (!more) {
                    fprintf(stderr, "minbpe: too many token IDs\n");
                    free(ids);
                    return false;
                }
                ids = more;
                capacity = next;
            }
            ids[n++] = (int)id;
            p = end;
        }
    }
    size_t len;
    char *bytes;
    MinbpeStatus status = decode_ids(base, ids, n, inverse, &bytes, &len);
    free(ids);
    if (status != MINBPE_OK) {
        fprintf(stderr, "minbpe: %s\n", minbpe_status_string(status));
        return false;
    }
    bool ok = fwrite(bytes, 1, len, stdout) == len;
    free(bytes);
    return ok;
}

static bool process_record(RegexTokenizer *tok, const int *shuffle, const int *inverse,
                           const Options *opt, const char *text) {
    if (opt->command != DECODE) return encode(tok, shuffle, text, opt);
    return decode(&tok->base, inverse, opt, text) &&
           (!opt->lines || putchar('\n') != EOF);
}

static bool process_lines(RegexTokenizer *tok, const int *shuffle, const int *inverse,
                          const Options *opt) {
    bool use_stdin = !opt->input || !strcmp(opt->input, "-");
    FILE *in = use_stdin ? stdin : fopen(opt->input, "rb");
    if (!in) {
        perror(opt->input);
        return false;
    }

    size_t len = 0, capacity = 256, line = 1;
    char *text = malloc(capacity);
    bool ok = text != NULL;
    if (!ok) fprintf(stderr, "minbpe: could not buffer input\n");
    while (ok) {
        int c = fgetc(in);
        if (c == EOF && ferror(in)) {
            fprintf(stderr, "minbpe: input read failed\n");
            ok = false;
            break;
        }
        if (c == EOF && !len) break;
        if (c == '\n' || c == EOF) {
            if (c == '\n' && len && text[len - 1] == '\r') len--;
            text[len] = '\0';
            ok = process_record(tok, shuffle, inverse, opt, text);
            if (c == EOF) break;
            len = 0;
            if (ok) line++;
            continue;
        }
        if (!c) {
            fprintf(stderr, "minbpe: input contains a NUL byte\n");
            ok = false;
            break;
        }
        if (len == capacity - 1) {
            char *larger = capacity <= SIZE_MAX / 2 ? realloc(text, capacity * 2) : NULL;
            if (!larger) {
                fprintf(stderr, "minbpe: could not buffer input\n");
                ok = false;
                break;
            }
            text = larger;
            capacity *= 2;
        }
        text[len++] = (char)c;
    }
    if (!ok) fprintf(stderr, "minbpe: failed on input line %zu\n", line);
    free(text);
    if (!use_stdin) fclose(in);
    return ok;
}

/* Resolve the installed share directory or the checkout relative to the binary,
 * even when it is invoked through PATH from a different directory. */
static char *model_path(const char *path, size_t n, const char *dir, const char *file) {
    size_t middle = strlen(dir), end = strlen(file) + 1;
    if (n > SIZE_MAX - middle || n + middle > SIZE_MAX - end) return NULL;
    char *result = malloc(n + middle + end);
    if (result) {
        memcpy(result, path, n);
        memcpy(result + n, dir, middle);
        memcpy(result + n + middle, file, end);
    }
    return result;
}

static char *bundled_model(const char *argv0, const char *name) {
    const char *dir = getenv("MINBPE_MODEL_DIR");
    if (dir && *dir) return model_path(dir, strlen(dir), "/", name);
    const char *exe = argv0;
#if defined(__linux__)
    char buffer[PATH_MAX];
    if (realpath("/proc/self/exe", buffer)) exe = buffer;
#elif defined(__APPLE__)
    char buffer[PATH_MAX];
    uint32_t size = sizeof(buffer);
    if (!_NSGetExecutablePath(buffer, &size)) exe = buffer;
#elif defined(_WIN32)
    char buffer[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, buffer, MAX_PATH);
    if (n && n < MAX_PATH) {
        for (DWORD i = 0; i < n; i++) if (buffer[i] == '\\') buffer[i] = '/';
        exe = buffer;
    }
#endif
    const char *slash = strrchr(exe, '/');
    if (!slash) return NULL;
    size_t len = (size_t)(slash - exe);
    char *path = model_path(exe, len, "/../share/minbpe/", name);
    FILE *file = path ? fopen(path, "rb") : NULL;
    if (file) {
        fclose(file);
        return path;
    }
    free(path);
    return model_path(exe, len, "/../models/", name);
}

static bool run_model(const Options *opt, const char *text, const char *argv0) {
    static const struct {
        const char *name, *alias, *file;
        ModelKind kind;
    } models[] = {
        {"cl100k_base", "gpt4", "gpt4.model", MODEL_CL100K},
        {"o200k_base", NULL, "o200k_base.model", MODEL_O200K},
        {"r50k_base", "gpt2", "r50k_base.model", MODEL_R50K},
    };
    ModelKind requested = MODEL_CUSTOM;
    char *path = NULL;
    for (size_t i = 0; i < sizeof(models) / sizeof(*models); i++) {
        if (!strcmp(opt->model, models[i].name) ||
            (models[i].alias && !strcmp(opt->model, models[i].alias))) {
            requested = models[i].kind;
            path = bundled_model(argv0, models[i].file);
            break;
        }
    }
    bool bundled = requested != MODEL_CUSTOM;
    const char *model = bundled ? path : opt->model;
    /* Load directly so only the model's own split pattern is compiled. */
    RegexTokenizer tok = {0};
    bool ok = model && tokenizer_load(&tok.base, model);
    int shuffle[256], inverse[256];
    ModelKind kind = ok ? pretrained_kind(&tok.base) : MODEL_CUSTOM;
    if (kind == MODEL_INVALID || (bundled && kind != requested)) ok = false;
    bool shuffled = bundled || kind != MODEL_CUSTOM;
    if (ok && shuffled) {
        size_t len = strlen(model);
        if (len >= 6 && !strcmp(model + len - 6, ".model")) len -= 6;
        char *table = model_path(model, len, "", ".byteshuffle");
        ok = table && pretrained_read_shuffle(table, shuffle, inverse);
        free(table);
    }
    if (!ok) {
        fprintf(stderr, "minbpe: cannot load '%s'%s\n", model ? model : opt->model,
                shuffled ? " and its .byteshuffle table (check MINBPE_MODEL_DIR)" : "");
    } else if (opt->lines) {
        ok = process_lines(&tok, shuffled ? shuffle : NULL, shuffled ? inverse : NULL, opt);
    } else {
        ok = process_record(&tok, shuffled ? shuffle : NULL, shuffled ? inverse : NULL, opt, text);
    }
    free(path);
    tokenizer_clear(&tok.base);
    return ok;
}

int main(int argc, char **argv) {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    if (argc == 2 && !strcmp(argv[1], "--version")) {
        puts("minbpe " MINBPE_VERSION);
        return 0;
    }
    if ((argc == 2 && help(argv[1])) ||
        (argc == 3 && help(argv[2]) && (!strcmp(argv[1], "train") ||
         !strcmp(argv[1], "encode") || !strcmp(argv[1], "decode") ||
         !strcmp(argv[1], "count")))) {
        usage(stdout);
        return 0;
    }
    Options opt = {.model = "gpt4", .mode = ENCODE_ORDINARY, .prefix = "tokenizer", .size = 512};
    if (argc < 2 || !parse_options(&opt, argc, argv)) {
        fprintf(stderr, "minbpe: invalid command or arguments\n");
        usage(stderr);
        return 2;
    }
    bool buffer_input = !opt.lines && !opt.count;
    char *input = buffer_input ? read_input(opt.input) : NULL;
    if (buffer_input && !input) return 1;
    const char *text = opt.count ? opt.args[0] : input;
    bool ok = opt.command == TRAIN ? train(&opt, text) : run_model(&opt, text, argv[0]);
    free(input);
    if (fflush(stdout) || ferror(stdout)) {
        fprintf(stderr, "minbpe: could not write output\n");
        return 1;
    }
    return ok ? 0 : 1;
}

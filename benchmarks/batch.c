/* Compare native C calls with all results retained until the end of a batch. */
#define _POSIX_C_SOURCE 200809L
#include "minbpe/gpt4.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define ROWS 10000
#define RUNS 7
#define TEXT(s) {s, sizeof(s) - 1}
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static double now_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts)) {
        perror("clock_gettime");
        exit(EXIT_FAILURE);
    }
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static int compare(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static bool measure(const GPT4Tokenizer *tok, const char *name, const char *mode,
                    const MinbpeText *samples, size_t count) {
    static MinbpeText rows[ROWS];
    static int *ids[ROWS];
    static size_t lengths[ROWS];
    for (size_t i = 0; i < ROWS; i++) rows[i] = samples[i % count];

    double scalar_ms[RUNS], batch_ms[RUNS];
    size_t total = 0;
    for (int run = 0; run <= RUNS; run++) {
        MinbpeBatch batch = {0};
        MinbpeStatus status = MINBPE_OK;
        /* Alternate the order. Discard the first pair of timings. */
        for (int pass = 0; pass < 2 && status == MINBPE_OK; pass++) {
            double start = now_ms();
            if ((run + pass) % 2 == 0) {
                for (size_t i = 0; i < ROWS; i++) {
                    status = gpt4_tokenizer_encode_n(tok, rows[i].data, rows[i].len,
                                                     mode, &ids[i], &lengths[i]);
                    if (status != MINBPE_OK) break;
                }
                if (run) scalar_ms[run - 1] = now_ms() - start;
            } else {
                status = gpt4_tokenizer_encode_batch(tok, rows, ROWS, mode, &batch, NULL);
                if (run) batch_ms[run - 1] = now_ms() - start;
            }
        }

        bool ok = status == MINBPE_OK && batch.count == ROWS && batch.ids && batch.offsets &&
                  batch.offsets[0] == 0;
        if (!ok) fprintf(stderr, "%s: invalid result (%s)\n", name, minbpe_status_string(status));
        total = 0;
        for (size_t i = 0; i < ROWS; i++) {
            if (ok && (!ids[i] || batch.offsets[i + 1] != total + lengths[i] ||
                       memcmp(batch.ids + total, ids[i], lengths[i] * sizeof(int)))) {
                fprintf(stderr, "%s: scalar and batch differ at row %zu\n", name, i);
                ok = false;
            }
            total += lengths[i];
            free(ids[i]);
            ids[i] = NULL;
        }
        minbpe_batch_free(&batch);
        if (!ok) return false;
    }
    qsort(scalar_ms, RUNS, sizeof(double), compare);
    qsort(batch_ms, RUNS, sizeof(double), compare);
    double scalar = scalar_ms[RUNS / 2], batch = batch_ms[RUNS / 2];
    printf("%s\t%d\t%zu\t%.3f\t%.3f\t%.0f\n", name, ROWS, total, scalar, batch,
           ROWS * 1000.0 / batch);
    return true;
}

int main(void) {
    const MinbpeText prompt[] = {TEXT("Summarize this article in three sentences.")};
    const MinbpeText mixed[] = {
        TEXT(""), TEXT("hello world"), TEXT("ab\0cd"), TEXT("你好，世界！ 👋🏽"),
        TEXT("İstanbul'da yağmur yağıyor."), TEXT("<|endoftext|>"),
        TEXT("if (n > 0) return n - 1;\n"), TEXT("{\"id\":12345,\"active\":true}")
    };
    GPT4Tokenizer *tok = gpt4_tokenizer_create();
    if (!tok || !gpt4_tokenizer_load(tok, "models/gpt4.model", "models/gpt4.byteshuffle")) {
        fprintf(stderr, "Failed to load the bundled GPT-4 tokenizer\n");
        gpt4_tokenizer_destroy(tok);
        return 1;
    }
    puts("case\trows\ttokens\tscalar_ms\tbatch_ms\tbatch_rows/s");
    bool ok = measure(tok, "prompt", "none", prompt, COUNT(prompt)) &&
              measure(tok, "mixed", "all", mixed, COUNT(mixed));
    gpt4_tokenizer_destroy(tok);
    return !ok;
}

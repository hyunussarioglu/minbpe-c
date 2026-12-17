/* Run one trainer per process. On Linux ru_maxrss is the peak RSS in KiB. */
#include "minbpe/basic.h"
#include "minbpe/regex.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>

int main(int argc, char **argv) {
    if (argc != 2 || (strcmp(argv[1], "basic") && strcmp(argv[1], "regex"))) {
        fprintf(stderr, "Usage: %s basic|regex\n", argv[0]);
        return 1;
    }
    /* Use enough data for training memory to dominate process startup. */
    const size_t copies = 16;
    char *article = read_file("tests/taylorswift.txt");
    if (!article) return 1;
    size_t len = strlen(article);
    char *text = len <= (SIZE_MAX - 1) / copies ? malloc(len * copies + 1) : NULL;
    if (!text) {
        free(article);
        return 1;
    }
    for (size_t i = 0; i < copies; i++) memcpy(text + i * len, article, len);
    text[copies * len] = '\0';
    free(article);

    bool ok;
    if (!strcmp(argv[1], "basic")) {
        BasicTokenizer *tok = basic_tokenizer_create();
        ok = tok && basic_tokenizer_train(tok, text, 512, false);
        basic_tokenizer_destroy(tok);
    } else {
        RegexTokenizer *tok = regex_tokenizer_create(NULL);
        ok = tok && regex_tokenizer_train(tok, text, 512, false);
        regex_tokenizer_destroy(tok);
    }
    free(text);
    struct rusage usage;
    if (!ok || getrusage(RUSAGE_SELF, &usage) != 0) {
        fprintf(stderr, "Could not measure training memory\n");
        return 1;
    }
    printf("%s, %zu input bytes, vocab 512, peak RSS %.2f MiB\n",
           argv[1], copies * len, (double)usage.ru_maxrss / 1024.0);
    return 0;
}

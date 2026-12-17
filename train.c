/*
Train our Tokenizers on some data, just to see them in action.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/types.h>
#include "minbpe/basic.h"
#include "minbpe/regex.h"
#include "minbpe/base.h"

int main(void) {
    // open some text and train a vocab of 512 tokens
    char *text = read_file("tests/taylorswift.txt");
    if (!text) {
        fprintf(stderr, "Error: Could not read training file.\n");
        fprintf(stderr, "Please create tests/taylorswift.txt with training data.\n");
        return 1;
    }

    // create a directory for models, so we don't pollute the current directory
    #ifdef _WIN32
        mkdir("models");
    #else
        mkdir("models", 0755);
    #endif

    clock_t t0 = clock();

    BasicTokenizer *basic_tok = basic_tokenizer_create();
    RegexTokenizer *regex_tok = regex_tokenizer_create(NULL);
    bool ok = basic_tok && regex_tok &&
              basic_tokenizer_train(basic_tok, text, 512, true) &&
              tokenizer_save(&basic_tok->base, "models/basic") &&
              regex_tokenizer_train(regex_tok, text, 512, true) &&
              tokenizer_save(&regex_tok->base, "models/regex");

    if (ok) {
        printf("Training took %.2f seconds\n", (double)(clock() - t0) / CLOCKS_PER_SEC);
    } else {
        fprintf(stderr, "Failed to train or save the tokenizers.\n");
    }
    basic_tokenizer_destroy(basic_tok);
    regex_tokenizer_destroy(regex_tok);
    free(text);
    return ok ? 0 : 1;
}

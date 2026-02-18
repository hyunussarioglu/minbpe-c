/*
Train our Tokenizers on some data, just to see them in action.
The whole thing runs in ~5 seconds on my laptop.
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

    // construct the Tokenizer object and kick off verbose training
    BasicTokenizer *basic_tok = basic_tokenizer_create();
    basic_tokenizer_train(basic_tok, text, 512, true);
    // writes two files in the models directory: name.model, and name.vocab
    tokenizer_save(&basic_tok->base, "models/basic");

    RegexTokenizer *regex_tok = regex_tokenizer_create(NULL);
    regex_tokenizer_train(regex_tok, text, 512, true);
    tokenizer_save(&regex_tok->base, "models/regex");

    clock_t t1 = clock();

    printf("Training took %.2f seconds\n", ((double)(t1 - t0)) / CLOCKS_PER_SEC);

    basic_tokenizer_destroy(basic_tok);
    regex_tokenizer_destroy(regex_tok);
    free(text);

    return 0;
}

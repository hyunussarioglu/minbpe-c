#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <stdbool.h>
#include "minbpe/basic.h"
#include "minbpe/regex.h"
#include "minbpe/gpt4.h"
#include "minbpe/base.h"

/* Test framework */
#define TEST_PASSED 0
#define TEST_FAILED 1

typedef int (*test_func)(void);

typedef struct {
    const char *name;
    test_func func;
} test_case;

int tests_run = 0;
int tests_passed = 0;
int tests_failed = 0;

/* Assertion helpers */
#define ASSERT(condition, message) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "ASSERTION FAILED: %s at %s:%d\n", message, __FILE__, __LINE__); \
            return TEST_FAILED; \
        } \
    } while(0)

#define ASSERT_STR_EQUAL(actual, expected, message) \
    do { \
        if (strcmp(actual, expected) != 0) { \
            fprintf(stderr, "STRING ASSERTION FAILED: %s\n", message); \
            fprintf(stderr, "  Expected: '%s'\n", expected); \
            fprintf(stderr, "  Actual:   '%s'\n", actual); \
            return TEST_FAILED; \
        } \
    } while(0)

#define ASSERT_INT_ARRAY_EQUAL(actual, actual_len, expected, expected_len, message) \
    do { \
        if (actual_len != expected_len) { \
            fprintf(stderr, "ARRAY LENGTH ASSERTION FAILED: %s\n", message); \
            fprintf(stderr, "  Expected length: %zu\n", expected_len); \
            fprintf(stderr, "  Actual length:   %zu\n", actual_len); \
            return TEST_FAILED; \
        } \
        for (size_t i = 0; i < actual_len; i++) { \
            if (actual[i] != expected[i]) { \
                fprintf(stderr, "ARRAY ASSERTION FAILED: %s at index %zu\n", message, i); \
                fprintf(stderr, "  Expected: %d\n", expected[i]); \
                fprintf(stderr, "  Actual:   %d\n", actual[i]); \
                return TEST_FAILED; \
            } \
        } \
    } while(0)

/*
-----------------------------------------------------------------------------
common test data
*/

// a few strings to test the tokenizers on
const char* test_strings[] = {
    "", // empty string
    "?", // single character
    "hello world!!!? (안녕하세요!) lol123 😉", // fun small string
    "FILE:taylorswift.txt", // FILE: is handled as a special string in unpack()
};

char* unpack(const char* text) {
    if (strncmp(text, "FILE:", 5) == 0) {
        const char* dirname = "tests/";
        char taylorswift_file[256];
        snprintf(taylorswift_file, sizeof(taylorswift_file), "%s%s", dirname, text + 5);
        char* contents = read_file(taylorswift_file);
        if (!contents) {
            return NULL;
        }
        return contents;
    } else {
        return strdup(text);
    }
}

const size_t num_test_strings = sizeof(test_strings) / sizeof(test_strings[0]);

const char* specials_string =
"<|endoftext|>Hello world this is one document\n"
"<|endoftext|>And this is another document\n"
"<|endoftext|><|fim_prefix|>And this one has<|fim_suffix|> tokens.<|fim_middle|> FIM\n"
"<|endoftext|>Last document!!! 👋<|endofprompt|>";

const char* special_token_strings[] = {
    "<|endoftext|>",
    "<|fim_prefix|>",
    "<|fim_middle|>",
    "<|fim_suffix|>",
    "<|endofprompt|>"
};

const int special_token_indices[] = {
    100257,
    100258,
    100259,
    100260,
    100276
};

const size_t num_special_tokens = sizeof(special_token_strings) / sizeof(special_token_strings[0]);

const char* llama_text =
"<|endoftext|>The llama (/ˈlɑːmə/; Spanish pronunciation: [ˈʎama] or [ˈʝama]) (Lama glama) is a domesticated South American camelid, widely used as a meat and pack animal by Andean cultures since the pre-Columbian era.\n"
"Llamas are social animals and live with others as a herd. Their wool is soft and contains only a small amount of lanolin.[2] Llamas can learn simple tasks after a few repetitions. When using a pack, they can carry about 25 to 30% of their body weight for 8 to 13 km (5–8 miles).[3] The name llama (in the past also spelled \"lama\" or \"glama\") was adopted by European settlers from native Peruvians.[4]\n"
"The ancestors of llamas are thought to have originated from the Great Plains of North America about 40 million years ago, and subsequently migrated to South America about three million years ago during the Great American Interchange. By the end of the last ice age (10,000–12,000 years ago), camelids were extinct in North America.[3] As of 2007, there were over seven million llamas and alpacas in South America and over 158,000 llamas and 100,000 alpacas, descended from progenitors imported late in the 20th century, in the United States and Canada.[5]\n"
"<|fim_prefix|>In Aymara mythology, llamas are important beings. The Heavenly Llama is said to drink water from the ocean and urinates as it rains.[6] According to Aymara eschatology,<|fim_suffix|> where they come from at the end of time.[6]<|fim_middle|> llamas will return to the water springs and ponds<|endofprompt|>";

/*
-----------------------------------------------------------------------------
tests
*/

// test encode/decode identity for a few different strings
int test_encode_decode_identity_basic() {
    BasicTokenizer* tokenizer = basic_tokenizer_create();
    ASSERT(tokenizer != NULL, "Failed to create BasicTokenizer");

    for (size_t i = 0; i < num_test_strings; i++) {
        char* text = unpack(test_strings[i]);
        ASSERT(text != NULL, "Failed to unpack text");

        size_t ids_len;
        int* ids = basic_tokenizer_encode(tokenizer, text, &ids_len);
        ASSERT(ids != NULL, "Failed to encode text");

        char* decoded = basic_tokenizer_decode(tokenizer, ids, ids_len);
        ASSERT(decoded != NULL, "Failed to decode text");

        ASSERT_STR_EQUAL(text, decoded, "Encode/decode identity failed for BasicTokenizer");

        free(text);
        free(ids);
        free(decoded);
    }

    basic_tokenizer_destroy(tokenizer);
    return TEST_PASSED;
}

int test_encode_decode_identity_regex() {
    RegexTokenizer* tokenizer = regex_tokenizer_create(NULL); // Use default GPT-4 pattern
    ASSERT(tokenizer != NULL, "Failed to create RegexTokenizer");

    for (size_t i = 0; i < num_test_strings; i++) {
        char* text = unpack(test_strings[i]);
        ASSERT(text != NULL, "Failed to unpack text");

        size_t ids_len;
        int* ids = regex_tokenizer_encode(tokenizer, text, "none", &ids_len);
        ASSERT(ids != NULL, "Failed to encode text");

        char* decoded = regex_tokenizer_decode(tokenizer, ids, ids_len);
        ASSERT(decoded != NULL, "Failed to decode text");

        ASSERT_STR_EQUAL(text, decoded, "Encode/decode identity failed for RegexTokenizer");

        free(text);
        free(ids);
        free(decoded);
    }

    regex_tokenizer_destroy(tokenizer);
    return TEST_PASSED;
}

int test_encode_decode_identity_gpt4() {
    /* GPT-4 tokenizer is pretrained-only: we must load its model + shuffle. */
    GPT4Tokenizer* tokenizer = gpt4_tokenizer_create();
    ASSERT(tokenizer != NULL, "Failed to create GPT4Tokenizer");

    /* These files must be generated separately using a Python helper that
     * exports cl100k_base merges and byte shuffle in minbpe format.
     */
    bool ok = gpt4_tokenizer_load(tokenizer,
                                  "models/gpt4.model",
                                  "models/gpt4.byteshuffle");
    ASSERT(ok, "Failed to load GPT-4 tokenizer model/byteshuffle (models/gpt4.*)");

    for (size_t i = 0; i < num_test_strings; i++) {
        char* text = unpack(test_strings[i]);
        ASSERT(text != NULL, "Failed to unpack text");

        size_t ids_len;
        /* For encode/decode identity we do not use special tokens. */
        int* ids = gpt4_tokenizer_encode(tokenizer, text, "none", &ids_len);
        ASSERT(ids != NULL, "Failed to encode text with GPT4Tokenizer");

        char* decoded = gpt4_tokenizer_decode(tokenizer, ids, ids_len);
        ASSERT(decoded != NULL, "Failed to decode text with GPT4Tokenizer");

        ASSERT_STR_EQUAL(text, decoded, "Encode/decode identity failed for GPT4Tokenizer");

        free(text);
        free(ids);
        free(decoded);
    }

    gpt4_tokenizer_destroy(tokenizer);
    return TEST_PASSED;
}

// reference test to add more tests in the future
int test_wikipedia_example_basic() {
    /*
    Quick unit test, following along the Wikipedia example:
    https://en.wikipedia.org/wiki/Byte_pair_encoding

    According to Wikipedia, running bpe on the input string:
    "aaabdaaabac"

    for 3 merges will result in string:
    "XdXac"

    where:
    X=ZY
    Y=ab
    Z=aa

    Keep in mind that for us a=97, b=98, c=99, d=100 (ASCII values)
    so Z will be 256, Y will be 257, X will be 258.

    So we expect the output list of ids to be [258, 100, 258, 97, 99]
    */
    BasicTokenizer* tokenizer = basic_tokenizer_create();
    ASSERT(tokenizer != NULL, "Failed to create BasicTokenizer");

    const char* text = "aaabdaaabac";
    basic_tokenizer_train(tokenizer, text, 256 + 3, false);

    size_t ids_len;
    int* ids = basic_tokenizer_encode(tokenizer, text, &ids_len);
    ASSERT(ids != NULL, "Failed to encode text");

    int expected_ids[] = {258, 100, 258, 97, 99};
    size_t expected_len = sizeof(expected_ids) / sizeof(expected_ids[0]);

    ASSERT_INT_ARRAY_EQUAL(ids, ids_len, expected_ids, expected_len, "Wikipedia BPE example failed");

    char* decoded = basic_tokenizer_decode(tokenizer, ids, ids_len);
    ASSERT(decoded != NULL, "Failed to decode text");
    ASSERT_STR_EQUAL(text, decoded, "Roundtrip decode failed");

    free(ids);
    free(decoded);
    basic_tokenizer_destroy(tokenizer);
    return TEST_PASSED;
}

int test_wikipedia_example_regex() {
    RegexTokenizer* tokenizer = regex_tokenizer_create(NULL);
    ASSERT(tokenizer != NULL, "Failed to create RegexTokenizer");

    const char* text = "aaabdaaabac";
    regex_tokenizer_train(tokenizer, text, 256 + 3, false);

    size_t ids_len;
    int* ids = regex_tokenizer_encode(tokenizer, text, "none", &ids_len);
    ASSERT(ids != NULL, "Failed to encode text");

    int expected_ids[] = {258, 100, 258, 97, 99};
    size_t expected_len = sizeof(expected_ids) / sizeof(expected_ids[0]);

    ASSERT_INT_ARRAY_EQUAL(ids, ids_len, expected_ids, expected_len, "Wikipedia BPE example failed for RegexTokenizer");

    char* decoded = regex_tokenizer_decode(tokenizer, ids, ids_len);
    ASSERT(decoded != NULL, "Failed to decode text");
    ASSERT_STR_EQUAL(text, decoded, "Roundtrip decode failed");

    free(ids);
    free(decoded);
    regex_tokenizer_destroy(tokenizer);
    return TEST_PASSED;
}

int test_gpt4_special_tokens_handling() {
    /* Sanity-check that GPT-4 tokenizer:
     *  - can encode text containing special tokens with allowed_special="all"
     *  - produces at least one of the known special token ids
     *
     * We do NOT compare to tiktoken here; instead we rely on the fact that
     * the GPT-4 model files were exported from tiktoken's cl100k_base.
     */
    GPT4Tokenizer* tokenizer = gpt4_tokenizer_create();
    ASSERT(tokenizer != NULL, "Failed to create GPT4Tokenizer");

    bool ok = gpt4_tokenizer_load(tokenizer,
                                  "models/gpt4.model",
                                  "models/gpt4.byteshuffle");
    ASSERT(ok, "Failed to load GPT-4 tokenizer model/byteshuffle (models/gpt4.*)");

    size_t ids_len = 0;
    int* ids = gpt4_tokenizer_encode(tokenizer, specials_string, "all", &ids_len);
    ASSERT(ids != NULL, "Failed to encode specials_string with GPT4Tokenizer");
    ASSERT(ids_len > 0, "Expected non-empty id sequence for specials_string");

    /* Check that at least one known special token id appears. */
    bool found_special = false;
    for (size_t i = 0; i < ids_len; i++) {
        if (ids[i] == 100257 || ids[i] == 100258 ||
            ids[i] == 100259 || ids[i] == 100260 ||
            ids[i] == 100276) {
            found_special = true;
            break;
        }
    }
    ASSERT(found_special, "Expected at least one GPT-4 special token id in encoding");

    free(ids);
    gpt4_tokenizer_destroy(tokenizer);
    return TEST_PASSED;
}

int test_save_load() {
    // take a bit more complex piece of text and train the tokenizer, chosen at random
    RegexTokenizer* tokenizer = regex_tokenizer_create(NULL);
    ASSERT(tokenizer != NULL, "Failed to create RegexTokenizer");

    // Train the tokenizer
    regex_tokenizer_train(tokenizer, llama_text, 256 + 64, false);
    regex_tokenizer_register_special_tokens(tokenizer,
                                          (const char**)special_token_strings,
                                          special_token_indices,
                                          num_special_tokens);

    // Encode text
    size_t ids_len;
    int* original_ids = regex_tokenizer_encode(tokenizer, llama_text, "all", &ids_len);
    ASSERT(original_ids != NULL, "Failed to encode text");

    // Save tokenizer
    tokenizer_save((Tokenizer*)tokenizer, "test_tokenizer_tmp");

    // Create new tokenizer and load
    RegexTokenizer* loaded_tokenizer = regex_tokenizer_create(NULL);
    ASSERT(loaded_tokenizer != NULL, "Failed to create new tokenizer");
    tokenizer_load((Tokenizer*)loaded_tokenizer, "test_tokenizer_tmp.model");

    // Test decode(encode(x)) == x
    char* decoded = regex_tokenizer_decode(loaded_tokenizer, original_ids, ids_len);
    ASSERT(decoded != NULL, "Failed to decode with loaded tokenizer");
    ASSERT_STR_EQUAL(llama_text, decoded, "Loaded tokenizer decode failed");

    // Test encode(x) with loaded tokenizer
    size_t loaded_ids_len;
    int* loaded_ids = regex_tokenizer_encode(loaded_tokenizer, llama_text, "all", &loaded_ids_len);
    ASSERT(loaded_ids != NULL, "Failed to encode with loaded tokenizer");

    ASSERT_INT_ARRAY_EQUAL(original_ids, ids_len, loaded_ids, loaded_ids_len, "Loaded tokenizer encode failed");

    // Cleanup
    free(original_ids);
    free(loaded_ids);
    free(decoded);
    regex_tokenizer_destroy(tokenizer);
    regex_tokenizer_destroy(loaded_tokenizer);

    // delete the temporary files
    remove("test_tokenizer_tmp.model");
    remove("test_tokenizer_tmp.vocab");

    return TEST_PASSED;
}

int test_save_load_empty_specials() {
    RegexTokenizer* tokenizer = regex_tokenizer_create(NULL);
    ASSERT(tokenizer != NULL, "Failed to create RegexTokenizer");

    // Train the tokenizer (no special tokens)
    regex_tokenizer_train(tokenizer, llama_text, 256 + 64, false);

    // Encode text
    size_t ids_len;
    int* original_ids = regex_tokenizer_encode(tokenizer, llama_text, "none", &ids_len);
    ASSERT(original_ids != NULL, "Failed to encode text");

    // Save tokenizer
    tokenizer_save((Tokenizer*)tokenizer, "test_tokenizer_empty_tmp");

    // Create new tokenizer and load
    RegexTokenizer* loaded_tokenizer = regex_tokenizer_create(NULL);
    ASSERT(loaded_tokenizer != NULL, "Failed to create new tokenizer");
    tokenizer_load((Tokenizer*)loaded_tokenizer, "test_tokenizer_empty_tmp.model");

    // Test decode(encode(x)) == x
    char* decoded = regex_tokenizer_decode(loaded_tokenizer, original_ids, ids_len);
    ASSERT(decoded != NULL, "Failed to decode with loaded tokenizer");
    ASSERT_STR_EQUAL(llama_text, decoded, "Loaded tokenizer decode failed");

    // Cleanup
    free(original_ids);
    free(decoded);
    regex_tokenizer_destroy(tokenizer);
    regex_tokenizer_destroy(loaded_tokenizer);

    // Remove temporary files
    remove("test_tokenizer_empty_tmp.model");
    remove("test_tokenizer_empty_tmp.vocab");

    return TEST_PASSED;
}

/* Test runner */

test_case test_cases[] = {
    {"test_encode_decode_identity_basic", test_encode_decode_identity_basic},
    {"test_encode_decode_identity_regex", test_encode_decode_identity_regex},
    {"test_encode_decode_identity_gpt4",  test_encode_decode_identity_gpt4},
    {"test_wikipedia_example_basic", test_wikipedia_example_basic},
    {"test_wikipedia_example_regex",      test_wikipedia_example_regex},
    {"test_gpt4_special_tokens_handling", test_gpt4_special_tokens_handling},
    {"test_save_load", test_save_load},
    {"test_save_load_empty_specials", test_save_load_empty_specials},
};

const size_t num_test_cases = sizeof(test_cases) / sizeof(test_cases[0]);

int run_tests() {
    printf("Running minbpe tokenizer tests...\n\n");

    for (size_t i = 0; i < num_test_cases; i++) {
        printf("Running %s... ", test_cases[i].name);
        fflush(stdout);

        tests_run++;
        int result = test_cases[i].func();

        if (result == TEST_PASSED) {
            printf("PASSED\n");
            tests_passed++;
        } else {
            printf("FAILED\n");
            tests_failed++;
        }
    }

    printf("\n");
    printf("Tests run: %d\n", tests_run);
    printf("Tests passed: %d\n", tests_passed);
    printf("Tests failed: %d\n", tests_failed);

    return tests_failed == 0 ? 0 : 1;
}

int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;

    return run_tests();
}
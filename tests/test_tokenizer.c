#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include "minbpe/basic.h"
#include "minbpe/regex.h"
#include "minbpe/gpt4.h"
#include "minbpe/base.h"

/* Test framework */
#define TEST_PASSED 0
#define TEST_FAILED 1
#define ARRAY_SIZE(array) (sizeof(array) / sizeof((array)[0]))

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

#define ASSERT_STATUS(call, expected) \
    do { \
        MinbpeStatus status_ = (call); \
        if (status_ != (expected)) { \
            fprintf(stderr, "%s returned %s, expected %s at %s:%d\n", #call, \
                    minbpe_status_string(status_), #expected, __FILE__, __LINE__); \
            return TEST_FAILED; \
        } \
    } while (0)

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
        return read_file(taylorswift_file);
    } else {
        size_t length = strlen(text) + 1;
        char *copy = malloc(length);
        if (copy) memcpy(copy, text, length);
        return copy;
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
int test_encode_decode_identity_basic(void) {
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

int test_encode_decode_identity_regex(void) {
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

int test_encode_decode_identity_gpt4(void) {
    /* GPT-4 tokenizer is pretrained-only: we must load its model + shuffle. */
    GPT4Tokenizer* tokenizer = gpt4_tokenizer_create();
    ASSERT(tokenizer != NULL, "Failed to create GPT4Tokenizer");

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

int test_wikipedia_example_basic(void) {
    /* https://en.wikipedia.org/wiki/Byte_pair_encoding
     * First occurrence breaks the second-round tie in favor of (aa, a).
     * See ALGORITHM.md for all three rounds. */
    BasicTokenizer* tokenizer = basic_tokenizer_create();
    ASSERT(tokenizer != NULL, "Failed to create BasicTokenizer");

    const char* text = "aaabdaaabac";
    ASSERT(basic_tokenizer_train(tokenizer, text, 256 + 3, false), "Basic training failed");

    TokenPair pairs[] = {{97, 97}, {256, 97}, {257, 98}};
    ASSERT(tokenizer->base.num_merges == ARRAY_SIZE(pairs), "Expected three merges");
    for (size_t i = 0; i < ARRAY_SIZE(pairs); i++) {
        TokenPair actual = tokenizer->base.merges[i].pair;
        ASSERT(actual.first == pairs[i].first && actual.second == pairs[i].second,
               "Unexpected merge in Wikipedia example");
    }

    size_t ids_len;
    int* ids = basic_tokenizer_encode(tokenizer, text, &ids_len);
    ASSERT(ids != NULL, "Failed to encode text");

    int expected_ids[] = {258, 100, 258, 97, 99};
    size_t expected_len = ARRAY_SIZE(expected_ids);

    ASSERT_INT_ARRAY_EQUAL(ids, ids_len, expected_ids, expected_len, "Wikipedia BPE example failed");

    char* decoded = basic_tokenizer_decode(tokenizer, ids, ids_len);
    ASSERT(decoded != NULL, "Failed to decode text");
    ASSERT_STR_EQUAL(text, decoded, "Roundtrip decode failed");

    free(ids);
    free(decoded);
    basic_tokenizer_destroy(tokenizer);
    return TEST_PASSED;
}

int test_wikipedia_example_regex(void) {
    RegexTokenizer* tokenizer = regex_tokenizer_create(NULL);
    ASSERT(tokenizer != NULL, "Failed to create RegexTokenizer");

    const char* text = "aaabdaaabac";
    ASSERT(regex_tokenizer_train(tokenizer, text, 256 + 3, false), "Regex training failed");

    size_t ids_len;
    int* ids = regex_tokenizer_encode(tokenizer, text, "none", &ids_len);
    ASSERT(ids != NULL, "Failed to encode text");

    int expected_ids[] = {258, 100, 258, 97, 99};
    size_t expected_len = ARRAY_SIZE(expected_ids);

    ASSERT_INT_ARRAY_EQUAL(ids, ids_len, expected_ids, expected_len, "Wikipedia BPE example failed for RegexTokenizer");

    char* decoded = regex_tokenizer_decode(tokenizer, ids, ids_len);
    ASSERT(decoded != NULL, "Failed to decode text");
    ASSERT_STR_EQUAL(text, decoded, "Roundtrip decode failed");

    free(ids);
    free(decoded);
    regex_tokenizer_destroy(tokenizer);
    return TEST_PASSED;
}

int test_gpt4_reference_ids(void) {
    GPT4Tokenizer* tokenizer = gpt4_tokenizer_create();
    ASSERT(tokenizer != NULL, "Failed to create GPT4Tokenizer");

    bool ok = gpt4_tokenizer_load(tokenizer,
                                  "models/gpt4.model",
                                  "models/gpt4.byteshuffle");
    ASSERT(ok, "Failed to load GPT-4 tokenizer model/byteshuffle (models/gpt4.*)");

    /* Exact cl100k_base IDs from tiktoken, including all five special tokens. */
    const int ordinary[] = {15339, 4513, 12340, 30, 320, 31495, 230, 75265, 243, 92245, 16715, 57037};
    const int mixed[] = {
        100257, 9906, 1917, 420, 374, 832, 2246, 198,
        100257, 3112, 420, 374, 2500, 2246, 198,
        100257, 100258, 3112, 420, 832, 706, 100260, 11460, 13, 100259, 435, 1829, 198,
        100257, 5966, 2246, 12340, 62904, 233, 100276
    };
    const int literal[] = {27, 91, 8862, 728, 428, 91, 29};
    size_t n;
    int *ids = gpt4_tokenizer_encode(tokenizer, "hello123!!!? (안녕하세요!) 😉", "none", &n);
    ASSERT(ids, "Ordinary encoding failed");
    ASSERT_INT_ARRAY_EQUAL(ids, n, ordinary, ARRAY_SIZE(ordinary), "Ordinary token IDs differ");
    free(ids);

    const int whitespace[] = {87189, 254, 236, 0};
    ids = gpt4_tokenizer_encode(tokenizer, " \xE1\xA0\x8E!", "none", &n);
    ASSERT(ids, "Encoding U+180E failed");
    ASSERT_INT_ARRAY_EQUAL(ids, n, whitespace, ARRAY_SIZE(whitespace), "Incorrect whitespace class");
    free(ids);

    ids = gpt4_tokenizer_encode(tokenizer, specials_string, "all", &n);
    ASSERT(ids, "Mixed encoding failed");
    ASSERT_INT_ARRAY_EQUAL(ids, n, mixed, ARRAY_SIZE(mixed), "Mixed token IDs differ");
    char *decoded = gpt4_tokenizer_decode(tokenizer, ids, n);
    ASSERT(decoded, "Mixed decoding failed");
    ASSERT_STR_EQUAL(decoded, specials_string, "Mixed text and special tokens did not round-trip");
    free(decoded);
    free(ids);

    /* A dense whitespace run and a varied letter chunk separated by a
     * special token and a 3+1 digit split. */
    const char letters[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    char long_text[1024];
    snprintf(long_text, sizeof(long_text), "%513s<|endoftext|>1234%s%s%s%s%s",
             "", letters, letters, letters, letters, letters);
    const int runs[] = {58040, 58040, 58040, 5351, 39271, 100257, 4513, 19,
                        68612, 77002, 68612, 77002, 68612, 77002, 68612, 77002, 68612, 77002};
    ids = gpt4_tokenizer_encode(tokenizer, long_text, "all", &n);
    ASSERT(ids, "Long GPT-4 encoding failed");
    ASSERT_INT_ARRAY_EQUAL(ids, n, runs, ARRAY_SIZE(runs), "Incorrect IDs across chunk boundaries");
    free(ids);

    ids = gpt4_tokenizer_encode(tokenizer, "<|endoftext|>", "none", &n);
    ASSERT(ids, "Literal special-token encoding failed");
    ASSERT_INT_ARRAY_EQUAL(ids, n, literal, ARRAY_SIZE(literal), "Expected literal text");
    free(ids);
    ids = gpt4_tokenizer_encode(tokenizer, specials_string, "none_raise", &n);
    ASSERT(!ids && n == 0, "Expected rejection of disallowed special tokens");
    gpt4_tokenizer_destroy(tokenizer);
    return TEST_PASSED;
}

int test_save_load(void) {
    // take a bit more complex piece of text and train the tokenizer, chosen at random
    RegexTokenizer* tokenizer = regex_tokenizer_create(NULL);
    ASSERT(tokenizer != NULL, "Failed to create RegexTokenizer");

    // Train the tokenizer
    ASSERT(regex_tokenizer_train(tokenizer, llama_text, 256 + 64, false), "Training failed");
    ASSERT(regex_tokenizer_register_special_tokens(tokenizer, special_token_strings,
                                                   special_token_indices, num_special_tokens),
           "Special token registration failed");

    // Encode text
    size_t ids_len;
    int* original_ids = regex_tokenizer_encode(tokenizer, llama_text, "all", &ids_len);
    ASSERT(original_ids != NULL, "Failed to encode text");

    // Save tokenizer
    ASSERT(tokenizer_save(&tokenizer->base, "test_tokenizer_tmp"), "Save failed");

    // Create new tokenizer and load
    RegexTokenizer* loaded_tokenizer = regex_tokenizer_create(NULL);
    ASSERT(loaded_tokenizer != NULL, "Failed to create new tokenizer");
    ASSERT(tokenizer_load(&loaded_tokenizer->base, "test_tokenizer_tmp.model"), "Load failed");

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

int test_save_load_empty_specials(void) {
    RegexTokenizer* tokenizer = regex_tokenizer_create(NULL);
    ASSERT(tokenizer != NULL, "Failed to create RegexTokenizer");

    // Train the tokenizer (no special tokens)
    ASSERT(regex_tokenizer_train(tokenizer, llama_text, 256 + 64, false), "Training failed");

    // Encode text
    size_t ids_len;
    int* original_ids = regex_tokenizer_encode(tokenizer, llama_text, "none", &ids_len);
    ASSERT(original_ids != NULL, "Failed to encode text");

    // Save tokenizer
    ASSERT(tokenizer_save(&tokenizer->base, "test_tokenizer_empty_tmp"), "Save failed");

    // Create new tokenizer and load
    RegexTokenizer* loaded_tokenizer = regex_tokenizer_create(NULL);
    ASSERT(loaded_tokenizer != NULL, "Failed to create new tokenizer");
    ASSERT(tokenizer_load(&loaded_tokenizer->base, "test_tokenizer_empty_tmp.model"), "Load failed");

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

static int test_retraining(void) {
    BasicTokenizer *basic = basic_tokenizer_create();
    RegexTokenizer *regex = regex_tokenizer_create(NULL);
    ASSERT(basic && regex, "Failed to create tokenizers");
    ASSERT(basic_tokenizer_train(basic, "aa", 257, false), "Initial Basic training failed");
    ASSERT(regex_tokenizer_train(regex, "aa", 257, false), "Initial Regex training failed");
    ASSERT(basic_tokenizer_train(basic, "bb", 257, false), "Basic retraining failed");
    ASSERT(regex_tokenizer_train(regex, "bb", 257, false), "Regex retraining failed");
    ASSERT(!basic_tokenizer_train(basic, "cc", 255, false), "Accepted undersized vocabulary");
    ASSERT(!regex_tokenizer_train(regex, "cc", 257 + MAX_MERGES, false), "Accepted oversized vocabulary");

    /* A stale "aa" merge would reuse ID 256, which now represents "bb". */
    const int expected[] = {'a', 'a', 256};
    size_t n;
    int *ids = basic_tokenizer_encode(basic, "aabb", &n);
    ASSERT(ids, "Basic encoding failed");
    ASSERT_INT_ARRAY_EQUAL(ids, n, expected, ARRAY_SIZE(expected), "Stale Basic merges");
    free(ids);
    ids = regex_tokenizer_encode(regex, "aabb", "none", &n);
    ASSERT(ids, "Regex encoding failed");
    ASSERT_INT_ARRAY_EQUAL(ids, n, expected, ARRAY_SIZE(expected), "Stale Regex merges");
    free(ids);

    ASSERT(basic_tokenizer_train(basic, "", 257, false), "Empty Basic training failed");
    ASSERT(regex_tokenizer_train(regex, "", 257, false), "Empty Regex training failed");
    ASSERT(basic->base.num_merges == 0 && basic->base.vocab_size == 256, "Basic reset failed");
    ASSERT(regex->base.num_merges == 0 && regex->base.vocab_size == 256, "Regex reset failed");
    basic_tokenizer_destroy(basic);
    regex_tokenizer_destroy(regex);
    return TEST_PASSED;
}

static int test_overlap_and_tie_breaking(void) {
    BasicTokenizer *tok = basic_tokenizer_create();
    ASSERT(tok, "Failed to create BasicTokenizer");
    /* After merging aa, (256, 256) is the first pair among four tied candidates. */
    ASSERT(basic_tokenizer_train(tok, "aaaaabc", 258, false), "Training failed");
    const int expected[] = {257, 'a', 'b', 'c'};
    size_t n;
    int *ids = basic_tokenizer_encode(tok, "aaaaabc", &n);
    ASSERT(ids, "Encoding failed");
    ASSERT_INT_ARRAY_EQUAL(ids, n, expected, ARRAY_SIZE(expected), "Incorrect overlap or tie handling");
    free(ids);
    basic_tokenizer_destroy(tok);
    return TEST_PASSED;
}

static int test_custom_pattern_and_spaced_token(void) {
    RegexTokenizer *tok = regex_tokenizer_create("[a-z]+");
    ASSERT(tok, "Failed to create RegexTokenizer");
    ASSERT(regex_tokenizer_train(tok, "-ab-cd!", 260, false), "Training failed");
    const char *tokens[] = {"<|a b|>"};
    const int special_ids[] = {500};
    ASSERT(regex_tokenizer_register_special_tokens(tok, tokens, special_ids, 1), "Registration failed");
    const char *empty[] = {""};
    const int other_ids[] = {501};
    ASSERT(!regex_tokenizer_register_special_tokens(tok, empty, other_ids, 1), "Accepted empty special token");
    ASSERT(tokenizer_save(&tok->base, "test_tokenizer_tmp_custom"), "Save failed");
    regex_tokenizer_destroy(tok);

    tok = regex_tokenizer_create(NULL);
    ASSERT(tok, "Failed to create RegexTokenizer");
    ASSERT(tokenizer_load(&tok->base, "test_tokenizer_tmp_custom.model"), "Load failed");
    remove("test_tokenizer_tmp_custom.model");
    remove("test_tokenizer_tmp_custom.vocab");
    const char *text = "-ab-cd!<|a b|>";
    const int expected[] = {'-', 256, '-', 257, '!', 500};
    size_t n;
    int *ids = regex_tokenizer_encode(tok, text, "all", &n);
    ASSERT(ids, "Custom encoding failed");
    ASSERT_INT_ARRAY_EQUAL(ids, n, expected, ARRAY_SIZE(expected), "Lost regex gaps or spaced token");
    char *decoded = regex_tokenizer_decode(tok, ids, n);
    ASSERT(decoded, "Custom decoding failed");
    ASSERT_STR_EQUAL(decoded, text, "Custom pattern did not round-trip");
    free(ids);
    free(decoded);
    regex_tokenizer_destroy(tok);
    return TEST_PASSED;
}

static bool check_model_load(Tokenizer *tok, const char *model, bool expected) {
    const char *path = "test_tokenizer_tmp_fixture.model";
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    int rc = fputs(model, f);
    bool ok = fclose(f) == 0 && rc >= 0 && tokenizer_load(tok, path) == expected;
    remove(path);
    return ok;
}

/* Both models know the "ab" merge. Only a regex boundary can prevent it. */
static bool encodes_ab(RegexTokenizer *tok, bool merged) {
    size_t n;
    int *ids = regex_tokenizer_encode(tok, "ab", "none", &n);
    bool ok = ids && (merged ? n == 1 && ids[0] == 256
                             : n == 2 && ids[0] == 'a' && ids[1] == 'b');
    free(ids);
    return ok;
}

static int test_pattern_changes(void) {
    RegexTokenizer *tok = regex_tokenizer_create(".+");
    ASSERT(tok && regex_tokenizer_train(tok, "ab", 257, false), "Training failed");
    ASSERT(encodes_ab(tok, true), "Expected trained merge");

    ASSERT(check_model_load(&tok->base, "minbpe v1\n.\n0\n97 98\n", true), "Load failed");
    ASSERT(encodes_ab(tok, false), "Loaded pattern did not split the pair");
    ASSERT(check_model_load(&tok->base, "minbpe v1\n.+\n0\n256 98\n", false), "Bad merge accepted");
    ASSERT(encodes_ab(tok, false), "Failed load replaced the active pattern");
    ASSERT(check_model_load(&tok->base, "minbpe v1\n(a)(b)\n0\n97 98\n", true), "Reload failed");
    ASSERT(encodes_ab(tok, true), "Reloaded pattern did not allow the merge");
    ASSERT(check_model_load(&tok->base, "minbpe v1\n[\n0\n97 98\n", false), "Bad pattern accepted");
    ASSERT(encodes_ab(tok, true), "Invalid regex changed the active model");

    strcpy(tok->base.pattern, ".");
    ASSERT(encodes_ab(tok, false), "Ignored direct pattern edit");
    strcpy(tok->base.pattern, "[");
    size_t n = 99;
    ASSERT(!regex_tokenizer_encode(tok, "ab", "none", &n) && !n, "Used stale pattern for encoding");
    ASSERT(!regex_tokenizer_train(tok, "ab", 257, false), "Used stale pattern for training");
    memset(tok->base.pattern, 'a', sizeof(tok->base.pattern));
    ASSERT(!regex_tokenizer_encode(tok, "ab", "none", &n) && !n, "Accepted unterminated pattern");
    ASSERT(!tokenizer_save(&tok->base, "test_tokenizer_tmp_fixture"), "Saved unterminated pattern");
    strcpy(tok->base.pattern, ".+");
    ASSERT(encodes_ab(tok, true), "Could not recover after invalid pattern");
    strcpy(tok->base.pattern, ".");
    ASSERT(regex_tokenizer_train(tok, "ab", 257, false) && !tok->base.num_merges,
           "Retraining ignored updated pattern");
    regex_tokenizer_destroy(tok);
    return TEST_PASSED;
}

static int test_invalid_models(void) {
    const char *bad_models[] = {
        "minbpe v1\n",                     /* missing pattern and count */
        "minbpe v1\n[\n0\n",              /* invalid regex */
        "minbpe v1\n\n-1\n",              /* invalid count */
        "minbpe v1\n\n1\n",               /* missing special */
        "minbpe v1\n\n1\n\xFF 300\n",     /* invalid UTF-8 in a special */
        "minbpe v1\n\n1\n<foo> 65\n",     /* byte ID collision */
        "minbpe v1\n\n1\n<foo> 256\n97 98\n", /* merge ID collision */
        "minbpe v1\n\n0\n256 98\n",       /* forward reference */
        "minbpe v1\n\n0\n97 98\n97 98\n", /* duplicate merge */
        "minbpe v1\n\n0\n97 98x\n"         /* trailing junk */
    };
    BasicTokenizer *tok = basic_tokenizer_create();
    ASSERT(tok && basic_tokenizer_train(tok, "aa", 257, false), "Setup failed");
    for (size_t i = 0; i < ARRAY_SIZE(bad_models); i++) {
        bool ok = check_model_load(&tok->base, bad_models[i], false);
        if (!ok) fprintf(stderr, "Invalid model case %zu failed\n", i);
        ASSERT(ok, "Expected rejection of invalid model");
    }
    /* Repeated doublings quickly exceed the expanded vocabulary budget. */
    const char *path = "test_tokenizer_tmp_bad.model";
    FILE *large = fopen(path, "wb");
    ASSERT(large, "Failed to create oversized model");
    fputs("minbpe v1\n\n0\n97 97\n", large);
    for (int id = 256; id < 300; id++) fprintf(large, "%d %d\n", id, id);
    ASSERT(fclose(large) == 0, "Failed to write oversized model");
    bool loaded = tokenizer_load(&tok->base, path);
    remove(path);
    ASSERT(!loaded, "Accepted oversized expanded vocabulary");
    size_t n;
    int *ids = basic_tokenizer_encode(tok, "aa", &n);
    ASSERT(ids && n == 1 && ids[0] == 256, "Failed load changed the trained model");
    free(ids);
    basic_tokenizer_destroy(tok);
    return TEST_PASSED;
}

static int test_gpt4_load_failure(void) {
    GPT4Tokenizer *tok = gpt4_tokenizer_create();
    ASSERT(tok && gpt4_tokenizer_load(tok, "models/gpt4.model", "models/gpt4.byteshuffle"),
           "Failed to load GPT-4 model");
    ASSERT(!gpt4_tokenizer_load(tok, "test_tokenizer_tmp_missing.model", "models/gpt4.byteshuffle"),
           "Accepted missing GPT-4 model");
    const char *path = "test_tokenizer_tmp_bad.byteshuffle";
    FILE *f = fopen(path, "w");
    ASSERT(f, "Failed to create shuffle file");
    for (int i = 0; i < 256; i++) fprintf(f, "%d\n", i % 255);
    ASSERT(fclose(f) == 0, "Failed to close shuffle file");
    bool loaded = gpt4_tokenizer_load(tok, "models/gpt4.model", path);
    remove(path);
    ASSERT(!loaded, "Accepted duplicate shuffle entry");
    size_t n;
    int *ids = gpt4_tokenizer_encode(tok, "hello", "none", &n);
    ASSERT(ids && n == 1 && ids[0] == 15339, "Failed load changed GPT-4 tokenizer");
    free(ids);
    gpt4_tokenizer_destroy(tok);
    return TEST_PASSED;
}

static int test_input_validation(void) {
    RegexTokenizer *tok = regex_tokenizer_create(NULL);
    ASSERT(tok, "Creation failed");
    size_t n = 99;
    int *ids = regex_tokenizer_encode(tok, "valid prefix \xFF", "none", &n);
    ASSERT(!ids && n == 0, "Accepted malformed UTF-8");
    int unknown[] = {-1};
    ASSERT(!regex_tokenizer_decode(tok, unknown, 1), "Accepted unknown ID");
    const char *specials[] = {"<x>", "<x>!"};
    int duplicate[] = {256, 256};
    ASSERT(!regex_tokenizer_register_special_tokens(tok, specials, duplicate, 2),
           "Accepted duplicate special IDs");
    int special_ids[] = {256, 257};
    ASSERT(regex_tokenizer_register_special_tokens(tok, specials, special_ids, 2),
           "Registration failed after rejected update");
    ids = regex_tokenizer_encode(tok, "valid prefix<x>\xFF", "all", &n);
    ASSERT(!ids && !n, "Skipped UTF-8 validation after special token");
    ASSERT(!regex_tokenizer_train(tok, "aa", 257, false), "Merge overwrote registered special");
    ids = regex_tokenizer_encode(tok, "<x>!<x>", "all", &n);
    int expected[] = {257, 256};
    ASSERT(ids, "Special encoding failed after rejected training");
    ASSERT_INT_ARRAY_EQUAL(ids, n, expected, ARRAY_SIZE(expected), "Expected longest special first");
    free(ids);
    regex_tokenizer_destroy(tok);
    return TEST_PASSED;
}

static int test_basic_spans(void) {
    BasicTokenizer *tok = basic_tokenizer_create();
    ASSERT(tok && basic_tokenizer_train(tok, "ab", 257, false), "Training failed");
    /* No terminator. Basic accepts arbitrary bytes, including invalid UTF-8. */
    const char bytes[] = {'a', 'b', '\0', '\t', '\xFF'};
    const int expected[] = {256, 0, 9, 255};
    int *ids;
    char *decoded;
    size_t n, len;
    ASSERT_STATUS(basic_tokenizer_encode_n(tok, bytes, sizeof(bytes), &ids, &n), MINBPE_OK);
    ASSERT(ids, "Missing Basic IDs");
    ASSERT_INT_ARRAY_EQUAL(ids, n, expected, ARRAY_SIZE(expected), "Incorrect byte IDs");
    ASSERT_STATUS(basic_tokenizer_decode_n(tok, ids, n, &decoded, &len), MINBPE_OK);
    ASSERT(decoded && len == sizeof(bytes) && !memcmp(decoded, bytes, len) && !decoded[len],
           "Basic lost bytes or omitted the terminator");
    free(decoded);

    /* Adjacent rows must never merge into the learned "ab" token. */
    const MinbpeText inputs[] = {{"a", 1}, {"b", 1}, {NULL, 0}, {bytes, sizeof(bytes)}};
    const size_t offsets[] = {0, 1, 2, 2, 2 + ARRAY_SIZE(expected)};
    MinbpeBatch batch = {0};
    ASSERT_STATUS(basic_tokenizer_encode_batch(tok, inputs, ARRAY_SIZE(inputs), &batch, NULL), MINBPE_OK);
    ASSERT(batch.count == ARRAY_SIZE(inputs) && batch.offsets &&
           !memcmp(batch.offsets, offsets, sizeof(offsets)), "Incorrect Basic offsets");
    ASSERT(batch.ids && batch.ids[0] == 'a' && batch.ids[1] == 'b' &&
           !memcmp(batch.ids + 2, ids, n * sizeof(*ids)), "Basic rows differ from scalar IDs");
    free(ids);
    minbpe_batch_free(&batch);
    ASSERT(!batch.ids && !batch.offsets && !batch.count, "Batch not reset after free");
    ASSERT_STATUS(basic_tokenizer_encode_batch(tok, NULL, 0, &batch, NULL), MINBPE_OK);
    ASSERT(!batch.count && batch.ids && batch.offsets && !batch.offsets[0], "Invalid empty batch");
    minbpe_batch_free(&batch);
    basic_tokenizer_destroy(tok);
    return TEST_PASSED;
}

static int test_regex_spans(void) {
    RegexTokenizer *tok = regex_tokenizer_create(NULL);
    const char *specials[] = {"<x>", "<x>!"};
    const int special_ids[] = {256, 257};
    ASSERT(tok && regex_tokenizer_register_special_tokens(tok, specials, special_ids, 2),
           "Special registration failed");
    const char *invalid = "\xFF", *unicode = "é[";
    const int extra_id = 258;
    ASSERT(!regex_tokenizer_register_special_tokens(tok, &invalid, &extra_id, 1),
           "Accepted invalid UTF-8 in special");
    ASSERT(regex_tokenizer_register_special_tokens(tok, &unicode, &extra_id, 1),
           "Expected literal UTF-8 special");
    /* The longer special extends one byte past the first span. */
    const char bytes[] = {'\0', '<', 'x', '>', '!'};
    int *ids;
    char *decoded;
    size_t n, len, failed;
    ASSERT_STATUS(regex_tokenizer_encode_n(tok, bytes, 4, "all", &ids, &n), MINBPE_OK);
    ASSERT(ids && n == 2 && ids[0] == 0 && ids[1] == 256, "Special matched beyond the span");
    ASSERT_STATUS(regex_tokenizer_decode_n(tok, ids, n, &decoded, &len), MINBPE_OK);
    ASSERT(decoded && len == 4 && !memcmp(decoded, bytes, len) && !decoded[len], "Regex lost bytes");
    free(decoded);
    free(ids);

    ASSERT_STATUS(regex_tokenizer_encode_n(tok, unicode, strlen(unicode), "all", &ids, &n), MINBPE_OK);
    ASSERT(n == 1 && ids[0] == extra_id, "Missed UTF-8 special");
    free(ids);

    MinbpeText rows[] = {{bytes, 4}, {bytes, 5}};
    MinbpeBatch batch = {0};
    ASSERT_STATUS(regex_tokenizer_encode_batch(tok, rows, 2, "all", &batch, &failed), MINBPE_OK);
    ASSERT(failed == SIZE_MAX && batch.count == 2 && batch.offsets && batch.offsets[0] == 0 &&
           batch.offsets[1] == 2 && batch.offsets[2] == 4, "Incorrect Regex offsets");
    const int expected[] = {0, 256, 0, 257};
    ASSERT(batch.ids && !memcmp(batch.ids, expected, sizeof(expected)), "Incorrect Regex batch IDs");
    minbpe_batch_free(&batch);

    rows[1] = (MinbpeText){"\xC3\xA9", 1}; /* truncated UTF-8 */
    ASSERT_STATUS(regex_tokenizer_encode_batch(tok, rows, 2, "all", &batch, &failed), MINBPE_INVALID_UTF8);
    ASSERT(failed == 1 && !batch.ids && !batch.offsets && !batch.count, "Partial batch after UTF-8 error");
    ASSERT_STATUS(regex_tokenizer_encode_batch(tok, rows, 2, "bad", &batch, &failed),
                  MINBPE_INVALID_SPECIAL_MODE);
    ASSERT(failed == SIZE_MAX, "Invalid policy attributed to an input row");
    ASSERT_STATUS(regex_tokenizer_encode_n(tok, "a", SIZE_MAX, "bad", &ids, &n),
                  MINBPE_INVALID_SPECIAL_MODE);
    ASSERT(!ids && !n, "Invalid mode left stale output");
    strcpy(tok->base.pattern, "[");
    ASSERT_STATUS(regex_tokenizer_encode_n(tok, "a", 1, "none", &ids, &n), MINBPE_REGEX_ERROR);
    ASSERT(!ids && !n, "Regex error left stale output");
    regex_tokenizer_destroy(tok);
    return TEST_PASSED;
}

static int test_gpt4_batch(void) {
    GPT4Tokenizer *tok = gpt4_tokenizer_create();
    ASSERT(tok, "Creation failed");
    int *ids;
    char *decoded;
    size_t n, len, failed = 0;
    ASSERT_STATUS(gpt4_tokenizer_encode_n(tok, "a", 1, "none", &ids, &n), MINBPE_MODEL_NOT_LOADED);
    ASSERT(!ids && !n, "Unloaded model returned IDs");
    const int token = 32;
    ASSERT_STATUS(gpt4_tokenizer_decode_n(tok, &token, 1, &decoded, &len), MINBPE_MODEL_NOT_LOADED);
    ASSERT(!decoded && !len, "Unloaded model returned text");
    ASSERT(gpt4_tokenizer_load(tok, "models/gpt4.model", "models/gpt4.byteshuffle"), "Load failed");

    const int unused = 100256; /* Gap between the last merge and first special. */
    ASSERT_STATUS(gpt4_tokenizer_decode_n(tok, &unused, 1, &decoded, &len), MINBPE_UNKNOWN_ID);
    ASSERT(!decoded && !len, "Unused GPT-4 ID returned text");

    /* Adjacent spans of the same string cannot form a special across rows. */
    const char split[] = "<|endoftext|>", mixed[] = "hello\0<|endoftext|>世界\n\0", emoji[] = "👩‍💻";
    const MinbpeText rows[] = {
        {NULL, 0}, {"hello", 5}, {split, 7}, {split + 7, 6}, {"", 0},
        {mixed, sizeof(mixed) - 1}, {emoji, sizeof(emoji) - 1}, {"", 0}
    };
    /* Per-row cl100k_base results from tiktoken 0.14.0. */
    const int ordinary[] = {
        15339, 27, 91, 408, 1073, 1342, 91, 29,
        15339, 188, 27, 91, 8862, 728, 428, 91, 29, 3574, 244, 98220, 198, 188,
        9468, 239, 102, 378, 235, 93273, 119
    };
    const int specials[] = {
        15339, 27, 91, 408, 1073, 1342, 91, 29,
        15339, 188, 100257, 3574, 244, 98220, 198, 188,
        9468, 239, 102, 378, 235, 93273, 119
    };
    const struct {
        const char *mode;
        const int *ids;
        size_t count, offsets[ARRAY_SIZE(rows) + 1];
    } expected[] = {
        {"none", ordinary, ARRAY_SIZE(ordinary), {0, 0, 1, 5, 8, 8, 22, 29, 29}},
        {"all", specials, ARRAY_SIZE(specials), {0, 0, 1, 5, 8, 8, 16, 23, 23}}
    };
    MinbpeBatch batch = {0};
    for (size_t k = 0; k < ARRAY_SIZE(expected); k++) {
        const char *mode = expected[k].mode;
        ASSERT_STATUS(gpt4_tokenizer_encode_batch(tok, rows, ARRAY_SIZE(rows), mode, &batch, &failed),
                      MINBPE_OK);
        ASSERT(failed == SIZE_MAX && batch.count == ARRAY_SIZE(rows) && batch.ids && batch.offsets,
               "Invalid GPT-4 batch");
        ASSERT(!memcmp(batch.offsets, expected[k].offsets, sizeof(expected[k].offsets)),
               "GPT-4 batch offsets differ from tiktoken");
        ASSERT_INT_ARRAY_EQUAL(batch.ids, batch.offsets[batch.count], expected[k].ids,
                               expected[k].count, "GPT-4 batch IDs differ from tiktoken");
        for (size_t row = 0; row < batch.count; row++) {
            MinbpeText input = rows[row];
            ASSERT_STATUS(gpt4_tokenizer_encode_n(tok, input.data, input.len, mode, &ids, &n),
                          MINBPE_OK);
            ASSERT(ids && batch.offsets[row + 1] == batch.offsets[row] + n &&
                   !memcmp(batch.ids + batch.offsets[row], ids, n * sizeof(*ids)), "Scalar/batch mismatch");
            ASSERT_STATUS(gpt4_tokenizer_decode_n(tok, n ? ids : NULL, n, &decoded, &len), MINBPE_OK);
            ASSERT(decoded && len == input.len && !decoded[len] &&
                   (!len || !memcmp(decoded, input.data, len)), "GPT-4 byte round-trip failed");
            free(ids);
            free(decoded);
        }
        minbpe_batch_free(&batch);
    }
    ASSERT_STATUS(gpt4_tokenizer_encode_batch(tok, rows, ARRAY_SIZE(rows), "none_raise", &batch, &failed),
                  MINBPE_DISALLOWED_SPECIAL);
    ASSERT(failed == 5 && !batch.ids && !batch.offsets && !batch.count, "Missed special after NUL");
    gpt4_tokenizer_destroy(tok);
    return TEST_PASSED;
}

/* Each fixture has its first registered special after a NUL in the last row. */
static int check_pretrained_batch(const GPT4Tokenizer *tok, const MinbpeText *rows, size_t count,
                                  const int *expected, size_t num_ids, const size_t *offsets) {
    MinbpeBatch batch = {0};
    size_t failed, len;
    char *text;
    ASSERT_STATUS(gpt4_tokenizer_encode_batch(tok, rows, count, "all", &batch, &failed), MINBPE_OK);
    ASSERT(failed == SIZE_MAX && batch.count == count && batch.ids && batch.offsets &&
           !memcmp(batch.offsets, offsets, (count + 1) * sizeof(*offsets)),
           "Incorrect pretrained offsets");
    ASSERT_INT_ARRAY_EQUAL(batch.ids, batch.offsets[batch.count], expected, num_ids,
                           "Incorrect pretrained IDs");
    for (size_t i = 0; i < batch.count; i++) {
        ASSERT_STATUS(gpt4_tokenizer_decode_n(tok, batch.ids + offsets[i], offsets[i + 1] - offsets[i],
                                             &text, &len), MINBPE_OK);
        ASSERT(text && len == rows[i].len && !memcmp(text, rows[i].data, len) && !text[len],
               "Pretrained byte round trip failed");
        free(text);
    }
    minbpe_batch_free(&batch);
    ASSERT_STATUS(gpt4_tokenizer_encode_batch(tok, rows, count, "none_raise", &batch, &failed),
                  MINBPE_DISALLOWED_SPECIAL);
    ASSERT(failed == count - 1 && !batch.ids && !batch.offsets, "Incorrect pretrained special policy");
    return TEST_PASSED;
}

static int test_o200k_base(void) {
    GPT4Tokenizer *tok = gpt4_tokenizer_create();
    ASSERT(tok && gpt4_tokenizer_load(tok, "models/o200k_base.model", "models/o200k_base.byteshuffle"),
           "Failed to load o200k_base");

    /* tiktoken 0.14.0: contractions, combining marks, the highest ordinary
     * rank, a cl100k-only special treated literally, then both o200k specials. */
    const char hindi[] = "नमस्ते दुनिया", mixed[] = "a\0<|endoftext|>世界<|endofprompt|>";
    const MinbpeText rows[] = {
        {"I'm DON'T", 9}, {hindi, sizeof(hindi) - 1}, {" cocos", 6},
        {"<|fim_prefix|>", 14}, {mixed, sizeof(mixed) - 1}
    };
    const int expected[] = {
        15390, 153384, 998, 1637, 14681, 628, 64593, 199997,
        27, 91, 103473, 33197, 91, 29, 64, 188, 199999, 28428, 200018
    };
    const size_t offsets[] = {0, 2, 7, 8, 14, 19};
    ASSERT(check_pretrained_batch(tok, rows, ARRAY_SIZE(rows), expected, ARRAY_SIZE(expected),
                                  offsets) == TEST_PASSED, "Incorrect o200k_base batch");

    size_t len;
    char *text;
    const int gaps[] = {199998, 200000, 200017, 200019};
    for (size_t i = 0; i < ARRAY_SIZE(gaps); i++) {
        ASSERT_STATUS(gpt4_tokenizer_decode_n(tok, &gaps[i], 1, &text, &len), MINBPE_UNKNOWN_ID);
        ASSERT(!text && !len, "Unused o200k_base ID returned text");
    }

    ASSERT(!gpt4_tokenizer_load(tok, "models/gpt4.model", "test_tokenizer_tmp_missing.byteshuffle"),
           "Accepted missing shuffle on reload");
    int *ids = gpt4_tokenizer_encode(tok, "hello<|endoftext|>", "all", &len);
    ASSERT(ids && len == 2 && ids[0] == 24912 && ids[1] == 199999, "Failed reload changed o200k_base");
    free(ids);
    ASSERT(gpt4_tokenizer_load(tok, "models/gpt4.model", "models/gpt4.byteshuffle"),
           "Could not switch back to cl100k_base");
    ids = gpt4_tokenizer_encode(tok, "hello<|endoftext|>", "all", &len);
    ASSERT(ids && len == 2 && ids[0] == 15339 && ids[1] == 100257, "Stale IDs after switching models");
    free(ids);
    gpt4_tokenizer_destroy(tok);
    return TEST_PASSED;
}

static int test_r50k_base(void) {
    GPT4Tokenizer *tok = gpt4_tokenizer_create();
    ASSERT(tok && gpt4_tokenizer_load(tok, "models/r50k_base.model", "models/r50k_base.byteshuffle"),
           "Failed to load r50k_base");

    /* tiktoken 0.14.0 matches 'm only in lowercase, keeps the eight zeros
     * together and merges the two newlines only at the end of the row. */
    const char mixed[] = " gazed\0<|endoftext|>";
    const MinbpeText rows[] = {
        {"'more'", 6}, {"'MORE'", 6}, {"\n\n00000000\n\n", 12}, {mixed, sizeof(mixed) - 1}
    };
    const int expected[] = {
        1101, 382, 6, 6, 23346, 6, 198, 198, 8269, 628, 50255, 188, 50256
    };
    const size_t offsets[] = {0, 3, 6, 10, 13};
    int result = check_pretrained_batch(tok, rows, ARRAY_SIZE(rows), expected, ARRAY_SIZE(expected),
                                        offsets);
    gpt4_tokenizer_destroy(tok);
    return result;
}

static int test_span_errors(void) {
    BasicTokenizer *tok = basic_tokenizer_create();
    ASSERT(tok, "Creation failed");
    int unknown = -1, *ids = &unknown;
    char *decoded = "stale";
    size_t n = 99, failed = 0;
    ASSERT_STATUS(basic_tokenizer_encode_n(tok, NULL, 1, &ids, &n), MINBPE_INVALID_ARGUMENT);
    ASSERT(!ids && !n, "Bad input left stale output");
    n = 99;
    ASSERT_STATUS(basic_tokenizer_encode_n(tok, "a", 1, NULL, &n), MINBPE_INVALID_ARGUMENT);
    ASSERT(!n, "Missing ID output left stale length");
    ASSERT_STATUS(basic_tokenizer_decode_n(tok, &unknown, 1, &decoded, NULL), MINBPE_INVALID_ARGUMENT);
    ASSERT(!decoded, "Missing length left stale text");
    ASSERT_STATUS(basic_tokenizer_decode_n(tok, NULL, 1, &decoded, &n), MINBPE_INVALID_ARGUMENT);
    ASSERT_STATUS(basic_tokenizer_decode_n(tok, &unknown, 1, &decoded, &n), MINBPE_UNKNOWN_ID);
    ASSERT(!decoded && !n, "Unknown ID left stale output");
    ASSERT_STATUS(basic_tokenizer_encode_n(tok, "a", SIZE_MAX, &ids, &n), MINBPE_OVERFLOW);
    ASSERT_STATUS(basic_tokenizer_decode_n(tok, &unknown, SIZE_MAX, &decoded, &n), MINBPE_OVERFLOW);

    MinbpeBatch batch = {0};
    const MinbpeText input = {"a", 1};
    ASSERT_STATUS(basic_tokenizer_encode_batch(tok, &input, 1, NULL, &failed), MINBPE_INVALID_ARGUMENT);
    ASSERT_STATUS(basic_tokenizer_encode_batch(tok, NULL, 1, &batch, &failed), MINBPE_INVALID_ARGUMENT);
    ASSERT_STATUS(basic_tokenizer_encode_batch(tok, &input, SIZE_MAX, &batch, &failed), MINBPE_OVERFLOW);
    ASSERT(failed == SIZE_MAX && !batch.ids && !batch.offsets && !batch.count, "Invalid overflow result");
    const MinbpeText invalid[] = {input, {NULL, 1}};
    ASSERT_STATUS(basic_tokenizer_encode_batch(tok, invalid, 2, &batch, &failed),
                  MINBPE_INVALID_ARGUMENT);
    ASSERT(failed == 1 && !batch.ids && !batch.offsets && !batch.count, "Invalid input row");
    const MinbpeText huge[] = {input, {"a", SIZE_MAX / sizeof(int)}};
    ASSERT_STATUS(basic_tokenizer_encode_batch(tok, huge, 2, &batch, &failed), MINBPE_OVERFLOW);
    ASSERT(failed == 1 && !batch.ids && !batch.offsets && !batch.count, "Batch size overflow");
    const char *message = minbpe_status_string(MINBPE_OUT_OF_MEMORY);
    ASSERT(message && message[0], "Missing status description");
    basic_tokenizer_destroy(tok);
    return TEST_PASSED;
}

/* Compare the incremental updates with a full recount at each merge. */
static int test_training_against_recount(void) {
    const char *cases[] = {
        "abcabcaabcaaababcbcabbbaabaaaabaaa",
        "aaaaaaaaaaabaabaaaaaaaaaaaaa",
        "merhaba dünya! 🙂 dünya merhaba 🙂",
        "xxyzxyzxyzyzxxxyzxxyzxyzyzxxxyz"
    };
    BasicTokenizer *tok = basic_tokenizer_create();
    ASSERT(tok, "Creation failed");
    for (size_t c = 0; c < ARRAY_SIZE(cases); c++) {
        size_t len = strlen(cases[c]);
        int *ids = malloc(len * sizeof(*ids));
        ASSERT(ids, "Failed to allocate reference tokens");
        for (size_t i = 0; i < len; i++) ids[i] = (unsigned char)cases[c][i];
        ASSERT(basic_tokenizer_train(tok, cases[c], 256 + len, false), "Training failed");
        size_t step = 0;
        while (len > 1) {
            StatsMap *stats = get_stats(ids, len, NULL);
            ASSERT(stats, "Failed to count reference pairs");
            TokenPair best = stats_map_max_pair(stats);
            stats_map_destroy(stats);
            ASSERT(step < tok->base.num_merges, "Training stopped early");
            MergeEntry merge = tok->base.merges[step++];
            ASSERT(merge.pair.first == best.first && merge.pair.second == best.second,
                   "Incremental training disagrees with a full recount");
            int *next = merge_tokens(ids, len, best, merge.idx, &len);
            free(ids);
            ASSERT(next, "Reference merge failed");
            ids = next;
        }
        ASSERT(step == tok->base.num_merges, "Unexpected extra merges");
        free(ids);
    }
    basic_tokenizer_destroy(tok);
    return TEST_PASSED;
}

/* A new token can participate only in later rules. Applying every rule in
 * rank order gives a simple reference independent of the encoder's index. */
static int check_encoding(BasicTokenizer *tok, const char *text) {
    size_t len = strlen(text);
    int *expected = malloc(len * sizeof(*expected));
    ASSERT(expected, "Reference allocation failed");
    for (size_t i = 0; i < len; i++) expected[i] = (unsigned char)text[i];
    for (size_t i = 0; i < tok->base.num_merges; i++) {
        MergeEntry merge = tok->base.merges[i];
        int *next = merge_tokens(expected, len, merge.pair, merge.idx, &len);
        free(expected);
        ASSERT(next, "Reference merge failed");
        expected = next;
    }
    size_t n;
    int *ids = basic_tokenizer_encode(tok, text, &n);
    ASSERT(ids, "Encoding failed");
    ASSERT_INT_ARRAY_EQUAL(ids, n, expected, len, "Encoding differs from rank-order merges");
    free(ids);
    free(expected);
    return TEST_PASSED;
}

static int test_long_encoding(void) {
    /* Deterministic varied ranks, plus overlapping matches of equal rank. */
    char text[2049];
    uint32_t state = 1;
    for (size_t i = 0; i < sizeof(text) - 1; i++) {
        state = state * 1664525u + 1013904223u;
        text[i] = (char)('a' + (state >> 29));
    }
    memset(text, 'a', 5);
    text[sizeof(text) - 1] = '\0';
    BasicTokenizer *tok = basic_tokenizer_create();
    ASSERT(tok && basic_tokenizer_train(tok, text, 384, false), "Training failed");
    const size_t lengths[] = {2048, 257, 256, 255, 129, 128, 127};
    for (size_t i = 0; i < ARRAY_SIZE(lengths); i++) {
        text[lengths[i]] = '\0';
        ASSERT(check_encoding(tok, text) == TEST_PASSED, "Dense merge comparison failed");
    }
    memset(text, '?', sizeof(text) - 1);
    memcpy(text + 255, "aaaaa", 5);
    memcpy(text + sizeof(text) - 3, "aa", 3);
    ASSERT(check_encoding(tok, text) == TEST_PASSED, "Sparse merge comparison failed");
    basic_tokenizer_destroy(tok);
    return TEST_PASSED;
}

static int test_regex_training_boundaries(void) {
    /* Full recount over [a-z]+ matches and literal gaps, including singleton
     * chunks that cannot supply either half of a pair across a boundary. */
    const char *text = "!!x.y.z.a.a.b.aaaaa--abab!!abab--aaaaa.x.y.z!!";
    const TokenPair expected[] = {
        {'a', 'a'}, {'a', 'b'}, {'!', '!'}, {256, 256}, {259, 'a'}, {'-', '-'}, {257, 257}
    };
    RegexTokenizer *tok = regex_tokenizer_create("[a-z]+");
    ASSERT(tok && regex_tokenizer_train(tok, text, 288, false), "Training failed");
    ASSERT(tok->base.num_merges == ARRAY_SIZE(expected), "Unexpected regex merge count");
    for (size_t i = 0; i < ARRAY_SIZE(expected); i++) {
        TokenPair pair = tok->base.merges[i].pair;
        ASSERT(pair.first == expected[i].first && pair.second == expected[i].second,
               "Regex training disagrees with a per-chunk recount");
    }
    regex_tokenizer_destroy(tok);
    return TEST_PASSED;
}

/* Test runner */

test_case test_cases[] = {
    {"test_encode_decode_identity_basic", test_encode_decode_identity_basic},
    {"test_encode_decode_identity_regex", test_encode_decode_identity_regex},
    {"test_encode_decode_identity_gpt4",  test_encode_decode_identity_gpt4},
    {"test_wikipedia_example_basic", test_wikipedia_example_basic},
    {"test_wikipedia_example_regex",      test_wikipedia_example_regex},
    {"test_gpt4_reference_ids", test_gpt4_reference_ids},
    {"test_save_load", test_save_load},
    {"test_save_load_empty_specials", test_save_load_empty_specials},
    {"test_training_against_recount", test_training_against_recount},
    {"test_regex_training_boundaries", test_regex_training_boundaries},
    {"test_long_encoding", test_long_encoding},
    {"test_retraining", test_retraining},
    {"test_overlap_and_tie_breaking", test_overlap_and_tie_breaking},
    {"test_custom_pattern_and_spaced_token", test_custom_pattern_and_spaced_token},
    {"test_pattern_changes", test_pattern_changes},
    {"test_input_validation", test_input_validation},
    {"test_basic_spans", test_basic_spans},
    {"test_regex_spans", test_regex_spans},
    {"test_gpt4_batch", test_gpt4_batch},
    {"test_o200k_base", test_o200k_base},
    {"test_r50k_base", test_r50k_base},
    {"test_span_errors", test_span_errors},
    {"test_invalid_models", test_invalid_models},
    {"test_gpt4_load_failure", test_gpt4_load_failure},
};

const size_t num_test_cases = sizeof(test_cases) / sizeof(test_cases[0]);

int run_tests(void) {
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

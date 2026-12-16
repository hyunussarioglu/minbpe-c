## minbpe-c

Minimal, clean **C implementation** of the (byte‑level) Byte Pair Encoding (BPE) algorithm commonly used in LLM tokenization. This project ports the ideas from [`karpathy/minbpe`](https://github.com/karpathy/minbpe) to C, with an emphasis on simple, hackable code.

The algorithm is "byte‑level" because it runs on UTF‑8 bytes. It follows the same approach popularized in the GPT‑2 paper and code release from OpenAI, and the original BPE‑for‑NLP work of [Sennrich et al. 2015](https://arxiv.org/abs/1508.07909). Modern LLMs (GPT, Llama, Mistral, …) all train their tokenizers with variants of this algorithm.

There are three tokenizers in this repository. Each one supports the usual tokenizer operations:

- **Train** a vocabulary + merge table from text (except the pretrained GPT‑4 tokenizer, which is load‑only).
- **Encode** text into token IDs.
- **Decode** token IDs back to text.
- **Save / load** models in a simple text format (`.model` / `.vocab`) where applicable.

### Files and structure

- **`minbpe/base.{c,h}`**  
  Base `Tokenizer` struct and shared logic:
  - pair-to-rank index and in-place encoding
  - dense vocabulary for ordinary IDs and separate lookup for sparse special IDs
  - shared decoding, file reading and token rendering

- **`minbpe/training.c`** maintains pair counts and a priority queue across merges. Only pairs touching a changed token need updates. Ties go to the first live occurrence in corpus order. The trainer uses more working memory to avoid rescanning the corpus. On a 64-bit build the position records take about 40 bytes per input byte in chunks of length two or more, plus an index of distinct pairs.

- **`minbpe/model.c`** reads and writes the v1 model format and renders the human-readable vocabulary.

- **`minbpe/basic.{c,h}`**  
  Implements **`BasicTokenizer`**, the simplest BPE tokenizer:
  - runs directly on raw UTF‑8 bytes
  - no regex‑based splitting
  - no special tokens  
  This is the best place to start if you want to understand the core BPE algorithm.

- **`minbpe/regex.{c,h}`**  
  Implements **`RegexTokenizer`**, mirroring the Python `RegexTokenizer` from `karpathy/minbpe`:
  - uses a GPT‑4‑style regex pattern (via PCRE2) to split text into chunks (letters, digits, punctuation, whitespace, …) before BPE
  - trains merges across all chunks
  - supports **special tokens** registered with explicit IDs
  - exposes `allowed_special` modes (`"none"`, `"none_raise"`, `"all"`) during encoding

- **`minbpe/gpt4.{c,h}`**  
  Implements **`GPT4Tokenizer`**, a thin wrapper around `RegexTokenizer` that reproduces the GPT‑4 / `cl100k_base` tokenizer from [`tiktoken`](https://github.com/openai/tiktoken):
  - uses the split pattern from the bundled model
  - loads merges and special tokens from a pretrained model file
  - applies the historical 1‑byte permutation (`byte_shuffle` / `inverse_byte_shuffle`) before / after BPE  
  This tokenizer is **pretrained‑only**: it cannot be trained or saved from C. You must ship a compatible `gpt4.model` and `gpt4.byteshuffle` (see below).

- **`train.c`**  
  Small demo program that trains `BasicTokenizer` and `RegexTokenizer` on `tests/taylorswift.txt`, saves them under `models/basic*` and `models/regex*`, and prints total training time.

- **`tests/test_tokenizer.c`**  
  Self‑contained C test runner that exercises:
  - encode/decode identity for all tokenizers
  - the Wikipedia BPE example
  - special‑token handling
  - save/load round‑trip invariants
  - GPT‑4 wrapper behavior (assuming `models/gpt4.*` are available)

---

### Dependencies

- **C compiler**: any C99 compiler (tested with `gcc`).
- **PCRE2**: `libpcre2-8` for the regex‑based tokenizer.

On Ubuntu / Debian:

```bash
sudo apt-get install libpcre2-dev
```

On macOS (Homebrew):

```bash
brew install pcre2
```

On MSYS2 / MinGW (Windows), the `Makefile` assumes the standard layout:

```bash
pacman -S mingw-w64-x86_64-pcre2
```

The `Makefile` will try to discover PCRE2 flags via `pkg-config` on POSIX systems and uses sensible defaults on MSYS2/MinGW.

---

### Building

From the project root:

```bash
make           # builds the 'train' binary
make test      # builds and runs the test suite
make sanitize  # runs the tests with ASan, UBSan and leak detection on Linux
make clean     # removes objects, binaries, and training outputs
```

On success you will have:

- `train` – training demo
- `test_tokenizer` – test runner

---

### API and error handling

Recompile callers against the updated headers. Basic and Regex training, special-token registration, model loading and saving now return `bool`. A failed training, registration or load leaves the previous tokenizer usable. Successful retraining replaces the old merges and keeps registered specials if their IDs still fit. Empty training input produces a byte-only model, plus any registered specials.

- Input text is a NUL-terminated C string. Regex and GPT-4 expect valid UTF-8. Custom patterns preserve unmatched spans as separate chunks. PCRE2's `\C` byte escape is disabled to keep matches on character boundaries.
- Free successful encode and decode results with `free()`. An empty encoding has a non-NULL buffer and length zero. On failure, encoding returns `NULL` and sets the output length to zero. Decoding an unknown ID returns `NULL`.
- Training accepts vocabulary sizes from 256 through 131,072. The combined size of expanded token bytes defaults to 64 MiB to bound model expansion. You can override `MAX_VOCAB_BYTES` when compiling.
- Load the bundled GPT-4 assets before encoding or decoding. The loader checks for 100,000 merges, a nonempty split pattern, the five standard special tokens and a permutation of all 256 bytes. The GPT-4 decoder accepts ordinary and special IDs in the same sequence.

### Training demo (`train`)

By default, `train.c` reads text from `tests/taylorswift.txt` and trains vocabularies of size 512 for both `BasicTokenizer` and `RegexTokenizer`.

```bash
# ensure tests/taylorswift.txt exists with some training text
make
./train
```

This writes:

- `models/basic.model`, `models/basic.vocab`
- `models/regex.model`, `models/regex.vocab`

> **Data note**: The original Python repo uses the Wikipedia article on Taylor Swift. If you publish this repository, prefer a **public domain** text (e.g. Project Gutenberg) or document how to fetch the data locally, rather than committing copyrighted text.

---

### Quick start: Wikipedia BPE example (BasicTokenizer)

We can reproduce the classic example from the [Byte Pair Encoding Wikipedia article](https://en.wikipedia.org/wiki/Byte_pair_encoding):

```c
#include "minbpe/basic.h"
#include <stdio.h>
#include <stdlib.h>

int main(void) {
    const char *text = "aaabdaaabac";

    BasicTokenizer *tok = basic_tokenizer_create();
    basic_tokenizer_train(tok, text, 256 + 3, /*verbose=*/false);

    size_t ids_len;
    int *ids = basic_tokenizer_encode(tok, text, &ids_len);

    for (size_t i = 0; i < ids_len; i++) {
        printf("%d ", ids[i]);
    }
    printf("\n");

    char *decoded = basic_tokenizer_decode(tok, ids, ids_len);
    printf("%s\n", decoded);

    free(ids);
    free(decoded);
    basic_tokenizer_destroy(tok);
    return 0;
}
```

According to Wikipedia, running BPE on `"aaabdaaabac"` with 3 merges yields `"XdXac"` with token IDs \[258, 100, 258, 97, 99\]. Because we always start with 256 individual byte tokens (ASCII `a=97`, `b=98`, `c=99`, `d=100`) and then mint new tokens for merges, the C implementation reproduces this exact sequence.

---

### Quick start: RegexTokenizer (GPT‑4‑style splitting)

To use the regex‑based tokenizer with the default GPT‑4 pattern:

```c
#include "minbpe/regex.h"
#include <stdio.h>
#include <stdlib.h>

int main(void) {
    const char *text = "hello123!!!? (안녕하세요!) 😉";

    RegexTokenizer *tok = regex_tokenizer_create(NULL); // default GPT‑4 regex

    // In a real application, train on a large corpus.
    regex_tokenizer_train(tok, text, 256 + 64, /*verbose=*/false);

    size_t ids_len;
    int *ids = regex_tokenizer_encode(tok, text, "none", &ids_len);

    printf("Encoded length: %zu\n", ids_len);

    char *decoded = regex_tokenizer_decode(tok, ids, ids_len);
    printf("Decoded: %s\n", decoded);

    free(ids);
    free(decoded);
    regex_tokenizer_destroy(tok);
    return 0;
}
```

You can later persist and reload this tokenizer using `tokenizer_save` / `tokenizer_load` on the embedded `Tokenizer` base.

---

### Inference: GPT‑4 comparison

The `GPT4Tokenizer` aims to match OpenAI’s GPT‑4 tokenizer (`cl100k_base` in [`tiktoken`](https://github.com/openai/tiktoken)) as closely as possible.

On the Python side:

```python
import tiktoken

text = "hello123!!!? (안녕하세요!) 😉"
enc = tiktoken.get_encoding("cl100k_base")
print(enc.encode(text))
# e.g. [15339, 4513, 12340, 30, 320, 31495, 230, 75265, 243, 92245, 16715, 57037]
```

The C example uses the model and byte permutation included in `models/`.

```c
#include "minbpe/gpt4.h"
#include <stdio.h>
#include <stdlib.h>

int main(void) {
    const char *text = "hello123!!!? (안녕하세요!) 😉";

    GPT4Tokenizer *tok = gpt4_tokenizer_create();
    if (!gpt4_tokenizer_load(tok, "models/gpt4.model", "models/gpt4.byteshuffle")) {
        fprintf(stderr, "Failed to load GPT‑4 tokenizer assets.\n");
        gpt4_tokenizer_destroy(tok);
        return 1;
    }

    size_t ids_len;
    int *ids = gpt4_tokenizer_encode(tok, text, "none", &ids_len);

    for (size_t i = 0; i < ids_len; i++) {
        printf("%d ", ids[i]);
    }
    printf("\n");

    gpt4_tokenizer_destroy(tok);
    free(ids);
    return 0;
}
```

With compatible assets, the printed IDs should match Python’s `tiktoken` output. For inputs containing special tokens (e.g. `<|endoftext|>`), call `gpt4_tokenizer_encode` with `allowed_special="all"` to mirror `tiktoken`’s behavior.

---

### Training your own tokenizer

In principle, if you train `RegexTokenizer` on a large corpus with a vocabulary size of ~100K and export merges + special tokens, you can approximate GPT‑4’s tokenizer.

There are two main paths, mirroring the original Python repo.

#### Basic path: no regex, no specials

Use `BasicTokenizer` if you do not want regex splitting or special tokens:

```c
#include "minbpe/basic.h"

/* ... load a very long training string into `text` ... */

BasicTokenizer *tok = basic_tokenizer_create();
basic_tokenizer_train(tok, text, /*vocab_size=*/4096, /*verbose=*/false);

size_t ids_len;
int *ids = basic_tokenizer_encode(tok, "hello world", &ids_len);
/* ... use ids ... */

char *decoded = basic_tokenizer_decode(tok, ids, ids_len);
/* decoded == "hello world" */

tokenizer_save(&tok->base, "mymodel");          // writes mymodel.model + mymodel.vocab
tokenizer_load(&tok->base, "mymodel.model");    // reload later

free(ids);
free(decoded);
basic_tokenizer_destroy(tok);
```

#### Regex path: GPT‑style splitting + specials

Use `RegexTokenizer` to follow OpenAI’s approach of splitting text into categories with a regex pattern:

```c
#include "minbpe/regex.h"

/* ... load a very long training string into `text` ... */

RegexTokenizer *tok = regex_tokenizer_create(NULL); // default GPT‑4 pattern
regex_tokenizer_train(tok, text, /*vocab_size=*/32768, /*verbose=*/false);

/* Optionally register special tokens. */
const char *special_tokens[] = {"<|endoftext|>"};
const int special_ids[] = {32768}; // first id after regular vocab
regex_tokenizer_register_special_tokens(tok, special_tokens, special_ids, 1);

/* Now you can encode with special tokens enabled. */
size_t ids_len;
int *ids = regex_tokenizer_encode(tok, "<|endoftext|>hello world", "all", &ids_len);

tokenizer_save(&tok->base, "tok32k");
regex_tokenizer_destroy(tok);
free(ids);
```

---

### Special tokens and ID ranges

For a vocabulary size of `vocab_size`:

- **0–255** are always reserved for raw byte tokens.
- **256 … vocab_size‑1** are used for merge tokens created during training.
- **Special tokens** must use IDs **≥ vocab_size** and are registered explicitly.

In the example above with `vocab_size = 32768`, the largest merge token ID will be 32767, so 32768 is the first available special ID. IDs can be sparse. Register up to 16 unique names and IDs. Each name must contain 1–63 bytes, may include spaces, and must fit on a single line. The `RegexTokenizer` API mirrors the Python version:

- **`allowed_special = "none"`**: treat special token strings as ordinary text.
- **`allowed_special = "none_raise"`**: return `NULL` if any registered special token appears in the input.
- **`allowed_special = "all"`**: split on special tokens and emit their IDs directly.

The `GPT4Tokenizer` follows the same contract for `allowed_special`.

---

### Saving and loading

Both training‑capable tokenizers share the same text model format:

```c
RegexTokenizer *tok = regex_tokenizer_create(NULL);
/* train + register specials ... */

tokenizer_save(&tok->base, "mytokenizer");

/* later */
RegexTokenizer *loaded = regex_tokenizer_create(NULL);
tokenizer_load(&loaded->base, "mytokenizer.model");
```

This writes:

- **`mytokenizer.model`** – version marker, regex pattern, special tokens, and merge pairs.
- **`mytokenizer.vocab`** – human‑readable vocabulary: each line shows the rendered token and, for merges, the two children it was created from.

The v1 format stores one pattern or special token per line. Use escaped line breaks in patterns. Check the result of `tokenizer_save` before using either output file. The two writes are separate, so an I/O error may leave partial output.

---

### Tests

The tests are written in C (no external test framework) and live in `tests/`.

They cover:

- **Basic/Regex/GPT‑4 encode–decode identity** on several inputs (including file‑backed text).
- **Wikipedia BPE example** for both `BasicTokenizer` and `RegexTokenizer`.
- **Special‑token handling** for GPT‑4 style tokens (`<|endoftext|>`, FIM tokens, etc.).
- **Save/load invariants** with and without special tokens.
- Exact GPT-4 reference IDs, mixed special tokens and Unicode whitespace.
- Empty inputs, repeated training, overlapping merges, custom regex gaps and failed model loads.

Run `make test` for a normal build or `make sanitize` with GCC or Clang on Linux.

### Benchmarks

On Linux, `make benchmark` builds a shared library and runs a Python 3 script on the bundled corpus. The default run works offline with the Python standard library. It checks round trips and reports median elapsed time over three runs, excluding model loading.

```bash
make benchmark
make benchmark BENCH_ARGS=--train
# Optional reference comparison, with tiktoken installed
make benchmark BENCH_ARGS="--train --tiktoken"
```

The reference check compares every ID against `cl100k_base`. The first run may download its vocabulary. To compare builds on the same machine, pass `--library /path/to/other/libminbpe.so` to `python3 benchmarks/compare.py`.

---

### Relationship to the original Python repo

This project is intentionally small and mirrors the structure of [`karpathy/minbpe`](https://github.com/karpathy/minbpe):

- If you are learning BPE, the original repo contains an excellent text lecture (`lecture.md`) and a step‑by‑step [exercise](https://github.com/karpathy/minbpe/blob/master/exercise.md).
- The C code here aims to stay as close as reasonable to the Python version while remaining idiomatic C and easy to tinker with.

---

### Community extensions

- **Rust**: [`gnp/minbpe-rs`](https://github.com/gnp/minbpe-rs) – a Rust implementation closely tracking the original Python code.
- **Python (reference)**: [`karpathy/minbpe`](https://github.com/karpathy/minbpe) – the original educational implementation.

---

### Status and TODOs

This is an educational / experimental C port meant to be **small, readable, and hackable**, not a fully optimized production tokenizer.

Some possible future directions:

- **Performance**: more optimized training/encoding loops for very large corpora and vocabularies.
- **CLI tooling**: command‑line interface for training / encoding / decoding files.
- **Additional pretrained tokenizers**: GPT‑2/3/3.5, Llama sentencepiece‑style tokenizers, etc.

Contributions, issues, and suggestions are welcome.

---

### License

MIT (same spirit as the original `minbpe`; see the license in [`karpathy/minbpe`](https://github.com/karpathy/minbpe) and adapt as needed for this port).

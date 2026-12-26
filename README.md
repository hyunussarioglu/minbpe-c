# minbpe-c

A C99 library and command-line tool for byte-level byte pair encoding (BPE),
based on [Andrej Karpathy's minbpe](https://github.com/karpathy/minbpe).
Train a tokenizer on your own text or use [a pretrained encoding](#pretrained-encodings)
offline. Choose from `cl100k_base`, `o200k_base` and `r50k_base` (GPT-2).

[Installation](#building-and-installing) · [How BPE works](ALGORITHM.md) ·
[C API](#length-aware-c-api-and-batch-encoding) ·
[Benchmarks against tiktoken](#benchmarks) ·
[Roadmap](ROADMAP.md) · [Changelog](CHANGELOG.md) · [Release checklist](RELEASING.md)

## Quick start

Install a C99 compiler, Make and the [PCRE2 development package](#dependencies).
From the source directory, build the CLI and try the default encoding.

```sh
make
./bin/minbpe --version                 # minbpe 1.2.0
./bin/minbpe count 'hello world'        # 2
./bin/minbpe encode 'hello world'       # 15339 1917
./bin/minbpe decode 15339 1917          # hello world
```

To reproduce the [three-merge example](ALGORITHM.md#three-merges-by-hand),
train a Basic model and use it for both sides of a pipeline.

```sh
printf 'aaabdaaabac' | ./bin/minbpe train --type basic --vocab-size 259 --output tiny
./bin/minbpe encode --model tiny.model 'aaabdaaabac'  # 258 100 258 97 99
./bin/minbpe encode --model tiny.model 'aaabdaaabac' | ./bin/minbpe decode --model tiny.model
```

## Command line

Run `./bin/minbpe --help` for syntax. Put options before positional arguments.
All commands read standard input when you omit the input or pass
`--input -`. Use `--input FILE` to read a file, including its final newline.

| Command | Options and defaults | Result |
| --- | --- | --- |
| `train` | `--type regex` or `--type basic`, `--vocab-size 512`, `--output tokenizer` | Writes `tokenizer.model` and a readable `tokenizer.vocab`. Use `--force` to replace existing files. |
| `encode` | `--model NAME_OR_PATH`, `--allowed-special none`, optional quoted text | Prints space-separated decimal IDs on one line. Use `--` before text starting with a dash. |
| `count` | Same model, special-token and input options as `encode` | Prints the number of token IDs. |
| `decode` | `--model NAME_OR_PATH`, optional list of decimal IDs | Reads whitespace-separated IDs and writes the exact bytes, including any NULs, with no added newline. |

Training accepts a target of 256 to 131,072 tokens and stops early if no
pairs remain. The default Regex tokenizer respects word, number, punctuation
and whitespace boundaries. Basic can merge across those boundaries.

For registered special tokens, `none` encodes their spelling as ordinary
text, `none_raise` fails on a match and `all` emits their reserved IDs.

```sh
./bin/minbpe encode --allowed-special all 'hello<|endoftext|>'  # 15339 100257
./bin/minbpe train --input tests/taylorswift.txt --output lyrics
./bin/minbpe encode --model lyrics.model --input tests/taylorswift.txt > ids.txt
./bin/minbpe decode --model lyrics.model --input ids.txt > restored.txt
cmp tests/taylorswift.txt restored.txt
```

Add `--lines` to `encode`, `decode` or `count` to process independent records
from standard input or `--input FILE` with a single model load.

```sh
printf 'hello world\nhello\n' | ./bin/minbpe count --lines
# 2
# 1
./bin/minbpe encode --lines --input prompts.txt > tokens.txt
./bin/minbpe decode --lines --input tokens.txt
```

LF and CRLF delimit input records. Blank lines are empty records, and a
final line without LF is processed too. `encode` writes one ID list per
record and `count` writes one count per record. `decode` writes each decoded
record followed by LF. A decoded record can itself contain newline bytes.
Each line is tokenized independently, so adding per-line counts can differ
from encoding and counting the entire file. Line mode buffers at most one
input record at a time. If a record fails, earlier output may already have
been written and the diagnostic identifies the input line.

Without `--lines`, the CLI buffers the full input in memory. Input cannot contain a NUL byte. Regex and
all pretrained encodings require valid UTF-8. Diagnostics go to standard error. Exit status is
zero on success, 2 for invalid arguments and 1 for processing failures.

### Pretrained encodings

Version 1.2.0 includes all three encodings. Each works offline for single
inputs and batches with `--lines`. The default is still `cl100k_base`.
Use the same encoding for both directions because the IDs differ.

```sh
./bin/minbpe encode --model cl100k_base 'hello world'  # 15339 1917
./bin/minbpe encode --model o200k_base 'hello world'   # 24912 2375
./bin/minbpe encode --model r50k_base 'hello world'    # 31373 995
./bin/minbpe decode --model gpt2 31373 995             # hello world
./bin/minbpe decode --model o200k_base 24912 2375      # hello world
./bin/minbpe count --model o200k_base 'こんにちは世界'  # 2
```

| `--model` | File stem | Ordinary IDs | `<\|endoftext\|>` | `<\|endofprompt\|>` |
| --- | --- | ---: | ---: | ---: |
| `cl100k_base` or `gpt4` (default) | `gpt4` | 0–100255 | 100257 | 100276 |
| `o200k_base` | `o200k_base` | 0–199997 | 199999 | 200018 |
| `r50k_base` or `gpt2` | `r50k_base` | 0–50255 | 50256 | — |

Use `--allowed-special all` to recognize registered tokens when encoding
or counting. GPT-2 recognizes only `<|endoftext|>` and treats `<|endofprompt|>`
as ordinary text. Only `cl100k_base` registers the three fill-in-the-middle
tokens `<|fim_prefix|>`, `<|fim_middle|>` and `<|fim_suffix|>`.

The CLI looks for each model's `.model` and `.byteshuffle` files under the
install prefix's `share/minbpe/` or the checkout's `models/` directory.
Set `MINBPE_MODEL_DIR` to override this directory. For an explicit path
such as `--model models/o200k_base.model`, keep the matching
`o200k_base.byteshuffle` file beside the model.

## Library

### Files and structure

- **`minbpe/base.{c,h}`**  
  Base `Tokenizer` struct and shared logic:
  - pair-to-rank index and vocabulary construction
  - dense vocabulary for ordinary IDs and separate lookup for sparse special IDs
  - shared decoding, file reading and token rendering

- **`minbpe/encode.c`** applies learned merges. It scans short chunks and dense repeats in place, then uses an indexed priority queue for long chunks with sparse merges.

- **`minbpe/training.c`** tracks pair counts and updates only the pairs touching a changed token. Ties go to the first live occurrence in corpus order. Compact positions take 16 bytes per input byte in chunks of length two or more on the default build. Regex training stores chunk boundaries and reads directly from the original input.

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
  - pools pair counts over all chunks and merges within each chunk
  - supports **special tokens** registered with explicit IDs
  - exposes `allowed_special` modes (`"none"`, `"none_raise"`, `"all"`) during encoding

- **`minbpe/gpt4.{c,h}`**  
  Implements **`GPT4Tokenizer`** for all pretrained encodings. It wraps
  `RegexTokenizer`, loads the split pattern, merges and special tokens,
  and applies the model's byte permutation before encoding and its inverse
  when decoding. Training and saving are disabled for this wrapper.

- **`train.c`**  
  Small demo program that trains `BasicTokenizer` and `RegexTokenizer` on `tests/taylorswift.txt`, saves them under `models/basic*` and `models/regex*`, and prints total training time.

- **`tests/test_tokenizer.c`**  
  Self‑contained C test runner that exercises:
  - encode/decode identity for all tokenizers
  - the Wikipedia BPE example
  - special‑token handling
  - save/load round‑trip invariants
  - all pretrained encodings and their model files

---

### Dependencies

- **C compiler**: GCC or Clang with C99 support and GNU Make.
- **PCRE2** 10.30 or later provides `PCRE2_LITERAL` in `libpcre2-8`.

On Debian or Ubuntu, including Ubuntu on WSL, install the build dependencies
in the Linux shell.

```bash
sudo apt-get install build-essential pkg-config libpcre2-dev
```

On macOS (Homebrew):

```bash
brew install pkg-config pcre2
```

On MSYS2 / MinGW (Windows), the `Makefile` assumes the standard layout:

```bash
pacman -S mingw-w64-x86_64-pcre2
```

The `Makefile` will try to discover PCRE2 flags via `pkg-config` on POSIX systems and uses sensible defaults on MSYS2/MinGW.

---

### Building and installing

If you have a Git checkout, skip to the build step in its root directory.
To install from the v1.2.0 release on Linux or WSL, download
`minbpe-c-1.2.0.tar.gz` and `minbpe-c-1.2.0.tar.gz.sha256` from
[GitHub Releases](https://github.com/hyunussarioglu/minbpe-c/releases).
Save both files in the same directory. The checksum covers the uploaded
archive. GitHub generates a separate download labeled “Source code”.

```sh
sha256sum -c minbpe-c-1.2.0.tar.gz.sha256 &&
    tar -xzf minbpe-c-1.2.0.tar.gz &&
    cd minbpe-c-1.2.0
```

Build and test from the source directory. On Linux, WSL or macOS, install
under your user prefix and verify each encoding with the installed CLI.

```sh
make
make test
make install PREFIX="$HOME/.local"
minbpe_bin="$HOME/.local/bin/minbpe"
"$minbpe_bin" --version                                # minbpe 1.2.0
"$minbpe_bin" encode 'hello world'                     # 15339 1917
"$minbpe_bin" encode --model o200k_base 'hello world'  # 24912 2375
"$minbpe_bin" encode --model r50k_base 'hello world'   # 31373 995
```

To run `minbpe` by name in the current shell, use
`export PATH="$HOME/.local/bin:$PATH"`. If you run `make clean`, it removes
build products and the demo's Basic and Regex models under `models/`.

The default prefix is `/usr/local`. Packagers can stage the installation
with `make install DESTDIR="$PWD/stage" PREFIX=/usr`. The install includes
the CLI, `lib/libminbpe.a`, public headers under `include/minbpe`, all three model
pairs in `share/minbpe` and documentation in `share/doc/minbpe-c`.

To compile a C example below, save it as `example.c` and link it with the
static library and PCRE2. Adjust the prefix to match your installation.

```sh
prefix="$HOME/.local"
cc -std=c99 -I"$prefix/include" example.c -L"$prefix/lib" -lminbpe -lpcre2-8 -lm -o example
```

Run `make distcheck` in a clean Git checkout on Linux to build and test the
versioned source archive, its SHA-256 checksum and a staged installation.
See [RELEASING.md](RELEASING.md) for the release procedure.

### Upgrading to v1.2.0

Build in a fresh directory and install with the same `PREFIX` as before.
Check `minbpe --version` and try the commands above. If you set
`MINBPE_MODEL_DIR`, copy the new `.model` and `.byteshuffle` pairs there
or unset it to use the installed files.

- **From v1.1.0**, the default encoding, `gpt4` alias and `cl100k_base`
  files are unchanged. Existing `minbpe v1` models need no retraining.
  C function signatures and public struct layouts are unchanged. Relink
  static applications with the new `libminbpe.a` to use the new encodings.
- **From v1.0.0**, rebuild all C objects with the new headers and relink.
  The `Tokenizer` layout changed in v1.1.0. Update any bindings that mirror
  the structs. Custom special-token names must be valid UTF-8.

If your C code sizes buffers using `MAX_VOCAB_SIZE`, recompile against
the v1.2.0 headers. This limit now accommodates larger loaded vocabularies.
It counts entries, so sparse special IDs can exceed it. The training limit
remains 131,072 tokens.

### API and error handling

Each encoder call uses its own match data. Multiple threads can encode with the same tokenizer while it is read-only. Give training, loading, registration, direct edits and destruction exclusive access. PCRE2 uses JIT for the built-in patterns when available. To use the interpreter for all patterns, build with `make -B CFLAGS="-Wall -Wextra -O2 -std=c99 -DMINBPE_NO_JIT"`.

Basic and Regex training, special-token registration, model loading and saving return `bool`. A failed training, registration or load leaves the previous tokenizer usable. Successful retraining replaces the old merges and keeps registered specials if their IDs still fit. Empty training input produces a byte-only model, plus any registered specials.

- Training and the original `*_tokenizer_encode` functions take NUL-terminated C strings. Regex and pretrained tokenizers expect valid UTF-8. Custom patterns preserve unmatched spans as separate chunks. PCRE2's `\C` byte escape is disabled to keep matches on character boundaries.
- With the original functions, free successful encode and decode results with `free()`. An empty encoding has a non-NULL buffer and length zero. On failure, encoding returns `NULL` and sets the output length to zero. Decoding an unknown ID returns `NULL`.
- Training accepts vocabulary sizes from 256 through 131,072. The combined size of expanded token bytes defaults to 64 MiB to bound model expansion. You can override `MAX_VOCAB_BYTES` when compiling.
- Load a [pretrained model pair](#pretrained-encodings) with `gpt4_tokenizer_load` before encoding or decoding. It checks the split pattern, special tokens, merge count (100,000 for `cl100k_base`, 199,742 for `o200k_base` and 50,000 for `r50k_base`) and a permutation of all 256 bytes. Each decoder accepts ordinary and special IDs in the same sequence.

### Length-aware C API and batch encoding

Use `*_tokenizer_encode_n` for a buffer that contains NUL bytes or has no
terminator. Basic accepts arbitrary bytes. Regex and pretrained tokenizers accept UTF-8,
including U+0000. The CLI still rejects NUL bytes in input.

| Operation | Basic example | Result |
| --- | --- | --- |
| Encode one buffer | `basic_tokenizer_encode_n(tok, data, len, &ids, &n)` | `n` token IDs |
| Decode IDs | `basic_tokenizer_decode_n(tok, ids, n, &text, &len)` | `len` bytes plus a trailing NUL |
| Encode independent rows | `basic_tokenizer_encode_batch(tok, rows, count, &batch, &failed)` | One ID array and `count + 1` offsets |

For `RegexTokenizer` and `GPT4Tokenizer`, change the prefix to `regex_` or `gpt4_` and pass
[`allowed_special`](#special-tokens-and-id-ranges) after the input length
or row count when encoding. For example, use
`gpt4_tokenizer_encode_n(tok, data, len, "none", &ids, &n)`.

These calls return a [`MinbpeStatus`](minbpe/base.h). Check for `MINBPE_OK`
and use `minbpe_status_string(status)` for a static error message.
On failure the function clears the outputs and discards any partial batch.
The optional `failed` index identifies the failing row, starting at zero.
It is `SIZE_MAX` on success or for a batch-wide error.

Inputs are borrowed for the call. A `NULL` input pointer is valid only
with a zero length. Free individual results with `free()` even when empty.
For batches, row `i` starts at `batch.offsets[i]` and ends just before
`batch.offsets[i + 1]`. Release the whole batch with `minbpe_batch_free`
before reusing it.

This example prints `3`, `0` and `2` on separate lines. The first row
contains a NUL, so use the decoded byte count instead of `strlen`.

```c
#include <minbpe/basic.h>
#include <stdio.h>
#include <stdlib.h>

int main(void) {
    BasicTokenizer *tok = basic_tokenizer_create();
    if (!tok) return 1;
    const MinbpeText rows[] = {{"a\0b", 3}, {NULL, 0}, {"hi", 2}};
    MinbpeBatch batch = {0};
    size_t failed;
    MinbpeStatus status = basic_tokenizer_encode_batch(tok, rows, 3, &batch, &failed);
    if (failed != SIZE_MAX) fprintf(stderr, "Failed at row %zu\n", failed);

    for (size_t i = 0; i < batch.count; i++) {
        size_t start = batch.offsets[i];
        size_t n = batch.offsets[i + 1] - start;
        char *text;
        size_t len;
        status = basic_tokenizer_decode_n(tok, batch.ids + start, n, &text, &len);
        if (status != MINBPE_OK) break;
        printf("%zu\n", len);
        free(text);
    }
    if (status != MINBPE_OK) fprintf(stderr, "%s\n", minbpe_status_string(status));
    minbpe_batch_free(&batch);
    basic_tokenizer_destroy(tok);
    return status != MINBPE_OK;
}
```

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

See [third-party notices](THIRD_PARTY_NOTICES.md) for the source and license of the test corpus.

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

### Comparing pretrained encodings with tiktoken

All three encodings use the existing `GPT4Tokenizer` C API. This example
compares `o200k_base` with [tiktoken](https://github.com/openai/tiktoken).
For `cl100k_base`, use `tiktoken.get_encoding("cl100k_base")` in Python
and load `models/gpt4.model` and `models/gpt4.byteshuffle` in C.
For GPT-2, use `tiktoken.get_encoding("r50k_base")` and load
`models/r50k_base.model` and `models/r50k_base.byteshuffle`.

```python
import tiktoken

text = "hello123!!!? (안녕하세요!) 😉"
enc = tiktoken.get_encoding("o200k_base")
print(enc.encode(text))
# [24912, 7633, 10880, 30, 350, 14307, 171731, 19406, 47942]
```

The C example uses the model and byte permutation included in `models/`.

```c
#include "minbpe/gpt4.h"
#include <stdio.h>
#include <stdlib.h>

int main(void) {
    const char *text = "hello123!!!? (안녕하세요!) 😉";

    GPT4Tokenizer *tok = gpt4_tokenizer_create();
    if (!gpt4_tokenizer_load(tok, "models/o200k_base.model",
                            "models/o200k_base.byteshuffle")) {
        fprintf(stderr, "Failed to load o200k_base.\n");
        gpt4_tokenizer_destroy(tok);
        return 1;
    }

    size_t ids_len;
    int *ids = gpt4_tokenizer_encode(tok, text, "none", &ids_len);
    if (!ids) {
        gpt4_tokenizer_destroy(tok);
        return 1;
    }

    for (size_t i = 0; i < ids_len; i++) {
        printf("%d ", ids[i]);
    }
    printf("\n");

    gpt4_tokenizer_destroy(tok);
    free(ids);
    return 0;
}
```

For literal special-token spellings, compare C mode `"none"` with Python's
`enc.encode_ordinary(text)`. To recognize them, use `"all"` in C and
`enc.encode(text, allowed_special="all")` in Python.

#### Rebuilding the pretrained models

The repository includes all six model files. To reproduce them from
OpenAI's published ranks, run the following from the repository root.
The [exporter](tools/export_model.py) uses the Python standard library and
checks the [published SHA-256 digest](THIRD_PARTY_NOTICES.md#tokenizer-data)
for the requested encoding before writing either file.

```sh
(
    set -e
    out=$(mktemp -d)
    base=https://openaipublic.blob.core.windows.net/encodings
    for name in cl100k_base o200k_base r50k_base; do
        curl -fsSL "$base/$name.tiktoken" -o "$out/$name.tiktoken"
        python3 tools/export_model.py "$name" "$out/$name.tiktoken" "$out"
    done
    for stem in gpt4 o200k_base r50k_base; do
        cmp "$out/$stem.model" "models/$stem.model"
        cmp "$out/$stem.byteshuffle" "models/$stem.byteshuffle"
    done
    echo "All six files matched in $out"
)
```

`make test-tiktoken` automates these comparisons using the reference
tokenizer's cached ranks. The original two-argument `tools/export_o200k.py`
command still works.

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

In the example above with `vocab_size = 32768`, the largest merge token ID will be 32767, so 32768 is the first available special ID. IDs can be sparse. Register up to 16 unique names and IDs. Each name must be valid UTF-8, contain 1–63 bytes and fit on one line. Spaces are allowed. Regex and pretrained tokenizers support these modes.

- `"none"` or `NULL` treats special token strings as ordinary text.
- `"none_raise"` rejects any registered special token. The new functions return `MINBPE_DISALLOWED_SPECIAL` and the original encoders return `NULL`.
- `"all"` splits on special tokens and emits their IDs directly.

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

The C tests and POSIX shell integration tests live in the [tests directory](tests/).

They cover:

- **Basic/Regex/GPT‑4 encode–decode identity** on several inputs (including file‑backed text).
- **Wikipedia BPE example** for both `BasicTokenizer` and `RegexTokenizer`.
- **Special‑token handling** for GPT‑4 style tokens (`<|endoftext|>`, FIM tokens, etc.).
- **Save/load invariants** with and without special tokens.
- Exact reference IDs for all pretrained encodings, mixed special tokens and Unicode whitespace.
- Explicit byte lengths, embedded NULs, batch boundaries and error reporting.
- Empty inputs, repeated training, overlapping merges, custom regex gaps and failed model loads.
- CLI pipelines, byte-exact decoding, model selection, invalid arguments and overwrite protection.

Run `make test` for a normal build or `make sanitize` with GCC or Clang on Linux.

#### Check compatibility with tiktoken

`make test` runs offline and includes examples for each encoding covering
ordinary text, special tokens and batch boundaries. For a full comparison
on Linux, run the following commands in a Python environment. The first run
may download all three reference encodings.

```sh
python3 -m pip install tiktoken==0.14.0
make test-tiktoken
```

[The reference test](tests/test_tiktoken.py) checks every assigned ID,
including tokens that contain only part of a UTF-8 character. It also
checks rejection of every unused ID within each vocabulary.

| Encoding | IDs checked byte for byte | Unused IDs rejected |
| --- | ---: | ---: |
| `cl100k_base` | 100,261 | 16 |
| `o200k_base` | 200,000 | 19 |
| `r50k_base` | 50,257 | 0 |

For each encoding the test runs 5,023 independent rows in both `none` and `all` modes.
It compares every ID and row offset with tiktoken, then checks each decoded
row against the original bytes. Cases include multilingual text, NULs,
emoji, long runs and special-token spellings split between adjacent rows.
GitHub Actions runs this check separately on pull requests and manual runs.

### Benchmarks

The pretrained encoding benchmarks below use `cl100k_base`.

#### Native batch encoding

[The C benchmark](benchmarks/batch.c) compares 10,000 calls to
`gpt4_tokenizer_encode_n` with one call to `gpt4_tokenizer_encode_batch`
on the same 10,000 inputs. Both paths keep the results until the entire
batch is ready. Timings include output allocation and exclude model loading,
input preparation, verification and cleanup.

| 10,000 rows | Tokens | Scalar calls | One batch |
| --- | ---: | ---: | ---: |
| 42-byte prompt, `none` | 90,000 | 12.62 ms | 11.33 ms |
| Mixed short rows, `all` | 65,000 | 6.33 ms | 5.84 ms |

The prompt is the same one used in the CLI benchmark below. The mixed case
cycles through eight inputs including empty text, an embedded NUL, a special
token, Chinese, Turkish, emoji, C code and JSON. These results describe short,
repeated inputs on one Linux CPU. The benchmark alternates which path runs
first and checks every ID and offset after each pair of runs. Each invocation
reports the median of seven runs after a warm-up. The table shows the median
of three invocations. The small differences can reverse between runs,
especially for mixed inputs. Run `make benchmark-batch` to measure your machine.

#### Reusing compiled PCRE2 patterns

In a Linux benchmark, encoding 10,000 short prompts with `--lines` took **42 ms**, down from **260 ms** at [`6a17c30`](https://github.com/hyunussarioglu/minbpe-c/commit/6a17c30c28da11d1f1024b8829830c76bd2ce45c). Both builds loaded the model once per batch. The optimized build reused its compiled split pattern for every line and used PCRE2 JIT for the built-in pattern.

| Workload | Before | After | Speedup |
| --- | ---: | ---: | ---: |
| Encode one 42-byte prompt via the C API | 22.45 µs | 1.96 µs | 11.4× |
| `encode --lines`, 10,000 prompts | 259.76 ms | 42.19 ms | 6.2× |
| `count --lines`, 10,000 prompts | 258.58 ms | 35.26 ms | 7.3× |

The API row measures a single call through `ctypes` with the model already loaded. The CLI rows include process startup, model loading, pipes and output formatting. Each line contains the same nine-token prompt. The benchmark checks every output line against the C API.

#### Comparison with tiktoken

Both Python interfaces take a `str` and return a `list[int]` for encoding, then reverse those types for decoding. The minbpe-c measurements include the benchmark's `ctypes` adapter, UTF-8 conversions, Python list and buffer creation, and freeing C results. The reference uses `tiktoken` 0.14.0 with `cl100k_base.encode_ordinary` and `decode`. **All 232,826 token IDs matched** across the nine inputs, and every decoded result reproduced the input bytes.

Median milliseconds per call, lower is better.

| Input | UTF-8 bytes | Tokens | minbpe-c encode | tiktoken encode | minbpe-c decode | tiktoken decode |
|---|---:|---:|---:|---:|---:|---:|
| Short prompt | 42 | 9 | 0.002844 | 0.003365 | 0.002624 | 0.000871 |
| Bundled article | 185,767 | 49,297 | 9.965 | 23.921 | 2.323 | 2.732 |
| Generated C source | 164,778 | 60,440 | 5.538 | 23.967 | 1.964 | 1.831 |
| Multilingual and emoji | 108,544 | 46,080 | 4.171 | 8.744 | 1.500 | 1.052 |
| JSON Lines | 158,207 | 53,296 | 5.095 | 18.917 | 1.887 | 1.606 |
| Random letters, 1 KiB | 1,024 | 557 | 0.051 | 0.088 | 0.017 | 0.016 |
| Random letters, 8 KiB | 8,192 | 4,420 | 0.941 | 1.310 | 0.176 | 0.192 |
| Random letters, 32 KiB | 32,768 | 17,703 | 5.093 | 6.822 | 0.768 | 0.925 |
| Repeated `a`, 8 KiB | 8,192 | 1,024 | 0.097 | 1.434 | 0.033 | 0.020 |

In this run, minbpe-c encoded the larger inputs faster. Decoding performance varied by input. Results depend on the text, machine and language bindings. Treat small differences, especially timings of a few microseconds, as noise.

#### Long chunks before and after v1.0.0 optimizations

The v1.0.0 encoder took **4.23 ms** to encode 32,768 uninterrupted random letters, down from **391.58 ms** in [`52f7412`](https://github.com/hyunussarioglu/minbpe-c/commit/52f7412534262508a605741096e5c93fe30c681b). The same change made little difference to a long run of one letter, where a linear pass already merges many pairs at once.

These timings isolate the minbpe-c encode call through `ctypes`, with UTF-8 input ready and the result still in C memory. They exclude converting the output to Python and freeing it. The speedups compare the two C builds.

| Input | Encode at `52f7412` (ms) | New encode (ms) | Speedup |
|---|---:|---:|---:|
| Random letters, 1 KiB | 1.496 | 0.0824 | 18.1× |
| Random letters, 8 KiB | 39.908 | 0.955 | 41.8× |
| Random letters, 32 KiB | 391.583 | 4.233 | 92.5× |
| Repeated `a`, 8 KiB | 0.109 | 0.105 | 1.04× |

Long chunks with infrequent winning pairs use a min-heap ordered by merge rank, then by position. Each merge updates only its neighbors. The heap and links need about 20 bytes of scratch memory per remaining token on this build. Short chunks and dense repeats use the in-place scan, which also serves as a fallback when the heap cannot be allocated or indexed.

#### Training memory

The [memory benchmark](benchmarks/training_memory.c) trains a 512-token vocabulary on 16 concatenated copies of the article (2,972,272 bytes). Peak resident set size (RSS) includes the input, tokenizer and process overhead. Each number is the median of three fresh Linux processes measured with `getrusage`. Both trainers produced byte-identical `.model` files to the baseline on the single-article demo.

| Trainer | Peak RSS at `52f7412` | New peak RSS | Reduction |
|---|---:|---:|---:|
| Basic | 117.70 MiB | 49.57 MiB | 57.9% |
| Regex | 138.20 MiB | 52.07 MiB | 62.3% |

The default trainer uses 32-bit positions for up to 4,294,967,295 bytes across chunks longer than one byte, subject to available memory. For larger corpora on 64-bit systems, rebuild with `make -B CFLAGS="-O2 -std=c99 -DMINBPE_WIDE_POSITIONS"`. This doubles the position record from 16 to 32 bytes. The pair index and regex boundaries require additional memory.

#### Reproduce the measurements

The test machine ran Debian 13 on an AMD EPYC 9V74 cloud CPU with GCC 14.2 (`-O2 -std=c99`), PCRE2 10.46 and Python 3.12.14. The timing runs used one logical CPU, one warm-up and seven measured calls per case. Input generation and result validation are outside the timers. The CLI measurements include model loading.

[The script](benchmarks/compare.py) uses the bundled article, a fixed prompt, generated C functions and JSON records, and a repeated line of Turkish, Chinese, Japanese, Korean and emoji. The random cases are prefixes of one lowercase ASCII string generated with seed 42. The script prints tab-separated latency and throughput (decimal MB/s of original UTF-8 data) and stops on any ID or round-trip mismatch.

```bash
# Linux, offline with the Python standard library
make bin/minbpe benchmark BENCH_ARGS="--suite --train --batch-cli ./bin/minbpe"
make benchmark-batch
make benchmark-memory

# Optional Python comparison. The first run may download cl100k_base.
python3 -m pip install tiktoken==0.14.0
make bin/minbpe benchmark BENCH_ARGS="--suite --tiktoken --train --batch-cli ./bin/minbpe"
```

The `minbpe-c` rows time the native API calls. Compare the `minbpe-c-python` and `tiktoken` rows for equivalent Python inputs and outputs. The optional `--train` flag times training on one copy of the article.

<details>
<summary>Compare batch performance before and after PCRE2 reuse</summary>

From a Git checkout, build both revisions and run the same benchmark script on a CPU available to your process.

```bash
cpu=2
before=$(mktemp -d)
git archive 6a17c30 | tar -x -C "$before"
make -C "$before" bin/minbpe libminbpe.so
make bin/minbpe libminbpe.so
taskset -c "$cpu" python3 benchmarks/compare.py --suite --library "$before/libminbpe.so" --batch-cli "$before/bin/minbpe"
taskset -c "$cpu" python3 benchmarks/compare.py --suite --batch-cli ./bin/minbpe
```

</details>

<details>
<summary>Compare long chunks and training memory with the earlier C build</summary>

Run from the repository root after building the current version. Pick a CPU available on your machine.

```bash
cpu=2
before=$(mktemp -d)
git archive 52f7412 | tar -x -C "$before"
make -C "$before" libminbpe.so
cc -O2 -std=c99 -I"$before" benchmarks/training_memory.c "$before"/minbpe/*.c -lpcre2-8 -lm -o "$before/rss"
make libminbpe.so benchmarks/training_memory
taskset -c "$cpu" python3 benchmarks/compare.py --suite --train --library "$before/libminbpe.so"
taskset -c "$cpu" python3 benchmarks/compare.py --suite --train --tiktoken
for run in 1 2 3; do
    for trainer in basic regex; do
        "$before/rss" "$trainer"
        ./benchmarks/training_memory "$trainer"
    done
done
```

</details>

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

### License and data

The original minbpe-c code is distributed under the [MIT License](LICENSE).
See [third-party notices](THIRD_PARTY_NOTICES.md) for upstream software licenses,
the pretrained model source and Wikipedia text attribution.

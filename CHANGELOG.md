# Changelog

## Unreleased

- Use `--model o200k_base` or `--model r50k_base` (alias `gpt2`) for offline
  encoding, counting and decoding, including `--lines`. The default remains
  `cl100k_base`, selectable by either `--model cl100k_base` or `--model gpt4`.
- Load the new model pairs through `gpt4_tokenizer_load` for single inputs
  and batches. The public struct layout, training limit and `minbpe v1`
  file format are unchanged.
- Install all three pretrained model pairs and the [roadmap](ROADMAP.md).
  `make distcheck` exercises each through the installed CLI and C library.
- Rebuild all three models with [the exporter](tools/export_model.py).
  `make test-tiktoken` checks that the files reproduce byte for byte and
  verifies each vocabulary and batch results.

## 1.1.0

This release adds token counting and batch processing to the CLI, speeds up
repeated encoding and lets C callers work with explicit byte lengths.

### Upgrading from 1.0.0

- **Recompile and relink C applications.** The public `Tokenizer` struct now
  owns a compiled PCRE2 pattern. Its size and the layout of structs that
  embed it have changed. Update any bindings that mirror these structs.
  Existing public function signatures are unchanged.
- Build with PCRE2 10.30 or later for `PCRE2_LITERAL` support.
- The `minbpe v1` model format and bundled `cl100k_base` files are unchanged.
  Registration and loading now reject special-token names with invalid UTF-8.

### Command line and C API

- Add a `count` command that uses the same model and special-token policy as
  `encode`.
- Process independent lines with `encode --lines`, `decode --lines` and
  `count --lines`, loading the model once per invocation.
- Add `*_tokenizer_encode_n`, `*_tokenizer_decode_n` and `*_tokenizer_encode_batch`
  for Basic, Regex and GPT-4. The new calls preserve embedded NUL bytes and
  return a `MinbpeStatus`. Use `minbpe_status_string` for diagnostics and
  `minbpe_batch_free` to release batch results.
- Report specific encoding and decoding errors in the CLI. For record
  errors, the CLI reports a line number and the C API can return a zero-based
  row index.

### Performance and verification

- Reuse compiled PCRE2 patterns for encoding and training. The built-in
  pattern uses JIT when available. See the [benchmarks](README.md#benchmarks)
  for short prompts, CLI throughput and native batch timings.
- Check the complete `cl100k_base` vocabulary and batch results against
  tiktoken with `make test-tiktoken`. The standard tests stay offline.
- Compare native scalar and batch encoding with `make benchmark-batch`.

## 1.0.0

First versioned release of minbpe-c. The [release checklist](RELEASING.md)
describes how to validate the source archive and publish the tag.

### Command line and library

- Train Basic and Regex tokenizers, encode text and decode IDs with
  `minbpe`. Read from a file or a pipe and select the bundled `cl100k_base`
  model or a saved tokenizer.
- Build a static C99 library and install the CLI, public headers, model
  data, license and documentation under a configurable prefix.
- Inspect the BPE algorithm and its tie-breaking rules in
  [ALGORITHM.md](ALGORITHM.md).

### Correctness and performance

- Validate model files, byte permutations and special-token IDs. A failed
  load or training attempt preserves the previously usable model.
- Update pair counts incrementally during training and use a priority queue
  for long chunks with sparse merges. See the [benchmarks](README.md#benchmarks)
  for measured throughput, peak training memory and comparisons with tiktoken.
- Test the C API, CLI, sanitizer builds, source archive and installed library.

### Compatibility

The model header remains `minbpe v1`. Existing valid models use the same
merge order and ID assignments. Rebuild applications using pre-release
headers. Training, registration, loading and saving return success flags for
the supported operations. Check these results before using the tokenizer.
The installed library is static and applications must also link PCRE2.

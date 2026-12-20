# Changelog

## Unreleased

- Add a `count` command that uses the same model and special-token policy as
  `encode`.
- Process independent lines with `encode --lines`, `decode --lines` and
  `count --lines`, loading the model once per invocation.
- Reuse compiled PCRE2 patterns for encoding and training. The built-in
  pattern uses JIT when available. Rebuild C applications against the new
  headers because `Tokenizer` now owns a compiled pattern pointer.
- Add `*_tokenizer_encode_n`, `*_tokenizer_decode_n` and `*_tokenizer_encode_batch`
  for Basic, Regex and GPT-4. The new calls preserve embedded NUL bytes and
  return a `MinbpeStatus`. Batch errors can identify the failing row.
- Report specific encoding and decoding errors in the CLI. Reject malformed
  UTF-8 in special-token names during registration and model loading.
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

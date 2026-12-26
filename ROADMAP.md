# minbpe-c roadmap

The [changelog](CHANGELOG.md) records what has shipped. Future versions
describe planned work and have no fixed release dates.

| Version | Status | Focus |
| --- | --- | --- |
| [v1.1.0](https://github.com/hyunussarioglu/minbpe-c/releases/tag/v1.1.0) | Released | Batch processing, token counting, performance and C API improvements |
| [v1.2.0](CHANGELOG.md#120) | Release preparation | Additional pretrained tokenizers including `o200k_base` and `r50k_base` |
| v1.3.0 | Planned | Large-corpus training and further memory optimizations |
| v1.4.0 | Planned | Official Python bindings |

## v1.2.0

- [x] Add offline `o200k_base` support to the CLI and C API. Keep
  `cl100k_base` as the default and preserve the `gpt4` alias.
- [x] Add `r50k_base` for GPT-2 and expose the `gpt2` CLI alias.
- [x] Support each encoding's split rules, merge ranks, byte permutation
  and special tokens in single inputs and batches.
- [x] [Reproduce the model files](README.md#rebuilding-the-pretrained-models)
  and verify token IDs, decoded bytes and batch boundaries against `tiktoken`.
- [x] Test each encoding from a source build and through the installed CLI
  and C library.
- [x] [Prepare and test the v1.2.0 release PR](RELEASING.md#prepare-the-release-pr).
- [ ] [Verify the merged commit](RELEASING.md#verify-the-merged-commit), then
  [tag and publish v1.2.0](RELEASING.md#tag-and-publish).

## v1.3.0

- Measure training time and peak memory as corpus size grows for both
  Basic and Regex tokenizers.
- Reduce training memory while preserving merge order, tie-breaking and
  compatibility with saved models.

## v1.4.0

- Expose the C library through an installable Python package.
- Cover encoding, decoding, batches and errors with the same reference
  examples used by the C implementation.

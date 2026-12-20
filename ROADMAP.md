# minbpe-c roadmap

The [changelog](CHANGELOG.md) records what has shipped. Future versions
describe planned work and have no fixed release dates.

| Version | Status | Focus |
| --- | --- | --- |
| [v1.1.0](https://github.com/hyunussarioglu/minbpe-c/releases/tag/v1.1.0) | Released | Batch processing, token counting, performance and C API improvements |
| v1.2.0 | In development | Additional pretrained tokenizers, starting with `o200k_base` |
| v1.3.0 | Planned | Large-corpus training and further memory optimizations |
| v1.4.0 | Planned | Official Python bindings |

## v1.2.0

- Let CLI and C users select `o200k_base` for offline encoding and decoding.
  Keep `cl100k_base` as the default and preserve the `gpt4` alias.
- Support each encoding's split rules, merge ranks, byte permutation and
  special tokens in single inputs and batches.
- Document how to reproduce the model files and verify token IDs, decoded
  bytes and batch boundaries against `tiktoken`.
- Check that both encodings work from a source build and an installed copy.

## v1.3.0

- Measure training time and peak memory as corpus size grows for both
  Basic and Regex tokenizers.
- Reduce training memory while preserving merge order, tie-breaking and
  compatibility with saved models.

## v1.4.0

- Expose the C library through an installable Python package.
- Cover encoding, decoding, batches and errors with the same reference
  examples used by the C implementation.

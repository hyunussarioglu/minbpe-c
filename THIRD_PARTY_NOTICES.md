# Third-party notices

The [project license](LICENSE) covers the original minbpe-c code.

## Software

- [minbpe](https://github.com/karpathy/minbpe) by Andrej Karpathy is the Python reference for this C port and its tests. [MIT license](https://github.com/karpathy/minbpe/blob/master/LICENSE).
- [tiktoken](https://github.com/openai/tiktoken) provides the reference encoding definition and token IDs for the compatibility tests and benchmarks. [MIT license](https://github.com/openai/tiktoken/blob/main/LICENSE).
- [PCRE2](https://github.com/PCRE2Project/pcre2) is an external dependency for regular expressions. See its [BSD 3-Clause license with the PCRE2 exception](https://github.com/PCRE2Project/pcre2/blob/main/LICENCE.md).

### MIT notices for minbpe and tiktoken

```text
MIT License

Copyright (c) 2024 Andrej
Copyright (c) 2022 OpenAI, Shantanu Jain

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Tokenizer data

The [exporter](tools/export_model.py) converts OpenAI's token ranks to
merge pairs (`.model`) and byte permutations (`.byteshuffle`) under
`models/`. The split rules, special tokens and SHA-256 digests come from
[OpenAI's tiktoken 0.14.0 encoding definitions](https://github.com/openai/tiktoken/blob/0.14.0/tiktoken_ext/openai_public.py).
The exporter verifies the digest of each original rank file before conversion.

| Original rank file | File stem | SHA-256 |
| --- | --- | --- |
| [cl100k_base.tiktoken](https://openaipublic.blob.core.windows.net/encodings/cl100k_base.tiktoken) | `gpt4` | `223921b76ee99bde995b7ff738513eef100fb51d18c93597a113bcffe865b2a7` |
| [o200k_base.tiktoken](https://openaipublic.blob.core.windows.net/encodings/o200k_base.tiktoken) | `o200k_base` | `446a9538cb6c348e3516120d7c08b09f57c36495e2acfffe59a5bf8b0cfb1a2d` |
| [r50k_base.tiktoken](https://openaipublic.blob.core.windows.net/encodings/r50k_base.tiktoken) | `r50k_base` | `306cd27f03c1a714eca7108e03d66b7dc042abe8c258b44c199a7ed9838dd930` |

## Wikipedia text

The following text is credited to Wikipedia contributors and shared under
[Creative Commons Attribution-ShareAlike 4.0 International](https://creativecommons.org/licenses/by-sa/4.0/).

- `tests/taylorswift.txt` contains a plain-text copy of [Taylor Swift](https://en.wikipedia.org/wiki/Taylor_Swift) from 16 February 2024 at 11:33 UTC ([article history](https://en.wikipedia.org/w/index.php?title=Taylor_Swift&action=history)). It matches [minbpe's test corpus](https://github.com/karpathy/minbpe/blob/master/tests/taylorswift.txt) with the final newline removed.
- The `llama_text` fixture in `tests/test_tokenizer.c` adapts an excerpt from [Llama](https://en.wikipedia.org/wiki/Llama) ([article history](https://en.wikipedia.org/w/index.php?title=Llama&action=history)) with special tokens inserted, following [minbpe's tokenizer tests](https://github.com/karpathy/minbpe/blob/master/tests/test_tokenizer.py).

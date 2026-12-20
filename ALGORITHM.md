# How byte pair encoding works in minbpe-c

Byte pair encoding (BPE) gives a frequent pair of adjacent tokens a single
new ID. **Training** learns an ordered list of these merges. **Encoding**
applies the list to new text. **Decoding** joins the bytes behind the IDs.

## Three merges by hand

Train [`BasicTokenizer`](minbpe/basic.c#L19) on `aaabdaaabac` with a target
vocabulary of 259. The first 256 IDs cover every possible byte, leaving room
for three merges. Here `a`, `b`, `c`, and `d` start with IDs 97, 98, 99, and 100.

At each step, choose the most frequent adjacent pair. Break ties by first
occurrence in the current sequence. Merge from left to right, skipping
overlaps. Spaces in the last column separate tokens.

| Step | Winning pair | Count | New ID | Tokens after replacement |
| --- | --- | ---: | --- | --- |
| 1 | `(97, 97)` | 4 | 256 = `aa` | `aa a b d aa a b a c` |
| 2 | `(256, 97)` | 2 | 257 = `aaa` | `aaa b d aaa b a c` |
| 3 | `(257, 98)` | 2 | 258 = `aaab` | `aaab d aaab a c` |

**Why four matches but only two replacements?** Each `aaa` contains two
overlapping copies of `aa`. Merging the first uses the middle byte, leaving
one `a` free.

**Why does 257 mean `aaa`?** After step 1, both `(aa, a)` and `(a, b)` occur
twice. The first pair starts one token earlier, so it wins. The final IDs
are **`[258, 100, 258, 97, 99]`**.

## Where can a merge happen?

BPE starts with one token per byte. For example, `é` (U+00E9) is one Unicode
code point but takes two UTF-8 bytes, `0xC3` and `0xA9`. A token can hold just
part of a character.

- **Basic** treats the entire input as one chunk. Any adjacent bytes can pair.
- **Regex** uses [`visit_chunks`](minbpe/regex.c#L99) to split valid UTF-8
  with PCRE2. The pattern `[a-z]+` splits `ab--cd` into `ab`, `--`, and `cd`.
  The unmatched gap survives as its own chunk. Training pools counts across
  chunks, but a pair can never cross a boundary. The two hyphens can merge
  with each other, while `b` and the first hyphen stay separate.
- **GPT-4** [loads](minbpe/gpt4.c#L69) the split pattern and merges from the pretrained
  [`cl100k_base` model](models/gpt4.model). Its [byte permutation](models/gpt4.byteshuffle)
  maps each byte to a starting ID. A space (byte 32) becomes ID 220.
  The first merge combines two spaces into ID 256.

Regex and GPT-4 tokenizers keep the compiled PCRE2 pattern with the model.
Encoding and training reuse that code and allocate separate match data for
each call. The built-in pattern uses PCRE2's just-in-time compiler when
available. Custom patterns use the interpreter. Each new subject, including
the text after a special token, starts with UTF-8 validation.

For Regex and GPT-4, [`encode_row`](minbpe/regex.c#L292) handles registered
special tokens before splitting ordinary text. `"all"` emits the longest
match at each position as one explicit ID. `"none"` treats the spelling as
ordinary text. `"none_raise"` rejects input containing a registered special.

## How training updates counts

[`tokenizer_train_chunks`](minbpe/training.c#L185) gives each byte in a
multi-byte chunk a fixed slot. One set of links follows the surviving tokens
within each chunk. Another connects occurrences of the same pair across
the corpus. A hash table finds each pair's record, and a max-heap keeps the
[winning pair](minbpe/training.c#L40) at the top.

When [`merge_occurrences`](minbpe/training.c#L162) turns `P A B Q` into
`P X Q`, it reuses the slot for `A`. It removes the occurrences `P A`, `A B`,
and `B Q`, then adds `P X` and `X Q`. All other counts stay the same.
Training stops at the vocabulary target or when no pairs remain.

Each replacement removes one token. With `N` participating bytes and at most
`D` distinct active pairs, heap updates take `O(N log(D + 1))` time in total.
Hash lookups take constant time on average.

The default build uses 16 bytes per slot plus the pair index and, for
Regex, chunk boundaries. For more than `UINT32_MAX` participating bytes,
`MINBPE_WIDE_POSITIONS` enables 32-byte slots on typical 64-bit systems.

## How encoding applies the rules

An earlier rule has a lower **rank**, equal here to its output ID.
[`encode_chunk`](minbpe/encode.c#L119) looks up adjacent pairs and applies
the lowest available rank first, even if another pair occurs more often.
Each rule refers only to earlier IDs. A merge can therefore enable only
later rules. Applying equal-rank matches from left to right gives the same
result whether we process them in batches or one at a time.

- **Short chunks or frequent pairs.** A scan finds the best rank, then a
  second pass merges its non-overlapping occurrences in place. Each round
  takes linear time in the remaining token count and needs no extra buffer.
- **Long chunks with sparse matches.** With `n >= 128` remaining tokens and
  fewer than `n / 16` matches (integer division), [`encode_long`](minbpe/encode.c#L75)
  uses a min-heap ordered by rank, then leftmost position. Each replacement
  updates only neighboring candidates. The heap path takes `O(n log n)` time
  with average constant-time lookups and about 20 extra bytes per remaining
  token. If allocation fails or positions exceed 32 bits, scans finish the
  chunk. Repeated scans can take quadratic time when few tokens merge per round.

### Encoding a batch

[`encode_records`](minbpe/encode.c#L161) reserves space for at most one ID
per input byte. It encodes each row independently into the same array and
records the running ID count after each row. Empty rows repeat the previous
offset. Regex and GPT-4 reuse the call's match data across rows, starting
a fresh UTF-8 check for each subject. Neither merges nor special tokens
can cross a row boundary.

## Saving and decoding

In the example's [v1 model](minbpe/model.c#L103), the blank second line holds
Basic's empty regex pattern. The zero means there are no special tokens.
Each remaining line gives a merge's two input IDs. Output IDs start at 256
and follow file order.

```text
minbpe v1

0
97 97
256 97
257 98
```

Models with specials list one name and ID per line after the count. The
companion `.vocab` file is for inspection. Loading the `.model` rebuilds the
[pair index and expanded vocabulary](minbpe/base.c#L287). Each merge
concatenates its children's bytes once, so ID 258 already contains `aaab`.

[`decode_ids`](minbpe/base.c#L379) validates the IDs, measures the output,
then copies each entry into one buffer. GPT-4 reverses the byte permutation
for ordinary tokens and copies special tokens literally. Joining the five
entries in our example recovers `aaabdaaabac`. The `*_tokenizer_decode_n`
functions report the exact byte count, including embedded NULs and excluding
the extra terminator.

## Check the implementation

In [the test suite](tests/test_tokenizer.c), `test_training_against_recount`
checks each training choice against a fresh count. `test_long_encoding`
compares the encoder with a simple loop over every rule in rank order.
`test_regex_training_boundaries` checks the handling of gaps, and
`test_gpt4_reference_ids` checks exact IDs against recorded `cl100k_base` examples.

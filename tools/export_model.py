"""Build minbpe v1 assets from a verified OpenAI .tiktoken rank file."""

import argparse
import base64
import hashlib
from pathlib import Path
from typing import NamedTuple


class Encoding(NamedTuple):
    stem: str
    sha256: str
    pattern: str
    specials: tuple


# Digests and split rules from tiktoken_ext/openai_public.py (tiktoken 0.14.0).
# Keep the original cl100k_base pattern spelling used in gpt4.model.
CL100K = (
    r"'(?i:[sdmt]|ll|ve|re)|[^\r\n\p{L}\p{N}]?+\p{L}+|\p{N}{1,3}|"
    r" ?[^\s\p{L}\p{N}]++[\r\n]*|\s*[\r\n]|\s+(?!\S)|\s+"
)
R50K = r"'(?:[sdmt]|ll|ve|re)| ?\p{L}++| ?\p{N}++| ?[^\s\p{L}\p{N}]++|\s++$|\s+(?!\S)|\s"
PREFIX = r"[^\r\n\p{L}\p{N}]?"
UPPER = r"[\p{Lu}\p{Lt}\p{Lm}\p{Lo}\p{M}]"
LOWER = r"[\p{Ll}\p{Lm}\p{Lo}\p{M}]"
# Factor the shared contraction suffix to fit the 255-byte v1 pattern field.
O200K = (
    f"(?:{PREFIX}{UPPER}*{LOWER}+|{PREFIX}{UPPER}+{LOWER}*)"
    r"(?i:'s|'t|'re|'ve|'m|'ll|'d)?|\p{N}{1,3}| ?[^\s\p{L}\p{N}]+[\r\n/]*"
    r"|\s*[\r\n]+|\s+(?!\S)|\s+"
)

ENCODINGS = {
    "cl100k_base": Encoding(
        "gpt4", "223921b76ee99bde995b7ff738513eef100fb51d18c93597a113bcffe865b2a7",
        CL100K, ("<|endoftext|> 100257", "<|fim_prefix|> 100258", "<|fim_middle|> 100259",
                 "<|fim_suffix|> 100260", "<|endofprompt|> 100276"),
    ),
    "o200k_base": Encoding(
        "o200k_base", "446a9538cb6c348e3516120d7c08b09f57c36495e2acfffe59a5bf8b0cfb1a2d",
        O200K, ("<|endoftext|> 199999", "<|endofprompt|> 200018"),
    ),
    "r50k_base": Encoding(
        "r50k_base", "306cd27f03c1a714eca7108e03d66b7dc042abe8c258b44c199a7ed9838dd930",
        R50K, ("<|endoftext|> 50256",),
    ),
}


def parents(token, rank, ranks):
    """Replay earlier merges, resolving ties left to right."""
    parts = [token[i:i + 1] for i in range(len(token))]
    while len(parts) > 2:
        best, pos = min((ranks.get(a + b, rank), i)
                        for i, (a, b) in enumerate(zip(parts, parts[1:])))
        if best >= rank:
            raise ValueError(f"Cannot reconstruct rank {rank}")
        parts[pos:pos + 2] = [parts[pos] + parts[pos + 1]]
    left, right = parts
    return ranks[left], ranks[right]


def main(encoding=None):
    parser = argparse.ArgumentParser(description=__doc__)
    if encoding is None:
        parser.add_argument("encoding", choices=ENCODINGS)
    parser.add_argument("ranks", type=Path, help="path to the .tiktoken rank file")
    parser.add_argument("output", type=Path, help="directory for the two generated files")
    args = parser.parse_args()
    name = encoding or args.encoding
    model = ENCODINGS[name]
    data = args.ranks.read_bytes()
    if hashlib.sha256(data).hexdigest() != model.sha256:
        parser.error(f"File does not match the published {name} digest")
    ranks = {base64.b64decode(word): int(rank)
             for word, rank in (line.split() for line in data.splitlines())}
    lines = ["minbpe v1", model.pattern, str(len(model.specials)), *model.specials]
    for rank, token in enumerate(sorted(ranks, key=ranks.get)):
        if rank >= 256:
            a, b = parents(token, rank, ranks)
            lines.append(f"{a} {b}")
    shuffle = [str(ranks[bytes([b])]) for b in range(256)]
    args.output.mkdir(parents=True, exist_ok=True)
    for suffix, rows in (("model", lines), ("byteshuffle", shuffle)):
        (args.output / f"{model.stem}.{suffix}").write_bytes(("\n".join(rows) + "\n").encode())


if __name__ == "__main__":
    main()

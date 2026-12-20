"""Build minbpe v1 assets from OpenAI's o200k_base.tiktoken rank file."""

import argparse
import base64
import hashlib
from pathlib import Path

# Digest and split rules from tiktoken_ext/openai_public.py (tiktoken 0.14.0).
SHA256 = "446a9538cb6c348e3516120d7c08b09f57c36495e2acfffe59a5bf8b0cfb1a2d"
PREFIX = r"[^\r\n\p{L}\p{N}]?"
UPPER = r"[\p{Lu}\p{Lt}\p{Lm}\p{Lo}\p{M}]"
LOWER = r"[\p{Ll}\p{Lm}\p{Lo}\p{M}]"
# Factor the shared contraction suffix to fit the 255-byte v1 pattern field.
PATTERN = (
    f"(?:{PREFIX}{UPPER}*{LOWER}+|{PREFIX}{UPPER}+{LOWER}*)"
    r"(?i:'s|'t|'re|'ve|'m|'ll|'d)?|\p{N}{1,3}| ?[^\s\p{L}\p{N}]+[\r\n/]*"
    r"|\s*[\r\n]+|\s+(?!\S)|\s+"
)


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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ranks", type=Path, help="path to o200k_base.tiktoken")
    parser.add_argument("output", type=Path, help="directory for the two generated files")
    args = parser.parse_args()
    data = args.ranks.read_bytes()
    if hashlib.sha256(data).hexdigest() != SHA256:
        parser.error("File does not match the published o200k_base digest")
    ranks = {base64.b64decode(word): int(rank)
             for word, rank in (line.split() for line in data.splitlines())}
    lines = ["minbpe v1", PATTERN, "2", "<|endoftext|> 199999", "<|endofprompt|> 200018"]
    for rank, token in enumerate(sorted(ranks, key=ranks.get)):
        if rank >= 256:
            a, b = parents(token, rank, ranks)
            lines.append(f"{a} {b}")
    shuffle = [str(ranks[bytes([b])]) for b in range(256)]
    args.output.mkdir(parents=True, exist_ok=True)
    for suffix, rows in (("model", lines), ("byteshuffle", shuffle)):
        (args.output / f"o200k_base.{suffix}").write_bytes(("\n".join(rows) + "\n").encode())


if __name__ == "__main__":
    main()

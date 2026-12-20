"""Compare all bundled encodings with tiktoken. Run with make test-tiktoken."""

import ctypes as C
import random
import subprocess
import sys
import tempfile
from pathlib import Path
from string import ascii_lowercase

Ptr, Bytes, Size, Ids = C.c_void_p, C.c_char_p, C.c_size_t, C.POINTER(C.c_int)


class Text(C.Structure):
    _fields_ = [("data", Bytes), ("len", Size)]


class Batch(C.Structure):
    _fields_ = [("ids", Ids), ("offsets", C.POINTER(Size)), ("count", Size)]


def bind(lib, name, result, *args):
    func = getattr(lib, name)
    func.restype, func.argtypes = result, args
    return func


def examples(specials):
    # Mix complete and partial spellings with hard boundaries and whitespace.
    pieces = [
        "\0", "!", "\r", "\n", "\t", "\0\0", "aa", "Ö", "İ", "é", "🍀", "ð",
        "\u180e", "\xa0", "\u3000", "  ", "👩‍💻", "123", "alpha", "\U0010ffff",
        "العربية", "你好", "<|endof", *sorted(specials),
    ]
    rng = random.Random(73)
    for _ in range(5000):
        yield "".join(rng.choices(pieces, k=rng.randrange(50)))
    yield "".join(rng.choices(ascii_lowercase, k=32768))
    yield from ["", "ab" * 20000, "\0" * 3000, "a" * 40000, "a\0b\0c", "\t" * 4096,
                "😀" * 1000, "<|endof", "text|>", "don't I'LL 1234567\r\n", "".join(sorted(specials))]
    # GPT-2 groups longer numbers, and only lowercase contractions match.
    yield from ["'more' 'MORE' I'M I'm", "\n\n00000000\n\n", "  12345678901234567890"]
    # Exercise o200k_base's case, combining-mark, contraction and slash boundaries.
    yield from [
        "HTTPServer2XMLParser camelCase ǅuro ÉTÉ",
        "I'm WE'RE you've He'D she'll can't THAT'S",
        "é e\u0301 A\u0308ngstro\u0308m \u0301abc",
        "नमस्ते दुनिया! مرحباً بالعالم こんにちは世界",
        "https://example.com/a///b?!/\r\n//\n\r",
        " \u180e!\u00a0\t\r\n  a\u3000b  ",
        "<|fim_prefix|>x<|fim_middle|>y<|fim_suffix|>",  # Ordinary text outside cl100k_base.
        "<|endoftext|>\0<|endofprompt|><|endoftext|>",
    ]


def decoder(lib, tok):
    decode = bind(lib, "gpt4_tokenizer_decode_n", C.c_int, Ptr, Ids, Size,
                  C.POINTER(Ptr), C.POINTER(Size))
    free = bind(C.CDLL(None), "free", None, Ptr)

    def check(ids, expected, where):
        values = (C.c_int * len(ids))(*ids)
        output, length = Ptr(), Size()
        status = decode(tok, values, len(ids), C.byref(output), C.byref(length))
        try:
            if expected is None:
                if not status or output or length.value:
                    raise SystemExit(f"{where} was not rejected cleanly")
            elif (status or not output or length.value != len(expected) or
                  C.string_at(output, length.value) != expected):
                raise SystemExit(f"{where}: decoded bytes differ from {expected[:80]!r}")
        finally:
            free(output)

    return check


def check_batch(lib, tok, reference, texts, mode, check_decode):
    encode = bind(lib, "gpt4_tokenizer_encode_batch", C.c_int, Ptr, C.POINTER(Text),
                  Size, Bytes, C.POINTER(Batch), C.POINTER(Size))
    release = bind(lib, "minbpe_batch_free", None, C.POINTER(Batch))
    message = bind(lib, "minbpe_status_string", Bytes, C.c_int)
    data = [text.encode() for text in texts]
    rows = (Text * len(data))(*(Text(buf, len(buf)) for buf in data))
    batch, failed = Batch(), Size()
    case = f"{reference.name} {mode}"
    status = encode(tok, rows, len(rows), mode.encode(), C.byref(batch), C.byref(failed))
    try:
        if status:
            where = f"row {failed.value}" if failed.value < len(rows) else "batch"
            raise SystemExit(f"{case} {where}: {message(status).decode()}")
        if (batch.count != len(rows) or not batch.ids or not batch.offsets or
                batch.offsets[0] != 0 or failed.value != Size(-1).value):
            raise SystemExit(f"{case}: invalid batch result")
        start = 0
        for i, text in enumerate(texts):
            ids = (reference.encode_ordinary(text) if mode == "none"
                   else reference.encode(text, allowed_special="all"))
            end = start + len(ids)
            if batch.offsets[i + 1] != end:
                raise SystemExit(f"{case} row {i}: expected offset {end}, got "
                                 f"{batch.offsets[i + 1]} for {text[:80]!r}")
            actual = batch.ids[start:end]
            if actual != ids:
                j = next(j for j, token in enumerate(actual) if token != ids[j])
                raise SystemExit(f"{case} row {i} token {j}: expected {ids[j]}, got "
                                 f"{actual[j]} for {text[:80]!r}")
            check_decode(actual, data[i], f"{case} row {i}")
            start = end
        print(f"{case}: {len(rows):,} rows, {start:,} IDs match, all rows round-trip")
    finally:
        release(C.byref(batch))


def check_vocabulary(reference, check_decode):
    # Single IDs may decode to a partial UTF-8 character or a literal NUL.
    valid = gaps = 0
    for token in range(reference.n_vocab):
        try:
            expected = reference.decode_single_token_bytes(token)
            valid += 1
        except KeyError:  # cl100k_base and o200k_base have gaps among special IDs.
            expected = None
            gaps += 1
        check_decode([token], expected, f"{reference.name} ID {token}")
    print(f"{reference.name}: {valid:,} IDs match byte for byte, {gaps} unused IDs rejected")


def check_export(name, stem):
    # Use the rank file cached by get_encoding. The exporter verifies the digest.
    from tiktoken.load import read_file_cached

    url = f"https://openaipublic.blob.core.windows.net/encodings/{name}.tiktoken"
    with tempfile.TemporaryDirectory() as tmp:
        ranks = Path(tmp) / f"{name}.tiktoken"
        ranks.write_bytes(read_file_cached(url))
        subprocess.run([sys.executable, "tools/export_model.py", name, ranks, tmp], check=True)
        for suffix in ("model", "byteshuffle"):
            filename = f"{stem}.{suffix}"
            if (Path(tmp) / filename).read_bytes() != (Path("models") / filename).read_bytes():
                raise SystemExit(f"{name}: export differs from models/{filename}")
        print(f"{name}: reproduced both model files")


def main():
    try:
        import tiktoken
    except ModuleNotFoundError as error:
        if error.name != "tiktoken":
            raise
        raise SystemExit("Install the reference with python3 -m pip install tiktoken==0.14.0")

    lib = C.CDLL("./libminbpe.so")
    create = bind(lib, "gpt4_tokenizer_create", Ptr)
    load = bind(lib, "gpt4_tokenizer_load", C.c_bool, Ptr, Bytes, Bytes)
    destroy = bind(lib, "gpt4_tokenizer_destroy", None, Ptr)
    tok = create()
    try:
        for name, stem in (("cl100k_base", "gpt4"), ("o200k_base", "o200k_base"),
                           ("r50k_base", "r50k_base")):
            path = f"models/{stem}".encode()
            if not tok or not load(tok, path + b".model", path + b".byteshuffle"):
                raise SystemExit(f"Failed to load the bundled {name} tokenizer")
            reference = tiktoken.get_encoding(name)
            check_export(name, stem)
            check_decode = decoder(lib, tok)
            check_vocabulary(reference, check_decode)
            texts = list(examples(reference.special_tokens_set))
            for mode in ("none", "all"):
                check_batch(lib, tok, reference, texts, mode, check_decode)
    finally:
        destroy(tok)


if __name__ == "__main__":
    main()

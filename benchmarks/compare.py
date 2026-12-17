"""Benchmark the bundled corpus from the repository root with make benchmark."""

import argparse
import ctypes as C
from pathlib import Path
from statistics import median
from time import perf_counter

RUNS = 3
Ptr, Bytes, Size, Ids = C.c_void_p, C.c_char_p, C.c_size_t, C.POINTER(C.c_int)


def bind(lib, name, result, *arguments):
    func = getattr(lib, name)
    func.restype, func.argtypes = result, arguments
    return func


def benchmark_gpt4(lib, data):
    create = bind(lib, "gpt4_tokenizer_create", Ptr)
    destroy = bind(lib, "gpt4_tokenizer_destroy", None, Ptr)
    load = bind(lib, "gpt4_tokenizer_load", C.c_bool, Ptr, Bytes, Bytes)
    encode = bind(lib, "gpt4_tokenizer_encode", Ids, Ptr, Bytes, Bytes, C.POINTER(Size))
    decode = bind(lib, "gpt4_tokenizer_decode", Ptr, Ptr, Ids, Size)
    free = bind(C.CDLL(None), "free", None, Ptr)
    tok = create()
    enc, dec = [], []
    tokens = None
    try:
        if not tok or not load(tok, b"models/gpt4.model", b"models/gpt4.byteshuffle"):
            raise SystemExit("Failed to load GPT-4 tokenizer")
        for _ in range(RUNS):
            count = Size()
            output = None
            start = perf_counter()
            ids = encode(tok, data, b"none", C.byref(count))
            enc.append(perf_counter() - start)
            try:
                if not ids:
                    raise SystemExit("GPT-4 encode failed")
                start = perf_counter()
                output = decode(tok, ids, count)
                dec.append(perf_counter() - start)
                if not output or C.string_at(output) != data:
                    raise SystemExit("GPT-4 round trip failed")
                current = ids[:count.value]
                if tokens is not None and tokens != current:
                    raise SystemExit("GPT-4 token IDs changed between runs")
                tokens = current
            finally:
                free(output)
                free(ids)
    finally:
        destroy(tok)
    print(f"minbpe-c ({len(tokens):,} tokens)  encode {median(enc):.6f}s  decode {median(dec):.6f}s")
    return tokens


def benchmark_reference(data, expected):
    import tiktoken

    tokenizer = tiktoken.get_encoding("cl100k_base")
    text = data.decode("utf-8")
    times = []
    for _ in range(RUNS):
        start = perf_counter()
        ids = tokenizer.encode_ordinary(text)
        times.append(perf_counter() - start)
        if ids != expected:
            raise SystemExit("Token IDs differ from tiktoken cl100k_base")
    print(f"tiktoken cl100k_base     encode {median(times):.6f}s  all token IDs match")


def benchmark_training(lib, data, kind):
    prefix = kind + "_tokenizer_"
    params = (Bytes,) if kind == "regex" else ()
    create = bind(lib, prefix + "create", Ptr, *params)
    destroy = bind(lib, prefix + "destroy", None, Ptr)
    # The original library's train functions returned void.
    result = C.c_bool if hasattr(lib, "tokenizer_train_chunks") else None
    train = bind(lib, prefix + "train", result, Ptr, Bytes, Size, C.c_bool)
    times = []
    for _ in range(RUNS):
        tok = create(None) if kind == "regex" else create()
        if not tok:
            raise SystemExit(f"Failed to create {kind} tokenizer")
        try:
            start = perf_counter()
            ok = train(tok, data, 512, False)
            times.append(perf_counter() - start)
            if ok is False:
                raise SystemExit(f"{kind} training failed")
        finally:
            destroy(tok)
    print(f"{kind} training (512 tokens)  {median(times):.6f}s")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--library", default="./libminbpe.so", help="path to a minbpe shared library")
    parser.add_argument("--tiktoken", action="store_true", help="compare against Python tiktoken")
    parser.add_argument("--train", action="store_true", help="also time Basic and Regex training")
    options = parser.parse_args()
    library = C.CDLL(str(Path(options.library).resolve()))
    corpus = Path("tests/taylorswift.txt").read_bytes()
    print(f"{options.library}, {len(corpus):,} bytes, median of {RUNS} runs excluding model load")
    actual = benchmark_gpt4(library, corpus)
    if options.tiktoken:
        benchmark_reference(corpus, actual)
    if options.train:
        for name in ("basic", "regex"):
            benchmark_training(library, corpus, name)

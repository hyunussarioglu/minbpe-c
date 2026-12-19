"""Run from the repository root. See make benchmark BENCH_ARGS="--suite --tiktoken".

Native timings cover the C API calls via ctypes. The optional tiktoken comparison
also measures a Python adapter with the same str and list[int] boundary as
tiktoken. Only the optional CLI measurements include process startup and
model loading. Output validation is outside all timers.
"""

import argparse
import ctypes as C
import json
import random
import subprocess
import sys
from array import array
from contextlib import contextmanager
from pathlib import Path
from statistics import median
from string import ascii_lowercase
from time import perf_counter_ns

RUNS = 7
PROMPT = b"Summarize this article in three sentences."
Ptr, Bytes, Size, Ids = C.c_void_p, C.c_char_p, C.c_size_t, C.POINTER(C.c_int)


def cases(article, suite):
    yield "article", article
    if not suite:
        return
    yield "prompt", PROMPT
    # Fixed synthetic samples keep comparisons stable as the repository changes.
    code = """static int find_{i}(const int *keys, size_t n, int key) {{
    for (size_t j = 0; j < n; ++j) {{
        if (keys[j] == key) return (int)j;
    }}
    return -1;
}}
"""
    yield "c-source", "".join(code.format(i=i) for i in range(1024)).encode()
    line = "İstanbul'da yağmur yağıyor. 你好，世界！東京の朝です。안녕하세요! 👋🏽🌍 🚀\n"
    yield "multilingual", line.encode() * 1024
    records = ({"id": i, "path": f"/api/v1/items/{i}", "active": i % 3 != 0,
                "tags": ["search", "nlp"]} for i in range(2048))
    yield "jsonl", b"".join(json.dumps(r, separators=(",", ":")).encode() + b"\n"
                            for r in records)
    rng = random.Random(42)
    word = "".join(rng.choices(ascii_lowercase, k=32768)).encode()
    for size in (1024, 8192, 32768):
        yield f"random-{size}", word[:size]
    yield "repeated-8192", b"a" * 8192


def bind(lib, name, result, *arguments):
    func = getattr(lib, name)
    func.restype, func.argtypes = result, arguments
    return func


def timed(function, *args):
    start = perf_counter_ns()
    result = function(*args)
    return result, perf_counter_ns() - start


@contextmanager
def c_tokenizer(lib):
    create = bind(lib, "gpt4_tokenizer_create", Ptr)
    destroy = bind(lib, "gpt4_tokenizer_destroy", None, Ptr)
    load = bind(lib, "gpt4_tokenizer_load", C.c_bool, Ptr, Bytes, Bytes)
    encode = bind(lib, "gpt4_tokenizer_encode", Ids, Ptr, Bytes, Bytes, C.POINTER(Size))
    decode = bind(lib, "gpt4_tokenizer_decode", Ptr, Ptr, Ids, Size)
    free = bind(C.CDLL(None), "free", None, Ptr)

    def run(data):
        count = Size()
        output = None
        ids, enc = timed(encode, tok, data, b"none", C.byref(count))
        try:
            if not ids:
                raise SystemExit("GPT-4 encode failed")
            output, dec = timed(decode, tok, ids, count)
            if not output:
                raise SystemExit("GPT-4 decode failed")
            return ids[:count.value], C.string_at(output), enc, dec
        finally:
            free(output)
            free(ids)

    def encode_text(text):
        count = Size()
        ids = encode(tok, text.encode(), b"none", C.byref(count))
        if not ids:
            raise SystemExit("GPT-4 encode failed")
        try:
            return ids[:count.value]
        finally:
            free(ids)

    def decode_list(ids):
        values = array("i", ids)
        buffer = (C.c_int * len(values)).from_buffer(values)
        output = decode(tok, buffer, len(values))
        if not output:
            raise SystemExit("GPT-4 decode failed")
        try:
            return C.string_at(output).decode()
        finally:
            free(output)

    tok = create()
    try:
        if not tok or not load(tok, b"models/gpt4.model", b"models/gpt4.byteshuffle"):
            raise SystemExit("Failed to load GPT-4 tokenizer")
        yield run, python_calls(encode_text, decode_list)
    finally:
        destroy(tok)


def python_calls(encode, decode):
    def run(data):
        ids, enc = timed(encode, data.decode("utf-8"))
        text, dec = timed(decode, ids)
        return ids, text.encode(), enc, dec

    return run


def reference_tokenizer():
    import tiktoken

    tokenizer = tiktoken.get_encoding("cl100k_base")
    return python_calls(tokenizer.encode_ordinary, tokenizer.decode)


def measure(case, data, engine, run, expected=None):
    enc, dec = [], []
    for i in range(RUNS + 1):
        ids, output, enc_ns, dec_ns = run(data)
        if output != data:
            raise SystemExit(f"{case} {engine} round trip failed")
        if expected is None:
            expected = ids
        elif ids != expected:
            raise SystemExit(f"{case} {engine} token IDs differ from minbpe-c")
        if i:  # Validate the warm-up too, but exclude it from both medians.
            enc.append(enc_ns)
            dec.append(dec_ns)
    enc_ms, dec_ms = median(enc) / 1e6, median(dec) / 1e6
    print(case, engine, len(data), len(ids), f"{enc_ms:.6f}", f"{dec_ms:.6f}",
          f"{len(data) / (enc_ms * 1000):.3f}", f"{len(data) / (dec_ms * 1000):.3f}",
          sep="\t")
    return expected


def benchmark_batch(cli, native):
    records = 10_000
    batch = (PROMPT + b"\n") * records
    ids, _, _, _ = native(PROMPT)
    for command, line in (("encode", " ".join(map(str, ids))), ("count", str(len(ids)))):
        expected = (line.encode() + b"\n") * records
        args = [cli, command, "--lines"]
        times = []
        for _ in range(RUNS + 1):
            start = perf_counter_ns()
            result = subprocess.check_output(args, input=batch)
            times.append(perf_counter_ns() - start)
            if result != expected:
                raise SystemExit(f"{command} --lines output differs from the C API")
        ms = median(times[1:]) / 1e6
        print(f"{command} --lines ({records} prompts, including model load)  "
              f"{ms:.3f} ms  {records * 1000 / ms:.0f} prompts/s", file=sys.stderr)


def benchmark_training(lib, data, kind):
    prefix = kind + "_tokenizer_"
    params = (Bytes,) if kind == "regex" else ()
    create = bind(lib, prefix + "create", Ptr, *params)
    destroy = bind(lib, prefix + "destroy", None, Ptr)
    # The original library's train functions returned void.
    result = C.c_bool if hasattr(lib, "tokenizer_train_chunks") else None
    train = bind(lib, prefix + "train", result, Ptr, Bytes, Size, C.c_bool)
    times = []
    for _ in range(RUNS + 1):
        tok = create(None) if kind == "regex" else create()
        if not tok:
            raise SystemExit(f"Failed to create {kind} tokenizer")
        try:
            ok, elapsed = timed(train, tok, data, 512, False)
            if ok is False:
                raise SystemExit(f"{kind} training failed")
            times.append(elapsed)
        finally:
            destroy(tok)
    print(f"{kind} article training (512 tokens)  {median(times[1:]) / 1e6:.6f} ms",
          file=sys.stderr)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--library", default="./libminbpe.so", help="path to a minbpe shared library")
    parser.add_argument("--suite", action="store_true", help="include code, JSON, languages and long runs")
    parser.add_argument("--tiktoken", action="store_true", help="check every ID against cl100k_base")
    parser.add_argument("--batch-cli", metavar="PATH", help="also time batch encoding and counting with this CLI")
    parser.add_argument("--train", action="store_true", help="also time Basic and Regex training")
    options = parser.parse_args()
    library = C.CDLL(str(Path(options.library).resolve()))
    corpus = Path("tests/taylorswift.txt").read_bytes()
    reference = reference_tokenizer() if options.tiktoken else None
    print(f"{options.library}, one warm-up then median of {RUNS} runs excluding model load for API calls",
          file=sys.stderr)
    print("case\tengine\tbytes\ttokens\tencode_ms\tdecode_ms\tencode_MB_s\tdecode_MB_s")
    token_count = 0
    with c_tokenizer(library) as (native, adapted):
        for name, data in cases(corpus, options.suite):
            actual = measure(name, data, "minbpe-c", native)
            token_count += len(actual)
            if reference:
                measure(name, data, "minbpe-c-python", adapted, actual)
                measure(name, data, "tiktoken", reference, actual)
        if options.batch_cli:
            benchmark_batch(options.batch_cli, native)
    if reference:
        print(f"All {token_count:,} token IDs per pass match cl100k_base.", file=sys.stderr)
    if options.train:
        for name in ("basic", "regex"):
            benchmark_training(library, corpus, name)

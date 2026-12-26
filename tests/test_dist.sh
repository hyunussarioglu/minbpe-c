#!/bin/sh
set -eu

version=$1
name=minbpe-c-$version
(cd dist && sha256sum -c "$name.tar.gz.sha256")

root=$PWD
tmp=$(mktemp -d "${TMPDIR:-/tmp}/minbpe-dist.XXXXXXXX")
trap 'cd "$root" && rm -rf "$tmp"' EXIT
trap 'exit 1' HUP INT TERM
tar -xzf "dist/$name.tar.gz" -C "$tmp"
cd "$tmp"
${MAKE:-make} -C "$name" all test
${MAKE:-make} -C "$name" install DESTDIR="$PWD/stage" PREFIX=/usr
prefix=$PWD/stage/usr
docs=$prefix/share/doc/minbpe-c
for doc in LICENSE THIRD_PARTY_NOTICES.md CHANGELOG.md ROADMAP.md README.md RELEASING.md ALGORITHM.md; do
    cmp "$name/$doc" "$docs/$doc"
done
grep -Fxq "## $version" "$docs/CHANGELOG.md" || {
    echo "Missing changelog entry for $version" >&2
    exit 1
}
# The install and publishing instructions must name the archive we built.
for doc in README.md RELEASING.md; do
    grep -Fq "$name.tar.gz.sha256" "$docs/$doc" || {
        echo "Missing checksum filename for $version in $doc" >&2
        exit 1
    }
done
for stem in gpt4 o200k_base r50k_base; do
    for asset in "$stem.model" "$stem.byteshuffle"; do
        cmp "$name/models/$asset" "$prefix/share/minbpe/$asset"
    done
done

# Neither the working directory nor the environment should supply the model.
mkdir consumer
cd consumer
unset MINBPE_MODEL_DIR
cli=$prefix/bin/minbpe
printf 'minbpe %s\n' "$version" >expected
"$cli" --version >actual
cmp expected actual
printf '15339 1917\n' >expected
"$cli" encode 'hello world' >ids
cmp expected ids
printf 'hello world' >expected
"$cli" decode <ids >decoded
cmp expected decoded

# Exercise each installed encoding with an empty row and a special.
printf 'hello world\n\n<|endoftext|>\n' >records
printf '2\n0\n1\n' >counts
check_lines() {
    printf '%s\n\n%s\n' "$1" "$2" >expected
    shift 2
    "$cli" count "$@" --lines --allowed-special all <records >actual
    cmp counts actual
    "$cli" encode "$@" --lines --allowed-special all <records >ids
    cmp expected ids
    "$cli" decode "$@" --lines <ids >decoded
    cmp records decoded
}
check_lines '15339 1917' 100257
check_lines '15339 1917' 100257 --model cl100k_base
check_lines '24912 2375' 199999 --model o200k_base
check_lines '31373 995' 50256 --model r50k_base
printf '31373 995\n' >expected
"$cli" encode --model gpt2 'hello world' >actual
cmp expected actual

cat >consumer.c <<'EOF'
#include <minbpe/basic.h>
#include <minbpe/gpt4.h>
#include <minbpe/version.h>
#include <stdlib.h>
#include <string.h>

static bool check_pretrained(GPT4Tokenizer *tok, const char *model, const char *shuffle,
                             const int expected[3]) {
    const MinbpeText rows[] = {{"hello world", 11}, {"<|endoftext|>", 13}};
    MinbpeBatch batch = {0};
    char *text = NULL;
    size_t len;
    bool ok = gpt4_tokenizer_load(tok, model, shuffle) &&
              gpt4_tokenizer_encode_batch(tok, rows, 2, "all", &batch, NULL) == MINBPE_OK &&
              batch.count == 2 && batch.offsets[0] == 0 && batch.offsets[1] == 2 &&
              batch.offsets[2] == 3 && !memcmp(batch.ids, expected, 3 * sizeof(int)) &&
              gpt4_tokenizer_decode_n(tok, batch.ids, 3, &text, &len) == MINBPE_OK &&
              len == rows[0].len + rows[1].len && !strcmp(text, "hello world<|endoftext|>");
    minbpe_batch_free(&batch);
    free(text);
    return ok;
}

int main(int argc, char **argv) {
    if (argc != 2 || strcmp(argv[1], MINBPE_VERSION)) return 1;
    BasicTokenizer *tok = basic_tokenizer_create();
    if (!tok) return 1;
    const char text[] = "aa\0b";
    const MinbpeText inputs[] = {{text, sizeof(text) - 1}, {"aa", 2}};
    MinbpeBatch batch = {0};
    int *ids = NULL;
    char *decoded = NULL;
    size_t n, len;
    bool ok = basic_tokenizer_train(tok, "aa", 257, false) &&
              basic_tokenizer_encode_n(tok, text, sizeof(text) - 1, &ids, &n) == MINBPE_OK &&
              n == 3 && ids[0] == 256 && ids[1] == 0 && ids[2] == 'b' &&
              basic_tokenizer_decode_n(tok, ids, n, &decoded, &len) == MINBPE_OK &&
              len == sizeof(text) - 1 && !memcmp(decoded, text, len) &&
              basic_tokenizer_encode_batch(tok, inputs, 2, &batch, NULL) == MINBPE_OK &&
              batch.count == 2 && batch.offsets[0] == 0 && batch.offsets[1] == n &&
              batch.offsets[2] == n + 1 && batch.ids[n] == 256 &&
              !memcmp(batch.ids, ids, n * sizeof(*ids));
    minbpe_batch_free(&batch);
    free(decoded);
    free(ids);
    basic_tokenizer_destroy(tok);
    GPT4Tokenizer *pre = gpt4_tokenizer_create();
    ok = ok && pre &&
         check_pretrained(pre, "gpt4.model", "gpt4.byteshuffle", (int[]){15339, 1917, 100257}) &&
         check_pretrained(pre, "o200k_base.model", "o200k_base.byteshuffle", (int[]){24912, 2375, 199999}) &&
         check_pretrained(pre, "r50k_base.model", "r50k_base.byteshuffle", (int[]){31373, 995, 50256});
    gpt4_tokenizer_destroy(pre);
    return !ok;
}
EOF
pcre2_libs=$(pkg-config --libs libpcre2-8 2>/dev/null || echo -lpcre2-8)
${CC:-cc} -std=c99 -I"$prefix/include" consumer.c "$prefix/lib/libminbpe.a" \
    ${PCRE2_LDFLAGS:-$pcre2_libs} -lm -o consumer
# The external C consumer loads its model pairs from the staged prefix.
consumer=$PWD/consumer
cd "$prefix/share/minbpe"
"$consumer" "$version"
echo "Distribution tests passed"

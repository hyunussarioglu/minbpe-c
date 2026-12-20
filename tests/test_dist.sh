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
for doc in LICENSE THIRD_PARTY_NOTICES.md CHANGELOG.md ROADMAP.md; do
    cmp "$name/$doc" "$docs/$doc"
done
grep -Fxq "## $version" "$docs/CHANGELOG.md" || {
    echo "Missing changelog entry for $version" >&2
    exit 1
}
for asset in gpt4.model gpt4.byteshuffle o200k_base.model o200k_base.byteshuffle; do
    cmp "$name/models/$asset" "$prefix/share/minbpe/$asset"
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

# Exercise line mode with the installed model, an empty row and a special.
printf 'hello world\n\n<|endoftext|>\n' >records
printf '2\n0\n1\n' >expected
"$cli" count --lines --allowed-special all <records >actual
cmp expected actual
"$cli" encode --lines --allowed-special all <records >ids
"$cli" decode --lines <ids >decoded
cmp records decoded

printf '24912 2375\n' >expected
"$cli" encode --model o200k_base 'hello world' >actual
cmp expected actual

cat >consumer.c <<'EOF'
#include <minbpe/basic.h>
#include <minbpe/version.h>
#include <stdlib.h>
#include <string.h>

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
    return !ok;
}
EOF
pcre2_libs=$(pkg-config --libs libpcre2-8 2>/dev/null || echo -lpcre2-8)
${CC:-cc} -std=c99 -I"$prefix/include" consumer.c "$prefix/lib/libminbpe.a" \
    ${PCRE2_LDFLAGS:-$pcre2_libs} -lm -o consumer
./consumer "$version"
echo "Distribution tests passed"

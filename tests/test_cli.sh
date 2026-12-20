#!/bin/sh
set -eu

root=$PWD
case "$1" in
    /*) cli=$1 ;;
    *)  cli=$root/$1 ;;
esac
export MINBPE_MODEL_DIR="$root/models"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/minbpe-cli.XXXXXXXX")
trap 'cd "$root" && rm -rf "$tmp"' EXIT
trap 'exit 1' HUP INT TERM
cd "$tmp"

fail() { echo "CLI test failed: $*" >&2; exit 1; }

expect_line() {
    printf '%s\n' "$1" >expected
    shift
    "$cli" "$@" >actual
    cmp expected actual || fail "unexpected output from $*"
}

reject() {
    status=0
    "$cli" "$@" </dev/null >actual 2>errors || status=$?
    # Crashes and sanitizer failures must not count as clean input rejection.
    if [ "$status" -eq 0 ] || [ "$status" -ge 126 ] || [ ! -s errors ] ||
       grep -Eq 'Sanitizer|runtime error:' errors; then
        cat errors >&2
        fail "expected a diagnostic and failure from $* (status $status)"
    fi
}

version=$(awk -F'"' '/^#define MINBPE_VERSION / {print $2}' "$root/minbpe/version.h")
expect_line "minbpe $version" --version
"$cli" --help >help
test -s help || fail "missing help"
for command in train encode decode count; do
    "$cli" "$command" --help >help
    test -s help || fail "missing $command help"
done

printf 'aaabdaaabac' >corpus
printf '258\t100\n258 97 99\n' >ids
for type in basic regex; do
    "$cli" train --type "$type" --input corpus --vocab-size 259 --output "$type"
    test -s "$type.model" && test -s "$type.vocab" || fail "missing $type outputs"
    expect_line '258 100 258 97 99' encode --model "$type.model" --input corpus
    "$cli" decode --model "$type.model" --input ids >decoded
    cmp corpus decoded
done
test -z "$(sed -n '2p' basic.model)" || fail "unexpected Basic regex pattern"
test -n "$(sed -n '2p' regex.model)" || fail "missing Regex pattern"

# Default training uses stdin, the regex tokenizer and a 512-token vocabulary.
"$cli" train <"$root/tests/taylorswift.txt"
test "$(wc -l <tokenizer.vocab)" -eq 512 || fail "wrong default vocabulary size"
cp tokenizer.model saved.model
cp tokenizer.vocab saved.vocab
reject train --input corpus
cmp saved.model tokenizer.model
cmp saved.vocab tokenizer.vocab
"$cli" train --force --vocab-size 259 --input - <corpus
cmp regex.model tokenizer.model
cmp regex.vocab tokenizer.vocab
cp corpus protected.vocab
reject train --input corpus --output protected
cmp corpus protected.vocab
test ! -e protected.model || fail "partial output on overwrite refusal"

cp corpus existing.model
reject train --input corpus --output existing
cmp corpus existing.model
test ! -e existing.vocab || fail "partial vocabulary on overwrite refusal"

# Loading by path must preserve the byte permutation and reject incomplete assets.
cp "$root/models/gpt4.model" copied.model
reject encode --model copied.model hello
cp "$root/models/gpt4.byteshuffle" copied.byteshuffle
expect_line '15339 1917' encode --model copied.model 'hello world'
"$cli" decode --model copied.model 15339 1917 >decoded
printf 'hello world' >expected
cmp expected decoded
sed '$d' "$root/models/gpt4.model" >copied.model
reject encode --model copied.model hello
printf 'minbpe v1\n\n1\n<x> 300\n' >special.model
expect_line '300' encode --model special.model --allowed-special all '<x>'
reject encode --model special.model --allowed-special none_raise '<x>'

# Check aliases, path-based detection and model-specific special tokens.
expect_line '15339 1917' encode --model cl100k_base 'hello world'
expect_line '24912 2375' encode --model o200k_base 'hello world'
expect_line '27 91 419 1440 919 91 29' encode --model o200k_base '<|endoftext|>'
expect_line '6' count --model o200k_base --allowed-special none_raise '<|fim_prefix|>'
reject encode --model o200k_base --allowed-special none_raise '<|endofprompt|>'
reject decode --model o200k_base 199998
printf 'こんにちは世界\n\nhello<|endoftext|>世界\n' >records
printf '95839 28428\n\n24912 199999 28428\n' >expected
"$cli" encode --model o200k_base --allowed-special all --lines <records >batch.ids
cmp expected batch.ids
"$cli" decode --model o200k_base --lines <batch.ids >decoded
cmp records decoded
printf '2\n0\n3\n' >expected
"$cli" count --model o200k_base --allowed-special all --lines <records >actual
cmp expected actual

cp "$root/models/o200k_base.model" other.model
reject encode --model other.model hello
cp "$root/models/o200k_base.byteshuffle" other.byteshuffle
expect_line '24912' encode --model other.model hello
sed '$d' "$root/models/o200k_base.model" >other.model
reject encode --model other.model hello
sed '5s/200018/200017/' "$root/models/o200k_base.model" >other.model
reject encode --model other.model hello
cp "$root/models/o200k_base.model" other.model
printf '0 0\n' >>other.model
reject encode --model other.model hello
# Custom tokenizers can use the same sparse special IDs with a different pattern.
printf 'minbpe v1\n.\n2\n<|endoftext|> 199999\n<|endofprompt|> 200018\n' >custom.model
expect_line '97 199999' encode --model custom.model --allowed-special all 'a<|endoftext|>'
# A directory override cannot silently substitute one encoding for the other.
cp "$root/models/gpt4.model" o200k_base.model
cp "$root/models/gpt4.byteshuffle" o200k_base.byteshuffle
MINBPE_MODEL_DIR="$PWD" reject encode --model o200k_base hello

# r50k_base has a single special. The gpt2 alias uses the same assets.
expect_line '31373 995' encode --model r50k_base 'hello world'
expect_line '31373 995' encode --model gpt2 'hello world'
expect_line '27 91 437 1659 5239 91 29' encode --model r50k_base '<|endoftext|>'
expect_line '8' count --model r50k_base --allowed-special none_raise '<|endofprompt|>'
reject encode --model gpt2 --allowed-special none_raise '<|endoftext|>'
reject decode --model r50k_base 50257
printf 'hello<|endoftext|> world\n\n你好\n' >records
printf '31373 50256 995\n\n19526 254 25001 121\n' >expected
"$cli" encode --model gpt2 --allowed-special all --lines <records >batch.ids
cmp expected batch.ids
"$cli" decode --model r50k_base --lines <batch.ids >decoded
cmp records decoded

cp "$root/models/r50k_base.model" legacy.model
reject encode --model legacy.model hello
cp "$root/models/r50k_base.byteshuffle" legacy.byteshuffle
expect_line '31373' encode --model legacy.model hello
sed '$d' "$root/models/r50k_base.model" >legacy.model
reject encode --model legacy.model hello
sed '4s/50256/50257/' "$root/models/r50k_base.model" >legacy.model
reject encode --model legacy.model hello
sed '2s/.*/./' "$root/models/r50k_base.model" >legacy.model
reject encode --model legacy.model hello
# Reusing the GPT-2 pattern and special in a small custom model is valid.
head -n 4 "$root/models/r50k_base.model" >custom.model
printf '97 97\n' >>custom.model
expect_line '256 50256' encode --model custom.model --allowed-special all 'aa<|endoftext|>'
# A custom model may also have 50,000 merges and the same end-of-text ID.
printf 'minbpe v1\n.+\n1\n<|endoftext|> 50256\n' >custom.model
awk 'BEGIN { for (i = 0; i < 50000; i++) print int(i / 256), i % 256 }' >>custom.model
expect_line '25185 50256' encode --model custom.model --allowed-special all 'aa<|endoftext|>'
cp "$root/models/gpt4.model" r50k_base.model
cp "$root/models/gpt4.byteshuffle" r50k_base.byteshuffle
MINBPE_MODEL_DIR="$PWD" reject encode --model gpt2 hello

# Exact byte comparisons also catch extra newlines and truncated NULs.
printf '\000A\000' >expected
"$cli" decode --model basic.model 0 65 0 >decoded
cmp expected decoded
expect_line '' encode </dev/null
"$cli" decode </dev/null >decoded
test ! -s decoded || fail "nonempty decoding of empty input"
expect_line '313 8823' encode -- --help
expect_line '27 91 8862 728 428 91 29' encode '<|endoftext|>'
expect_line '15339 100257 3574 244 98220' encode --allowed-special all 'hello<|endoftext|>世界'
printf 'Merhaba dünya 👋\n<|endoftext|>世界\n' >text
# POSIX pipelines report only the final status, so check the encoder too.
{ "$cli" encode --model gpt4 --allowed-special all <text && touch encoded; } |
    "$cli" decode --input - >decoded
test -f encoded || fail "encoder failed in pipeline"
cmp text decoded

# Exercise multiple reads from a non-seekable input.
cat "$root/tests/taylorswift.txt" | "$cli" encode >large.ids
"$cli" decode <large.ids >decoded
cmp "$root/tests/taylorswift.txt" decoded
reject encode --allowed-special none_raise '<|endoftext|>'
grep -Fq 'disallowed special token' errors
printf '\377' >bad-utf8
reject encode --input bad-utf8
grep -Fq 'invalid UTF-8' errors
reject encode --allowed-special invalid hello
reject encode --model missing.model hello
printf 'zero\000byte' >binary
reject encode --input binary
reject train --input binary --output bad
reject decode --input binary
reject encode --input corpus extra
reject decode --input ids 1
reject encode --model
reject train --vocab-size 131073 --output bad
reject encode --unknown
reject decode 42x
reject decode -- -1
reject decode 999999999999999999999
reject decode --model basic.model 259
grep -Fq 'unknown token ID' errors
reject train --type invalid --input corpus --output bad
reject train --vocab-size 255 --input corpus --output bad
reject train --vocab-size 259x --input corpus --output bad
test ! -e bad.model && test ! -e bad.vocab || fail "invalid training wrote files"
# Batch mode accepts CRLF, empty records and a final line without LF.
printf 'hello world\r\n\r\nhello<|endoftext|>' >records
printf '15339 1917\n\n15339 100257\n' >expected
"$cli" encode --lines --allowed-special all --input records >batch.ids
cmp expected batch.ids
printf 'hello world\n\nhello<|endoftext|>\n' >expected
"$cli" decode --lines <batch.ids >decoded
cmp expected decoded
printf '2\n0\n2\n' >expected
"$cli" count --lines --allowed-special all <records >actual
cmp expected actual
expect_line '2' count 'hello world'
expect_line '0' count </dev/null
expect_line '5' count --model basic.model --input corpus
for command in encode decode count; do
    "$cli" "$command" --lines </dev/null >actual
    test ! -s actual || fail "empty batch emitted a record"
    reject "$command" --lines 65
done

# Exercise line buffer growth and preserve binary output within a record.
awk 'BEGIN {for (i=0;i<10000;i++) printf "a"; print ""}' >records
"$cli" encode --model basic.model --lines <records >batch.ids
"$cli" decode --model basic.model --lines <batch.ids >decoded
cmp records decoded
printf '0 65 0\r\n66' >batch.ids
printf '\000A\000\nB\n' >expected
"$cli" decode --model basic.model --lines --input batch.ids >decoded
cmp expected decoded
printf '65\n42x\n66\n' >batch.ids
reject decode --model basic.model --lines --input batch.ids
grep -Fq 'input line 2' errors
printf 'A\n' >expected
cmp expected actual
reject count --allowed-special none_raise '<|endoftext|>'
reject encode --lines --input binary
reject train --lines

export MINBPE_MODEL_DIR="$PWD/missing"
reject encode hello
reject decode 15339

echo "CLI tests passed"

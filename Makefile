# Portable Makefile for minbpe C implementation

# Compiler and base flags (can be overridden from the environment)
CC ?= gcc
CFLAGS ?= -Wall -Wextra -O2 -std=c99
LDFLAGS ?= -lm

# Detect platform (works on MSYS2/MinGW and POSIX systems)
UNAME_S := $(shell uname -s 2>/dev/null)

# PCRE2 configuration
ifeq ($(UNAME_S),)
  # No uname: likely Windows; assume MSYS2 layout if available
  PCRE2_CFLAGS ?= -I/mingw64/include
  PCRE2_LDFLAGS ?= -L/mingw64/lib -lpcre2-8
else ifneq (,$(findstring MINGW,$(UNAME_S)))
  # MSYS2/MinGW on Windows
  PCRE2_CFLAGS ?= -I/mingw64/include
  PCRE2_LDFLAGS ?= -L/mingw64/lib -lpcre2-8
else ifneq (,$(findstring MSYS,$(UNAME_S)))
  # MSYS environment on Windows
  PCRE2_CFLAGS ?= -I/mingw64/include
  PCRE2_LDFLAGS ?= -L/mingw64/lib -lpcre2-8
else
  # POSIX platforms (Linux, macOS, BSD, ...)
  # Try pkg-config first
  PCRE2_CFLAGS ?= $(shell pkg-config --cflags libpcre2-8 2>/dev/null)
  PCRE2_LDFLAGS ?= $(shell pkg-config --libs libpcre2-8 2>/dev/null)
  # Fallback if pkg-config is not available
  ifeq ($(PCRE2_LDFLAGS),)
    PCRE2_LDFLAGS := -lpcre2-8
  endif
endif

CPPFLAGS += -I. $(PCRE2_CFLAGS)
LDLIBS += $(PCRE2_LDFLAGS)
PYTHON ?= python3
PREFIX ?= /usr/local
VERSION := $(shell awk -F'"' '/^\#define MINBPE_VERSION / {print $$2}' minbpe/version.h)
DIST = minbpe-c-$(VERSION)

SOURCES = minbpe/base.c minbpe/encode.c minbpe/model.c minbpe/training.c minbpe/basic.c \
          minbpe/regex.c minbpe/gpt4.c
HEADERS = $(wildcard minbpe/*.h)
OBJECTS = $(SOURCES:.c=.o)
TEST_SRC = tests/test_tokenizer.c
SANITIZERS = -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all

PUBLIC_HEADERS = $(filter-out minbpe/internal.h,$(HEADERS))
MODEL_FILES = models/gpt4.model models/gpt4.byteshuffle \
              models/o200k_base.model models/o200k_base.byteshuffle \
              models/r50k_base.model models/r50k_base.byteshuffle
DOCS = README.md ROADMAP.md ALGORITHM.md CHANGELOG.md RELEASING.md LICENSE THIRD_PARTY_NOTICES.md

all: bin/minbpe train

libminbpe.a: $(OBJECTS)
	$(AR) rcs $@ $^

bin:
	mkdir -p $@

bin/minbpe: cli.o libminbpe.a | bin
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

train: $(OBJECTS) train.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

test_tokenizer: $(OBJECTS) $(TEST_SRC:.c=.o)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

%.o: %.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

test: test_tokenizer bin/minbpe
	./test_tokenizer
	sh tests/test_cli.sh ./bin/minbpe

# Keep instrumented and normal objects separate.
sanitize: $(SOURCES) $(HEADERS) $(TEST_SRC) cli.c | bin
	$(CC) $(CPPFLAGS) $(CFLAGS) -O1 -g $(SANITIZERS) $(LDFLAGS) -o test_sanitize $(SOURCES) $(TEST_SRC) $(LDLIBS)
	ASAN_OPTIONS=detect_leaks=1 ./test_sanitize
	$(CC) $(CPPFLAGS) $(CFLAGS) -O1 -g $(SANITIZERS) $(LDFLAGS) -o bin/minbpe-sanitize $(SOURCES) cli.c $(LDLIBS)
	ASAN_OPTIONS=detect_leaks=1 sh tests/test_cli.sh ./bin/minbpe-sanitize

libminbpe.so: $(SOURCES) $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -fPIC -shared $(LDFLAGS) -o $@ $(SOURCES) $(LDLIBS)

# Optional reference check. The normal tests run offline.
test-tiktoken: libminbpe.so
	$(PYTHON) tests/test_tiktoken.py

benchmark: libminbpe.so
	$(PYTHON) benchmarks/compare.py $(BENCH_ARGS)

benchmarks/batch: benchmarks/batch.c libminbpe.a
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

benchmark-batch: benchmarks/batch
	./benchmarks/batch

# Linux reports peak resident memory per process in KiB.
benchmarks/training_memory: benchmarks/training_memory.c $(OBJECTS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

benchmark-memory: benchmarks/training_memory
	./benchmarks/training_memory basic
	./benchmarks/training_memory regex

install: bin/minbpe libminbpe.a
	install -d "$(DESTDIR)$(PREFIX)/bin" "$(DESTDIR)$(PREFIX)/include/minbpe" "$(DESTDIR)$(PREFIX)/lib"
	install -d "$(DESTDIR)$(PREFIX)/share/minbpe" "$(DESTDIR)$(PREFIX)/share/doc/minbpe-c"
	install -m 755 bin/minbpe "$(DESTDIR)$(PREFIX)/bin/"
	install -m 644 libminbpe.a "$(DESTDIR)$(PREFIX)/lib/"
	install -m 644 $(PUBLIC_HEADERS) "$(DESTDIR)$(PREFIX)/include/minbpe/"
	install -m 644 $(MODEL_FILES) "$(DESTDIR)$(PREFIX)/share/minbpe/"
	install -m 644 $(DOCS) "$(DESTDIR)$(PREFIX)/share/doc/minbpe-c/"

# Package exactly the reviewed commit, excluding build and training outputs.
dist:
	git diff --quiet HEAD -- || { echo "Commit tracked changes before packaging." >&2; exit 1; }
	mkdir -p dist
	git archive --format=tar.gz --prefix=$(DIST)/ -o dist/$(DIST).tar.gz HEAD
	cd dist && sha256sum $(DIST).tar.gz > $(DIST).tar.gz.sha256

distcheck: dist
	MAKE="$(MAKE)" CC="$(CC)" sh tests/test_dist.sh "$(VERSION)"

# Clean
clean:
	rm -f bin/minbpe bin/minbpe.exe bin/minbpe-sanitize bin/minbpe-sanitize.exe libminbpe.a
	rm -f minbpe/*.o tests/*.o *.o train test_tokenizer test_sanitize libminbpe.so benchmarks/batch benchmarks/training_memory
	# Only remove models produced by this repo's training binary.
	# Keep pretrained/checked-in assets like models/gpt4.model.
	rm -f models/basic.model models/basic.vocab
	rm -f models/regex.model models/regex.vocab
	rm -f test_tokenizer_tmp* test_tokenizer_empty_tmp*

# Phony targets
.PHONY: all clean test test-tiktoken sanitize benchmark benchmark-batch benchmark-memory install dist distcheck

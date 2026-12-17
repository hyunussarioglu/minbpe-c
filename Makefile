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

SOURCES = minbpe/base.c minbpe/encode.c minbpe/model.c minbpe/training.c minbpe/basic.c \
          minbpe/regex.c minbpe/gpt4.c
HEADERS = $(wildcard minbpe/*.h)
OBJECTS = $(SOURCES:.c=.o)
TEST_SRC = tests/test_tokenizer.c
SANITIZERS = -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all

all: train

train: $(OBJECTS) train.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

test_tokenizer: $(OBJECTS) $(TEST_SRC:.c=.o)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

%.o: %.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

test: test_tokenizer
	./test_tokenizer

# Keep instrumented and normal objects separate.
sanitize: $(SOURCES) $(HEADERS) $(TEST_SRC)
	$(CC) $(CPPFLAGS) $(CFLAGS) -O1 -g $(SANITIZERS) $(LDFLAGS) -o test_sanitize $(SOURCES) $(TEST_SRC) $(LDLIBS)
	ASAN_OPTIONS=detect_leaks=1 ./test_sanitize

libminbpe.so: $(SOURCES) $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -fPIC -shared $(LDFLAGS) -o $@ $(SOURCES) $(LDLIBS)

benchmark: libminbpe.so
	$(PYTHON) benchmarks/compare.py $(BENCH_ARGS)

# Linux reports peak resident memory per process in KiB.
benchmarks/training_memory: benchmarks/training_memory.c $(OBJECTS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

benchmark-memory: benchmarks/training_memory
	./benchmarks/training_memory basic
	./benchmarks/training_memory regex

# Clean
clean:
	rm -f minbpe/*.o tests/*.o *.o train test_tokenizer test_sanitize libminbpe.so benchmarks/training_memory
	# Only remove models produced by this repo's training binary.
	# Keep pretrained/checked-in assets like models/gpt4.model.
	rm -f models/basic.model models/basic.vocab
	rm -f models/regex.model models/regex.vocab
	rm -f test_tokenizer_tmp* test_tokenizer_empty_tmp*

# Phony targets
.PHONY: all clean test sanitize benchmark benchmark-memory

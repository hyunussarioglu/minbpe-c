# Portable Makefile for minbpe C implementation

# Compiler and base flags (can be overridden from the environment)
CC ?= gcc
CFLAGS ?= -Wall -Wextra -O2 -std=c99 -I.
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

CFLAGS += $(PCRE2_CFLAGS)
LDFLAGS += $(PCRE2_LDFLAGS)

# Source files
BASE_SRC  = minbpe/base.c
BASIC_SRC = minbpe/basic.c
REGEX_SRC = minbpe/regex.c
GPT4_SRC  = minbpe/gpt4.c
TEST_SRC  = tests/test_tokenizer.c

# Object files
BASE_OBJ  = $(BASE_SRC:.c=.o)
BASIC_OBJ = $(BASIC_SRC:.c=.o)
REGEX_OBJ = $(REGEX_SRC:.c=.o)
GPT4_OBJ  = $(GPT4_SRC:.c=.o)
TEST_OBJ  = $(TEST_SRC:.c=.o)

# Executables
TRAIN = train
TEST = test_tokenizer

all: $(TRAIN)

# Build train program
$(TRAIN): $(BASE_OBJ) $(BASIC_OBJ) $(REGEX_OBJ) $(GPT4_OBJ) train.o
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

# Build test program
$(TEST): $(BASE_OBJ) $(BASIC_OBJ) $(REGEX_OBJ) $(GPT4_OBJ) $(TEST_OBJ)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

# Compile object files
%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

# Dependencies
minbpe/base.o:  minbpe/base.c  minbpe/base.h
minbpe/basic.o: minbpe/basic.c minbpe/basic.h minbpe/base.h
minbpe/regex.o: minbpe/regex.c minbpe/regex.h minbpe/base.h
minbpe/gpt4.o:  minbpe/gpt4.c  minbpe/gpt4.h  minbpe/regex.h minbpe/base.h
train.o: train.c minbpe/basic.h minbpe/regex.h minbpe/base.h minbpe/gpt4.h
tests/test_tokenizer.o: tests/test_tokenizer.c minbpe/basic.h minbpe/regex.h minbpe/gpt4.h minbpe/base.h

# Test target
test: $(TEST)
	./$(TEST)

# Clean
clean:
	rm -f minbpe/*.o tests/*.o *.o $(TRAIN) $(TEST)
	# Only remove models produced by this repo's training binary.
	# Keep pretrained/checked-in assets like models/gpt4.model.
	rm -f models/basic.model models/basic.vocab
	rm -f models/regex.model models/regex.vocab
	rm -f test_tokenizer_tmp* test_tokenizer_empty_tmp*

# Phony targets
.PHONY: all clean test

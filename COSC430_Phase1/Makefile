CC ?= gcc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Wpedantic
LDFLAGS ?=

.PHONY: all clean test
all: smallsh
smallsh: smallsh.c
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

test: smallsh
	python3 tests/test_smallsh.py

clean:
	rm -f smallsh

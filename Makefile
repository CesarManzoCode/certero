# Single check entry point (vault/CONTRACT.md §2): `make check` builds the
# solver, runs the C tests and then the Python tests, if any.
VERSION = 0.2.0

CC = gcc
CFLAGS = -std=c11 -O3 -DNDEBUG -Wall -Wextra -Werror
CPPFLAGS = -DCERTERO_VERSION='"$(VERSION)"'

SRC = $(wildcard src/*.c)
HDR = $(wildcard src/*.h)
OBJ = $(SRC:src/%.c=build/obj/%.o)
LIB_OBJ = $(filter-out build/obj/main.o,$(OBJ))
TEST_SRC = $(wildcard tests/test_*.c)
TEST_BIN = $(TEST_SRC:tests/%.c=build/tests/%)

.PHONY: all check test clean

all: build/certero

build/certero: $(OBJ)
	$(CC) $(CFLAGS) -o $@ $(OBJ)

build/obj/%.o: src/%.c $(HDR) Makefile | build/obj
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

build/tests/%: tests/%.c $(LIB_OBJ) $(HDR) | build/tests
	$(CC) $(CPPFLAGS) $(CFLAGS) -Isrc -o $@ $< $(LIB_OBJ)

build/obj build/tests:
	mkdir -p $@

test: build/certero $(TEST_BIN)
	@for t in $(TEST_BIN); do echo "run $$t"; ./$$t || exit 1; done
	@if ls tests/test_*.py >/dev/null 2>&1; then python3 -m unittest discover -s tests -p 'test_*.py'; fi

check: test

clean:
	rm -rf build

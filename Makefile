CC      ?= cc
CFLAGS  ?= -std=c11 -O2 -Wall -Wextra -Wpedantic -Wshadow -Wconversion
LDFLAGS ?=

SRC     := src/sqlite.c src/session.c
OBJ     := $(SRC:.c=.o)
BIN     := session-inspect

.PHONY: all clean test asan

all: $(BIN)

$(BIN): $(OBJ) src/main.o
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

test: $(BIN) tests/run_tests
	./tests/run_tests

tests/run_tests: tests/run_tests.c $(SRC)
	$(CC) $(CFLAGS) -Isrc -o $@ $^ $(LDFLAGS)

asan: CFLAGS += -fsanitize=address,undefined -g -O1
asan: clean tests/run_tests
	./tests/run_tests

clean:
	rm -f $(OBJ) src/main.o $(BIN) tests/run_tests

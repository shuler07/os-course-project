CC = gcc
CPPFLAGS += -D_DEFAULT_SOURCE -Isrc
CFLAGS = -std=c11 -O2 -Wall -Wextra -Wpedantic

all: allocator_bench

allocator_bench: src/benchmark.c src/allocator.c src/allocator.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) src/benchmark.c src/allocator.c $(LDLIBS) -o $@

allocator_test: tests/allocator_test.c src/allocator.c src/allocator.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) tests/allocator_test.c src/allocator.c $(LDLIBS) -o $@

check: allocator_test
	./allocator_test

clean:
	$(RM) allocator_bench allocator_test

.PHONY: all check clean

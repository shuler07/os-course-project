#include "allocator.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);      \
            exit(EXIT_FAILURE);                                                 \
        }                                                                       \
    } while (0)

static void *backing_memory(size_t capacity)
{
    size_t bytes = allocator_required_size(capacity);
    CHECK(bytes > capacity);
    void *memory = malloc(bytes);
    CHECK(memory != NULL);
    memset(memory, 0xA5, bytes);
    return memory;
}

static void check_request_boundaries(AllocatorKind kind)
{
    size_t capacity = 128;
    size_t bytes = allocator_required_size(capacity);
    void *memory = backing_memory(capacity);
    CHECK(allocator_required_size(0) == 0);
    CHECK(allocator_required_size(31) == 0);
    CHECK(allocator_required_size(127) == 0);
    CHECK(allocator_required_size(SIZE_MAX) == 0);
    CHECK(allocator_create(kind, NULL, bytes) == NULL);
    CHECK(allocator_create(kind, memory, 0) == NULL);
    Allocator *smaller = allocator_create(kind, memory, bytes - 1);
    CHECK(smaller != NULL && allocator_capacity(smaller) == capacity / 2);

    Allocator *allocator = allocator_create(kind, memory, bytes);
    CHECK(allocator != NULL);
    CHECK(allocator_capacity(allocator) == capacity);
    CHECK(allocator_alloc(allocator, 0) == NULL);
    CHECK(allocator_alloc(allocator, 129) == NULL);
    CHECK(allocator_alloc(allocator, SIZE_MAX) == NULL);
    allocator_free(allocator, NULL);

    void *first = allocator_alloc(allocator, 33);
    void *second = allocator_alloc(allocator, 33);
    CHECK(first != NULL && second != NULL && first != second);
    CHECK((uintptr_t)first % _Alignof(max_align_t) == 0);
    CHECK((uintptr_t)second % _Alignof(max_align_t) == 0);
    CHECK(allocator_alloc(allocator, 1) == NULL);

    allocator_free(allocator, first);
    CHECK(allocator_alloc(allocator, 64) == first);
    allocator_free(allocator, first);
    allocator_free(allocator, second);
    free(memory);
}

static void check_merge(AllocatorKind kind)
{
    size_t capacity = 128;
    void *memory = backing_memory(capacity);
    Allocator *allocator = allocator_create(kind, memory, allocator_required_size(capacity));
    CHECK(allocator != NULL);

    void *blocks[4];
    for (size_t i = 0; i < 4; ++i) {
        blocks[i] = allocator_alloc(allocator, 32);
        CHECK(blocks[i] != NULL);
    }

    allocator_free(allocator, blocks[1]);
    allocator_free(allocator, blocks[2]);
    /* эти соседние свободные блоки получены при делении разных блоков. */
    CHECK(allocator_alloc(allocator, 64) == NULL);
    allocator_free(allocator, blocks[0]);

    void *merged = allocator_alloc(allocator, 64);
    if (kind == ALLOCATOR_BUDDY) {
        CHECK(merged == blocks[0]);
    } else {
        CHECK(merged == NULL);
    }
    allocator_free(allocator, merged);
    allocator_free(allocator, blocks[3]);

    void *whole = allocator_alloc(allocator, capacity);
    if (kind == ALLOCATOR_BUDDY) {
        CHECK(whole == blocks[0]);
    } else {
        CHECK(whole == NULL);
    }
    allocator_free(allocator, whole);
    free(memory);
}

static void verify_payload(const unsigned char *block, size_t size, unsigned char marker)
{
    for (size_t i = 0; i < size; ++i) {
        CHECK(block[i] == marker);
    }
}

static void check_payloads(AllocatorKind kind)
{
    enum { SLOTS = 48, OPERATIONS = 20000, CAPACITY = 64 * 1024 };
    void *memory = backing_memory(CAPACITY);
    Allocator *allocator = allocator_create(kind, memory, allocator_required_size(CAPACITY));
    CHECK(allocator != NULL);

    unsigned char *blocks[SLOTS] = {0};
    size_t sizes[SLOTS] = {0};
    uint32_t random = 18;
    for (size_t step = 0; step < OPERATIONS; ++step) {
        uint64_t next = (uint64_t)random * UINT64_C(1664525) + UINT64_C(1013904223);
        random = (uint32_t)(next & UINT32_MAX);
        size_t slot = (random >> 16) % SLOTS;
        unsigned char marker = (unsigned char)(slot + 1);
        if (blocks[slot] != NULL) {
            verify_payload(blocks[slot], sizes[slot], marker);
            allocator_free(allocator, blocks[slot]);
            blocks[slot] = NULL;
        } else {
            sizes[slot] = 1 + (random & 511u);
            blocks[slot] = allocator_alloc(allocator, sizes[slot]);
            CHECK(blocks[slot] != NULL);
            CHECK((uintptr_t)blocks[slot] % _Alignof(max_align_t) == 0);
            memset(blocks[slot], marker, sizes[slot]);
        }
    }

    for (size_t slot = 0; slot < SLOTS; ++slot) {
        if (blocks[slot] != NULL) {
            verify_payload(blocks[slot], sizes[slot], (unsigned char)(slot + 1));
            allocator_free(allocator, blocks[slot]);
        }
    }
    free(memory);
}

int main(void)
{
    const AllocatorKind kinds[] = {ALLOCATOR_POWER_OF_TWO, ALLOCATOR_BUDDY};
    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); ++i) {
        check_request_boundaries(kinds[i]);
        check_merge(kinds[i]);
        check_payloads(kinds[i]);
    }
    puts("Allocator checks passed for both algorithms.");
    return EXIT_SUCCESS;
}

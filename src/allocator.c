#include "allocator.h"

#include <limits.h>
#include <stdint.h>
#include <string.h>

enum {
    MIN_BLOCK_SIZE = 32,
    ORDER_COUNT = sizeof(size_t) * CHAR_BIT
};

typedef struct FreeBlock {
    struct FreeBlock *previous;
    struct FreeBlock *next;
} FreeBlock;

struct Allocator {
    AllocatorKind kind;
    size_t capacity;
    size_t next_unused;
    unsigned int max_order;
    unsigned char *arena;
    FreeBlock *free_lists[ORDER_COUNT];
};

_Static_assert(MIN_BLOCK_SIZE >= sizeof(FreeBlock), "free list links must fit");
_Static_assert(MIN_BLOCK_SIZE % _Alignof(max_align_t) == 0, "block alignment");
_Static_assert(ORDER_COUNT <= SCHAR_MAX, "block order must fit in metadata");

/* по одному байту на участок минимального размера. ненулевые значения
 * отмечают начала блоков: (порядок + 1) для занятых, -(порядок + 1) для свободных. */
static signed char *block_states(Allocator *allocator)
{
    return (signed char *)(allocator + 1);
}

static signed char *block_state(Allocator *allocator, const void *block)
{
    size_t offset = (size_t)((const unsigned char *)block - allocator->arena);
    return &block_states(allocator)[offset / MIN_BLOCK_SIZE];
}

static size_t block_size(unsigned int order)
{
    return (size_t)MIN_BLOCK_SIZE << order;
}

static unsigned int order_for_size(size_t size)
{
    unsigned int order = 0;
    for (size_t slots = (size - 1) / MIN_BLOCK_SIZE; slots != 0; slots >>= 1) {
        ++order;
    }
    return order;
}

static size_t arena_offset(size_t capacity)
{
    size_t alignment = _Alignof(max_align_t);
    size_t offset = sizeof(Allocator) + capacity / MIN_BLOCK_SIZE;
    return (offset + alignment - 1) / alignment * alignment;
}

size_t allocator_required_size(size_t capacity)
{
    if (capacity < MIN_BLOCK_SIZE || capacity > (size_t)PTRDIFF_MAX ||
        (capacity & (capacity - 1)) != 0) {
        return 0;
    }

    size_t offset = arena_offset(capacity);
    if (capacity > (size_t)PTRDIFF_MAX - offset) {
        return 0;
    }
    return offset + capacity;
}

static void add_free(Allocator *allocator, unsigned int order, void *storage)
{
    FreeBlock *block = storage;
    FreeBlock *head = allocator->free_lists[order];
    *block = (FreeBlock){.next = head};
    if (head != NULL) {
        head->previous = block;
    }
    allocator->free_lists[order] = block;
    *block_state(allocator, block) = -(signed char)(order + 1);
}

static void remove_free(Allocator *allocator, unsigned int order, FreeBlock *block)
{
    if (block->previous != NULL) {
        block->previous->next = block->next;
    } else {
        allocator->free_lists[order] = block->next;
    }
    if (block->next != NULL) {
        block->next->previous = block->previous;
    }
    *block_state(allocator, block) = 0;
}

Allocator *allocator_create(AllocatorKind kind, void *memory, size_t memory_size)
{
    if ((kind != ALLOCATOR_POWER_OF_TWO && kind != ALLOCATOR_BUDDY) ||
        memory == NULL || (uintptr_t)memory % _Alignof(max_align_t) != 0 ||
        memory_size < allocator_required_size(MIN_BLOCK_SIZE)) {
        return NULL;
    }

    size_t capacity = MIN_BLOCK_SIZE;
    for (;;) {
        size_t required = allocator_required_size(capacity * 2);
        if (required == 0 || required > memory_size) {
            break;
        }
        capacity *= 2;
    }

    Allocator *allocator = memory;
    *allocator = (Allocator){
        .kind = kind,
        .capacity = capacity,
        .max_order = order_for_size(capacity),
        .arena = (unsigned char *)memory + arena_offset(capacity)
    };
    memset(block_states(allocator), 0, capacity / MIN_BLOCK_SIZE);
    if (kind == ALLOCATOR_BUDDY) {
        add_free(allocator, allocator->max_order, allocator->arena);
    }
    return allocator;
}

size_t allocator_capacity(const Allocator *allocator)
{
    return allocator->capacity;
}

static void *take_class_block(Allocator *allocator, unsigned int order)
{
    FreeBlock *head = allocator->free_lists[order];
    if (head != NULL) {
        remove_free(allocator, order, head);
        return head;
    }

    size_t size = block_size(order);
    if (size > allocator->capacity - allocator->next_unused) {
        return NULL;
    }
    void *block = allocator->arena + allocator->next_unused;
    allocator->next_unused += size;
    return block;
}

static void *take_buddy_block(Allocator *allocator, unsigned int order)
{
    unsigned int available = order;
    while (allocator->free_lists[available] == NULL) {
        if (available == allocator->max_order) {
            return NULL;
        }
        ++available;
    }

    unsigned char *block = (unsigned char *)allocator->free_lists[available];
    remove_free(allocator, available, (FreeBlock *)block);
    while (available > order) {
        --available;
        add_free(allocator, available, block + block_size(available));
    }
    return block;
}

void *allocator_alloc(Allocator *allocator, size_t size)
{
    if (size == 0 || size > allocator->capacity) {
        return NULL;
    }

    unsigned int order = order_for_size(size);
    void *block = allocator->kind == ALLOCATOR_BUDDY
        ? take_buddy_block(allocator, order)
        : take_class_block(allocator, order);
    if (block != NULL) {
        *block_state(allocator, block) = (signed char)(order + 1);
    }
    return block;
}

void allocator_free(Allocator *allocator, void *pointer)
{
    if (pointer == NULL) {
        return;
    }

    unsigned char *block = pointer;
    signed char *state = block_state(allocator, block);
    unsigned int order = (unsigned int)(*state - 1);
    *state = 0;

    if (allocator->kind == ALLOCATOR_BUDDY) {
        while (order < allocator->max_order) {
            size_t offset = (size_t)(block - allocator->arena);
            unsigned char *buddy = allocator->arena + (offset ^ block_size(order));
            if (*block_state(allocator, buddy) != -(int)(order + 1)) {
                break;
            }

            remove_free(allocator, order, (FreeBlock *)buddy);
            if (buddy < block) {
                block = buddy;
            }
            ++order;
        }
    }
    add_free(allocator, order, block);
}

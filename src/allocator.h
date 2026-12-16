#ifndef ALLOCATOR_H
#define ALLOCATOR_H

#include <stddef.h>

typedef enum {
    ALLOCATOR_POWER_OF_TWO,
    ALLOCATOR_BUDDY
} AllocatorKind;

typedef struct Allocator Allocator;

/* размер области памяти в байтах с учётом метаданных. ёмкость арены задаётся
 * степенью двойки. если ёмкость не поддерживается, функция возвращает ноль. */
size_t allocator_required_size(size_t capacity);

/* создаёт арену наибольшего поддерживаемого размера, который помещается
 * в переданную область. область должна быть выровнена по max_align_t.
 * вызывающая сторона освобождает область после завершения работы с аллокатором. */
Allocator *allocator_create(AllocatorKind kind, void *memory, size_t memory_size);
size_t allocator_capacity(const Allocator *allocator);

/* выделяет память с выравниванием по max_align_t. при нулевом размере
 * запроса или нехватке памяти возвращает нулевой указатель. */
void *allocator_alloc(Allocator *allocator, size_t size);

/* принимает нулевой указатель или указатель на блок, который этот аллокатор
 * выделил и который ещё не освобождён. */
void allocator_free(Allocator *allocator, void *pointer);

#endif

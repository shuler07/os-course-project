#include "allocator.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

enum {
    ARENA_SIZE = 16 * 1024 * 1024,
    BATCH_SIZE = 256,
    LIVE_BATCHES = 16,
    BATCH_COUNT = 256,
    TRIALS = 7,
    ALLOCATOR_COUNT = 2,
    SMALL_BLOCK = 4 * 1024,
    LARGE_BLOCK = 32 * 1024
};

static const AllocatorKind kinds[ALLOCATOR_COUNT] = {
    ALLOCATOR_POWER_OF_TWO, ALLOCATOR_BUDDY
};

static const char *const allocator_names[ALLOCATOR_COUNT] = {
    "Power-of-two", "Buddy"
};

typedef struct {
    size_t sizes[BATCH_COUNT][BATCH_SIZE];
    size_t peak_payload;
} Workload;

typedef struct {
    double alloc_ns;
    double free_ns;
} Timings;

static void fail(const char *message)
{
    fprintf(stderr, "%s\n", message);
    exit(EXIT_FAILURE);
}

static struct timespec timestamp(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) == -1) {
        perror("clock_gettime");
        exit(EXIT_FAILURE);
    }
    return now;
}

static double elapsed_ns(struct timespec start, struct timespec finish)
{
    return (double)(finish.tv_sec - start.tv_sec) * 1e9 + (double)(finish.tv_nsec - start.tv_nsec);
}

static size_t mapping_size(void)
{
    long page_size = sysconf(_SC_PAGESIZE);
    if (page_size <= 0) {
        fail("Could not determine page size");
    }
    size_t page = (size_t)page_size;
    size_t required = allocator_required_size(ARENA_SIZE);
    return (required + page - 1) / page * page;
}

static void *map_memory(size_t bytes)
{
    void *memory = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (memory == MAP_FAILED) {
        perror("mmap");
        exit(EXIT_FAILURE);
    }
    return memory;
}

static void unmap_memory(void *memory, size_t bytes)
{
    if (munmap(memory, bytes) == -1) {
        perror("munmap");
        exit(EXIT_FAILURE);
    }
}

static uint32_t next_random(uint32_t *state)
{
    uint32_t value = *state;
    value ^= value << 13;
    value ^= value >> 17;
    value ^= value << 5;
    *state = value;
    return value;
}

static void prepare_workload(Workload *workload, int mixed)
{
    uint32_t state = UINT32_C(1802026);
    size_t live_bytes = 0;
    size_t batch_bytes[LIVE_BATCHES] = {0};
    workload->peak_payload = 0;

    for (size_t batch = 0; batch < BATCH_COUNT; ++batch) {
        size_t group = batch % LIVE_BATCHES;
        live_bytes -= batch_bytes[group];
        batch_bytes[group] = 0;
        for (size_t i = 0; i < BATCH_SIZE; ++i) {
            size_t size = mixed ? 1 + next_random(&state) % SMALL_BLOCK : 3000;
            workload->sizes[batch][i] = size;
            batch_bytes[group] += size;
        }
        live_bytes += batch_bytes[group];
        if (live_bytes > workload->peak_payload) {
            workload->peak_payload = live_bytes;
        }
    }
}

static double time_release(Allocator *allocator, void *const blocks[BATCH_SIZE])
{
    struct timespec start = timestamp();
    for (size_t i = 0; i < BATCH_SIZE; ++i) {
        allocator_free(allocator, blocks[i]);
    }
    return elapsed_ns(start, timestamp());
}

static Timings run_trial(AllocatorKind kind, const Workload *workload, size_t bytes)
{
    void *memory = map_memory(bytes);
    /* обращаемся ко всем страницам до начала замеров. */
    memset(memory, 0, bytes);
    Allocator *allocator = allocator_create(kind, memory, bytes);
    if (allocator == NULL || allocator_capacity(allocator) != ARENA_SIZE) {
        unmap_memory(memory, bytes);
        fail("Could not initialize the requested arena");
    }

    void *(*groups)[BATCH_SIZE] = malloc(LIVE_BATCHES * sizeof(*groups));
    if (groups == NULL) {
        unmap_memory(memory, bytes);
        fail("Could not allocate the benchmark groups");
    }

    Timings times = {0};
    for (size_t batch = 0; batch < BATCH_COUNT; ++batch) {
        void **blocks = groups[batch % LIVE_BATCHES];
        if (batch >= LIVE_BATCHES) {
            times.free_ns += time_release(allocator, blocks);
        }

        struct timespec start = timestamp();
        for (size_t i = 0; i < BATCH_SIZE; ++i) {
            blocks[i] = allocator_alloc(allocator, workload->sizes[batch][i]);
        }
        times.alloc_ns += elapsed_ns(start, timestamp());

        for (size_t i = 0; i < BATCH_SIZE; ++i) {
            if (blocks[i] == NULL) {
                free(groups);
                unmap_memory(memory, bytes);
                fail("An allocation failed during the speed comparison");
            }
        }
    }

    for (size_t group = 0; group < LIVE_BATCHES; ++group) {
        times.free_ns += time_release(allocator, groups[group]);
    }

    free(groups);
    unmap_memory(memory, bytes);
    times.alloc_ns /= BATCH_COUNT * BATCH_SIZE;
    times.free_ns /= BATCH_COUNT * BATCH_SIZE;
    return times;
}

static int compare_doubles(const void *first, const void *second)
{
    double a = *(const double *)first;
    double b = *(const double *)second;
    return (a > b) - (a < b);
}

static void compare_speed(const char *name, const Workload *workload, size_t bytes)
{
    double alloc_ns[ALLOCATOR_COUNT][TRIALS];
    double free_ns[ALLOCATOR_COUNT][TRIALS];

    for (size_t trial = 0; trial < TRIALS; ++trial) {
        for (size_t run = 0; run < ALLOCATOR_COUNT; ++run) {
            /* чередуем порядок запуска аллокаторов от прогона к прогону. */
            size_t index = (trial + run) % ALLOCATOR_COUNT;
            Timings result = run_trial(kinds[index], workload, bytes);
            alloc_ns[index][trial] = result.alloc_ns;
            free_ns[index][trial] = result.free_ns;
        }
    }

    for (size_t index = 0; index < ALLOCATOR_COUNT; ++index) {
        qsort(alloc_ns[index], TRIALS, sizeof(double), compare_doubles);
        qsort(free_ns[index], TRIALS, sizeof(double), compare_doubles);
        printf("%-13s %-13s %12.2f %12.2f %12.2f%%\n", name, allocator_names[index],
            alloc_ns[index][TRIALS / 2], free_ns[index][TRIALS / 2],
           100.0 * (double)workload->peak_payload / (double)bytes);
    }
}

static size_t fill_then_release(Allocator *allocator, size_t size, size_t limit, void **blocks)
{
    size_t count = 0;
    for (; count < limit; ++count) {
        blocks[count] = allocator_alloc(allocator, size);
        if (blocks[count] == NULL) {
            break;
        }
    }
    for (size_t i = 0; i < count; ++i) {
        allocator_free(allocator, blocks[i]);
    }
    return count;
}

static void compare_reuse(size_t bytes)
{
    size_t small_limit = ARENA_SIZE / SMALL_BLOCK;
    size_t large_limit = ARENA_SIZE / LARGE_BLOCK;
    void **blocks = malloc((ARENA_SIZE / SMALL_BLOCK) * sizeof(*blocks));
    if (blocks == NULL) {
        fail("Could not allocate the size change buffers");
    }

    printf("\nSize change: fill with 4 KiB blocks, free every block, then request 32 KiB blocks.\n");
    printf("%-13s %14s %14s %14s\n", "Allocator", "4 KiB blocks", "32 KiB blocks", "Use after shift");
    for (size_t index = 0; index < ALLOCATOR_COUNT; ++index) {
        void *memory = map_memory(bytes);
        Allocator *allocator = allocator_create(kinds[index], memory, bytes);
        if (allocator == NULL || allocator_capacity(allocator) != ARENA_SIZE) {
            free(blocks);
            unmap_memory(memory, bytes);
            fail("Could not initialize the requested arena");
        }
        size_t small_count = fill_then_release(allocator, SMALL_BLOCK, small_limit, blocks);
        size_t large_count = fill_then_release(allocator, LARGE_BLOCK, large_limit, blocks);
        printf("%-13s %5zu/%-8zu %5zu/%-8zu %13.2f%%\n", allocator_names[index],
            small_count, small_limit, large_count, large_limit,
           100.0 * (double)(large_count * LARGE_BLOCK) / (double)bytes);
        unmap_memory(memory, bytes);
    }
    free(blocks);
}

int main(void)
{
    size_t bytes = mapping_size();
    Workload *workload = malloc(sizeof(*workload));
    if (workload == NULL) {
        fail("Could not allocate the benchmark workload");
    }

    printf("Variant 18: memory allocator comparison\n");
    printf("Arena per run: %d bytes; mapping including metadata: %zu bytes\n", ARENA_SIZE, bytes);
    printf("Latency: median of %d runs, %d operations per timed batch.\n", TRIALS, BATCH_SIZE);
    printf("Use: peak live requested bytes / total mapped bytes.\n\n");
    printf("%-13s %-13s %12s %12s %13s\n", "Workload", "Allocator", "Alloc ns/op", "Free ns/op", "Peak use");

    prepare_workload(workload, 0);
    compare_speed("Fixed 3000 B", workload, bytes);
    prepare_workload(workload, 1);
    compare_speed("Mixed sizes", workload, bytes);
    free(workload);

    compare_reuse(bytes);
    return EXIT_SUCCESS;
}

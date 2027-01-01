#include <stdint.h>
#include <stdlib.h>
#include "json_pool.h"

// Every block has a header, and its size is a multiple of this
#define UNIT       (16)
// A cJSON node takes 2 units on the ESP32, and 4 on a PC
#define MAX_UNITS  (6)
#define CHUNK_SIZE (4096)
// Cache line of the PSRAM
#define CACHE_LINE (32)
// Enough for most messages and the saved data, so that they stay in the fast internal RAM
#define FIRST_CHUNK_SIZE (12*1024)

typedef union header {
    uint32_t units;      // While it's in use. 0 if it's from the heap
    union header *next;  // While it's free
} header_t;

static void *(*heap_malloc)(size_t) = malloc;
// Free blocks, by the number of units
static header_t *free_blocks[MAX_UNITS + 1];
static uint8_t first_chunk[FIRST_CHUNK_SIZE] __attribute__((aligned(CACHE_LINE)));
// Rest of the last chunk
static uint8_t *chunk = first_chunk;
static size_t chunk_left = sizeof(first_chunk);

static void free_block(header_t *block, uint32_t units) {
    block->next = free_blocks[units];
    free_blocks[units] = block;
}

void json_pool_init(void *(*fn)(size_t)) {
    heap_malloc = fn;
}

void *json_pool_malloc(size_t size) {
    header_t *block;
    if(size > MAX_UNITS*UNIT - sizeof(header_t)) {
        if(size > SIZE_MAX - sizeof(header_t)) return NULL;
        block = heap_malloc(sizeof(header_t) + size);
        if(block == NULL) return NULL;
        block->units = 0;
        return block + 1;
    }

    const uint32_t units = (sizeof(header_t) + size + UNIT - 1)/UNIT;
    block = free_blocks[units];
    if(block != NULL) {
        free_blocks[units] = block->next;
    } else {
        // Blocks of a cache line or more start at one. The unit in front is for a string
        if(units*UNIT >= CACHE_LINE && chunk_left >= UNIT && (uintptr_t)chunk % CACHE_LINE != 0) {
            free_block((header_t*)chunk, 1);
            chunk += UNIT;
            chunk_left -= UNIT;
        }
        if(chunk_left < units*UNIT) {
            // The few units that are left of the old chunk are lost
            uint8_t *new_chunk = heap_malloc(CHUNK_SIZE + CACHE_LINE);
            if(new_chunk == NULL) return NULL;
            chunk = new_chunk + (CACHE_LINE - (uintptr_t)new_chunk % CACHE_LINE);
            chunk_left = CHUNK_SIZE;
        }
        block = (header_t*)chunk;
        chunk += units*UNIT;
        chunk_left -= units*UNIT;
    }
    block->units = units;
    return block + 1;
}

void json_pool_free(void *ptr) {
    if(ptr == NULL) return;
    header_t *block = (header_t*)ptr - 1;
    const uint32_t units = block->units;
    if(units == 0) {
        free(block);
    } else {
        free_block(block, units);
    }
}

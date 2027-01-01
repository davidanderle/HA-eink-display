#ifndef JSON_POOL_H
#define JSON_POOL_H

#include <stddef.h>

/// @brief Memory for cJSON, which needs a small block for every value and string. This
/// only takes a few instructions per block, while the heap of ESP-IDF takes ~5us. Freed
/// blocks are reused, but never returned to the heap. The blocks are only aligned to the
/// size of a pointer. Not thread-safe.
/// @param heap_malloc Used for the large blocks, and for the pool itself. Its blocks are
/// released with free()
void json_pool_init(void *(*heap_malloc)(size_t));
void *json_pool_malloc(size_t size);
void json_pool_free(void *ptr);

#endif

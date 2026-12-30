#ifndef DIRTY_RECTS_H
#define DIRTY_RECTS_H

#include <stdint.h>
#include "it8951.h"

#define DIRTY_RECTS_MAX (8)

/// @brief Set of non-overlapping rectangles that need a refresh on the panel
typedef struct {
    stRectangle_t rects[DIRTY_RECTS_MAX];
    uint32_t count;
} dirty_rects_t;

/// @brief Adds a rectangle. It's merged with the ones it overlaps, or with which
/// it forms a larger rectangle. Once the list is full, it's merged with the one 
/// that grows the least.
void dirty_rects_add(dirty_rects_t *list, stRectangle_t rect);

#endif

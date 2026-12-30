#include <stdbool.h>
#include "dirty_rects.h"

static uint32_t area(const stRectangle_t *r) {
    return (uint32_t)r->width * r->height;
}

static stRectangle_t bounding_box(const stRectangle_t *a, const stRectangle_t *b) {
    const uint32_t x1 = a->x < b->x ? a->x : b->x;
    const uint32_t y1 = a->y < b->y ? a->y : b->y;
    const uint32_t ax2 = a->x + a->width,  bx2 = b->x + b->width;
    const uint32_t ay2 = a->y + a->height, by2 = b->y + b->height;
    return (stRectangle_t){
        .x = x1, .y = y1,
        .width  = (ax2 > bx2 ? ax2 : bx2) - x1,
        .height = (ay2 > by2 ? ay2 : by2) - y1,
    };
}

static bool overlap(const stRectangle_t *a, const stRectangle_t *b) {
    return a->x < b->x + b->width  && b->x < a->x + a->width &&
           a->y < b->y + b->height && b->y < a->y + a->height;
}

static bool should_merge(const stRectangle_t *a, const stRectangle_t *b) {
    const stRectangle_t box = bounding_box(a, b);
    return overlap(a, b) || area(&box) == area(a) + area(b);
}

void dirty_rects_add(dirty_rects_t *list, stRectangle_t rect) {
    while(true) {
        uint32_t hit = list->count;
        for(uint32_t i = 0; i < list->count && hit == list->count; i++) {
            if(should_merge(&rect, &list->rects[i])) hit = i;
        }

        if(hit == list->count) {
            if(list->count < DIRTY_RECTS_MAX) {
                list->rects[list->count++] = rect;
                return;
            }
            uint32_t best = UINT32_MAX;
            for(uint32_t i = 0; i < list->count; i++) {
                const stRectangle_t box = bounding_box(&rect, &list->rects[i]);
                const uint32_t growth = area(&box) - area(&list->rects[i]);
                if(growth < best) {
                    best = growth;
                    hit = i;
                }
            }
        }

        // The merged rectangle may now touch others, so take it out and retry
        rect = bounding_box(&rect, &list->rects[hit]);
        list->rects[hit] = list->rects[--list->count];
    }
}

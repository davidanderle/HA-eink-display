#ifndef LV_BLEND_L8_H
#define LV_BLEND_L8_H

// Replaces LVGL's loop that draws text and rounded corners, the hottest one of the
// UI. lv_conf.h includes this, so that LVGL picks up the macro at the end. Nearly all
// the pixels of a mask are either fully transparent or opaque, so it's worth
// checking 4 of them at once.

#include <stdint.h>

// Same rounding as LVGL's lv_color_8_8_mix()
static inline __attribute__((always_inline)) void blend_l8_pixel(uint8_t *dest, uint32_t color, uint32_t mix) {
    if(mix == 0) return;
    *dest = (mix >= 0xFD) ? color : (color*mix + *dest*(255 - mix)) >> 8;
}

/// @brief Blends a color into an L8 image through an 8 bit mask
__attribute__((unused, hot))
static void blend_l8_mask(uint8_t *dest, int32_t w, int32_t h, int32_t dest_stride,
                          const uint8_t *mask, int32_t mask_stride, uint8_t color) {
    // Lets the compiler access words through a byte pointer
    typedef uint32_t __attribute__((may_alias)) word_t;
    const uint32_t color4 = color*0x01010101u;

    for(; h > 0; h--, dest += dest_stride, mask += mask_stride) {
        uint8_t *d = dest;
        const uint8_t *m = mask;
        const uint8_t *const end = m + w;

        for(; m < end && ((uintptr_t)m & 3); m++, d++) blend_l8_pixel(d, color, *m);
        const uint32_t is_dest_aligned = ((uintptr_t)d & 3) == 0;
        for(; end - m >= 4; m += 4, d += 4) {
            const uint32_t m4 = *(const word_t*)m;
            if(m4 == 0) continue;
            if(m4 == UINT32_MAX && is_dest_aligned) {
                *(word_t*)d = color4;
                continue;
            }
            blend_l8_pixel(d + 0, color, m[0]);
            blend_l8_pixel(d + 1, color, m[1]);
            blend_l8_pixel(d + 2, color, m[2]);
            blend_l8_pixel(d + 3, color, m[3]);
        }
        for(; m < end; m++, d++) blend_l8_pixel(d, color, *m);
    }
}

#define LV_DRAW_SW_COLOR_BLEND_TO_L8_WITH_MASK(dsc) \
    (blend_l8_mask((dsc)->dest_buf, (dsc)->dest_w, (dsc)->dest_h, (dsc)->dest_stride, \
                   (dsc)->mask_buf, (dsc)->mask_stride, lv_color_luminance((dsc)->color)), LV_RESULT_OK)

#endif

#ifndef LV_BLEND_L8_H
#define LV_BLEND_L8_H

// Replaces LVGL's loops that fill areas and draw text and rounded corners, the hottest
// ones of the UI. lv_conf.h includes this, so that LVGL picks up the macros at the end.
// Nearly all the pixels of a mask are either fully transparent or opaque, so it's worth
// checking several of them at once.

#include <stdint.h>
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

// Lets the compiler access words through a byte pointer
typedef uint32_t __attribute__((may_alias)) blend_word_t;

// Same rounding as LVGL's lv_color_8_8_mix()
static inline __attribute__((always_inline)) void blend_l8_pixel(uint8_t *dest, uint32_t color, uint32_t mix) {
    if(mix == 0) return;
    *dest = (mix >= 0xFD) ? color : (color*mix + *dest*(255 - mix)) >> 8;
}

static inline __attribute__((always_inline))
void blend_l8_row(uint8_t *d, const uint8_t *m, int32_t w, uint8_t color) {
    const uint32_t color4 = color*0x01010101u;
    const uint8_t *const end = m + w;

    for(; m < end && ((uintptr_t)m & 3); m++, d++) blend_l8_pixel(d, color, *m);
    const uint32_t is_dest_aligned = ((uintptr_t)d & 3) == 0;
    for(; end - m >= 4; m += 4, d += 4) {
        const uint32_t m4 = *(const blend_word_t*)m;
        if(m4 == 0) continue;
        if(m4 == UINT32_MAX && is_dest_aligned) {
            *(blend_word_t*)d = color4;
            continue;
        }
        blend_l8_pixel(d + 0, color, m[0]);
        blend_l8_pixel(d + 1, color, m[1]);
        blend_l8_pixel(d + 2, color, m[2]);
        blend_l8_pixel(d + 3, color, m[3]);
    }
    for(; m < end; m++, d++) blend_l8_pixel(d, color, *m);
}

#ifdef CONFIG_IDF_TARGET_ESP32S3
// The vector instructions of the ESP32-S3 process 16 pixels at once, but only store
// them to aligned addresses. Like in gray4.c, these must not be called from an
// interrupt, and aren't inlined as GCC doesn't know that they use the loop registers.
#define BLEND_VECTOR (16)

/// @param dest Aligned to 16 bytes
/// @param steps Number of vectors to fill
__attribute__((unused, noinline, hot))
static void fill_l8_vectors(uint8_t *dest, int32_t steps, const uint8_t *color) {
    __asm__ volatile(
        "ee.vldbc.8     q0, %[color]\n"
        "loopgtz        %[steps], 1f\n"
        "ee.vst.128.ip  q0, %[dest], 16\n"
        "1:\n"
        : [dest] "+r"(dest)
        : [steps] "r"(steps), [color] "r"(color)
        : "memory");
}

/// @brief Same as LVGL's fill
__attribute__((unused, hot))
static void fill_l8(uint8_t *dest, int32_t w, int32_t h, int32_t stride, uint8_t color) {
    // Without any padding, the area is the same as a single long row
    if(stride == w) {
        w *= h;
        h = 1;
    }
    const uint32_t color4 = color*0x01010101u;
    for(; h > 0; h--, dest += stride) {
        uint8_t *d = dest;
        uint8_t *const end = dest + w;
        for(; d < end && ((uintptr_t)d & 3); d++) *d = color;
        for(; end - d >= 4 && ((uintptr_t)d & (BLEND_VECTOR - 1)); d += 4) *(blend_word_t*)d = color4;
        const int32_t steps = (end - d)/BLEND_VECTOR;
        if(steps > 0) {
            fill_l8_vectors(d, steps, &color);
            d += steps*BLEND_VECTOR;
        }
        for(; end - d >= 4; d += 4) *(blend_word_t*)d = color4;
        for(; d < end; d++) *d = color;
    }
}

/// @brief Same as blend_l8_row()
/// @param dest Aligned to 16 bytes. The mask doesn't have to be
/// @param steps Number of vectors to blend. The mask has to be at least 1 pixel longer,
/// because the vector after the last one is also read
__attribute__((unused, noinline, hot))
static void blend_l8_vectors(uint8_t *dest, const uint8_t *mask, int32_t steps, const uint8_t *color) {
    static const uint8_t constants[3] = { 0x80, 64, 0xFD - 0x80 - 1 };
    const uint8_t *msb = &constants[0], *bias = &constants[1], *opaque = &constants[2];
    uint32_t sum;
    __asm__ volatile(
        "ee.vldbc.8         q6, %[color]\n"
        "ee.vldbc.8         q7, %[msb]\n"
        "ee.vldbc.8         q5, %[bias]\n"
        "ee.ld.128.usar.ip  q0, %[mask], 16\n"  // Also stores the misalignment for ee.src.q
        "loopgtz            %[steps], 4f\n"
        "ee.vld.128.ip      q1, %[mask], 16\n"
        "ee.src.q.qup       q2, q0, q1\n"       // q2: mask, q0: q1
        "ee.zero.accx\n"
        "ee.vmulas.u8.accx  q2, q7\n"           // 0x80 * sum of the mask
        "rur.accx_0         %[sum]\n"
        "beqz               %[sum], 3f\n"       // All transparent
        "beq                %[sum], %[full], 2f\n"

        // color*mask + dest*(255 - mask)
        "ee.vld.128.ip      q3, %[dest], 0\n"
        "ee.zero.qacc\n"
        "ee.vmulas.u8.qacc  q2, q6\n"
        "ee.notq            q4, q2\n"
        "ee.vmulas.u8.qacc  q3, q4\n"
        // The shift by 8 saturates to a signed number, so move the range by
        // 4*64*-128 = 0x80 << 8, and back again
        "ee.vmulas.s8.qacc  q5, q7\n"
        "ee.vmulas.s8.qacc  q5, q7\n"
        "ee.vmulas.s8.qacc  q5, q7\n"
        "ee.vmulas.s8.qacc  q5, q7\n"
        "ee.srcmb.s8.qacc   q4, %[shift], 0\n"
        "ee.xorq            q4, q4, q7\n"
        // Keep the destination where the mask is 0. The comparisons are signed
        "ee.xorq            q2, q2, q7\n"
        "ee.vcmp.eq.s8      q1, q2, q7\n"
        "ee.andq            q3, q3, q1\n"
        "ee.notq            q1, q1\n"
        "ee.andq            q4, q4, q1\n"
        "ee.orq             q4, q4, q3\n"
        // Use the color itself where the mask is at least 0xFD
        "ee.vldbc.8         q1, %[opaque]\n"
        "ee.vcmp.gt.s8      q2, q2, q1\n"
        "ee.andq            q3, q6, q2\n"
        "ee.notq            q2, q2\n"
        "ee.andq            q4, q4, q2\n"
        "ee.orq             q4, q4, q3\n"
        "ee.vst.128.ip      q4, %[dest], 0\n"
        "j                  3f\n"

        "2:\n"
        "ee.vst.128.ip      q6, %[dest], 0\n"
        "3:\n"
        "addi               %[dest], %[dest], 16\n"
        "4:\n"
        : [dest] "+r"(dest), [mask] "+r"(mask), [sum] "=&r"(sum)
        : [steps] "r"(steps), [color] "r"(color), [msb] "r"(msb), [bias] "r"(bias), [opaque] "r"(opaque),
          [full] "r"(0x80*0xFF*BLEND_VECTOR), [shift] "r"(8)
        : "memory");
}
#endif

/// @brief Blends a color into an L8 image through an 8 bit mask
__attribute__((unused, hot))
static void blend_l8_mask(uint8_t *dest, int32_t w, int32_t h, int32_t dest_stride,
                          const uint8_t *mask, int32_t mask_stride, uint8_t color) {
    for(; h > 0; h--, dest += dest_stride, mask += mask_stride) {
        int32_t done = 0;
#ifdef CONFIG_IDF_TARGET_ESP32S3
        const int32_t head = -(uintptr_t)dest & (BLEND_VECTOR - 1);
        const int32_t steps = (w - head - 1)/BLEND_VECTOR;
        if(steps > 0) {
            blend_l8_row(dest, mask, head, color);
            blend_l8_vectors(dest + head, mask + head, steps, &color);
            done = head + steps*BLEND_VECTOR;
        }
#endif
        blend_l8_row(dest + done, mask + done, w - done, color);
    }
}

#ifdef CONFIG_IDF_TARGET_ESP32S3
#define LV_DRAW_SW_COLOR_BLEND_TO_L8(dsc) \
    (fill_l8((dsc)->dest_buf, (dsc)->dest_w, (dsc)->dest_h, (dsc)->dest_stride, \
             lv_color_luminance((dsc)->color)), LV_RESULT_OK)
#endif

#define LV_DRAW_SW_COLOR_BLEND_TO_L8_WITH_MASK(dsc) \
    (blend_l8_mask((dsc)->dest_buf, (dsc)->dest_w, (dsc)->dest_h, (dsc)->dest_stride, \
                   (dsc)->mask_buf, (dsc)->mask_stride, lv_color_luminance((dsc)->color)), LV_RESULT_OK)

#endif

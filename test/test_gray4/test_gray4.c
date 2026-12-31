#include <stdlib.h>
#include <string.h>
#include "unity.h"
#include "gray4.h"
// The LVGL specific macro in here isn't used
#include "../../inc/lv_blend_l8.h"

void setUp(void) {}
void tearDown(void) {}

void test_pack(void) {
    enum { H = 5, STRIDE = 72 };
    static uint32_t buff[H*STRIDE/4];
    static uint8_t img[H*STRIDE], expected[H*STRIDE/2];
    for(int w = 4; w <= STRIDE; w += 4) {
        for(size_t i = 0; i < sizeof(img); i++) img[i] = rand();
        memcpy(buff, img, sizeof(img));
        for(int y = 0; y < H; y++) for(int x = 0; x < w; x += 2) {
            expected[(y*w + x)/2] = (img[y*STRIDE + x] & 0xF0) | (img[y*STRIDE + x + 1] >> 4);
        }
        gray4_pack((uint8_t*)buff, w, H, STRIDE);
        TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, buff, w*H/2);
    }
}

// Every length and alignment around the 32 pixel steps of the vector instructions,
// with and without padding. Only runs those if the test is built for the ESP32-S3
void test_pack_long_rows(void) {
    enum { H = 3, MAX_W = 136, MAX_OFFSET = 12, SIZE = H*(MAX_W + 16) + MAX_OFFSET };
    static uint8_t buff[SIZE + 4] __attribute__((aligned(16)));
    static uint8_t img[SIZE], expected[SIZE/2];
    for(int pad = 0; pad <= 16; pad += 4) for(int offset = 0; offset <= MAX_OFFSET; offset += 4) for(int w = 4; w <= MAX_W; w += 4) {
        const int stride = w + pad;
        for(int i = 0; i < SIZE; i++) img[i] = rand();
        memset(buff, 0xA5, sizeof(buff));
        memcpy(buff + offset, img, H*stride);
        for(int y = 0; y < H; y++) for(int x = 0; x < w; x += 2) {
            expected[(y*w + x)/2] = (img[y*stride + x] & 0xF0) | (img[y*stride + x + 1] >> 4);
        }
        gray4_pack(buff + offset, w, H, stride);
        TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, buff + offset, w*H/2);
        // Nothing may be written past the image
        TEST_ASSERT_EQUAL_HEX8(0xA5, buff[offset + H*stride]);
    }
}

// The same as LVGL's own loop
static uint8_t reference(uint8_t color, uint8_t dest, uint8_t mix) {
    if(mix == 0) return dest;
    if(mix >= 253) return color;
    return ((uint32_t)color*mix + (uint32_t)dest*(255 - mix)) >> 8;
}

void test_blend(void) {
    enum { H = 3, STRIDE = 48 };
    static uint32_t dest_buf[H*STRIDE/4 + 1], mask_buf[H*STRIDE/4 + 1];
    static uint8_t expected[sizeof(dest_buf)];
    uint8_t *const dest = (uint8_t*)dest_buf, *const mask = (uint8_t*)mask_buf;
    // Every alignment of the image and the mask, with runs of solid pixels
    for(int n = 0; n < 4*4*40; n++) {
        const int d0 = n % 4, m0 = n/4 % 4, w = 1 + n/16;
        const uint8_t color = rand();
        for(size_t i = 0; i < sizeof(dest_buf); i++) expected[i] = dest[i] = rand();
        for(size_t i = 0; i < sizeof(mask_buf); i++) mask[i] = (uint8_t[]){0, 255, 255, rand()}[(i/7 + rand()%8/7) % 4];
        for(int y = 0; y < H; y++) for(int x = 0; x < w; x++) {
            uint8_t *e = &expected[d0 + y*STRIDE + x];
            *e = reference(color, *e, mask[m0 + y*STRIDE + x]);
        }
        blend_l8_mask(dest + d0, w, H, STRIDE, mask + m0, STRIDE, color);
        TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, dest, sizeof(dest_buf));
    }
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_pack);
    RUN_TEST(test_pack_long_rows);
    RUN_TEST(test_blend);
    return UNITY_END();
}

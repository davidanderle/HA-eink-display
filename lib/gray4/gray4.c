#include "gray4.h"

// The words below assume a little-endian CPU
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__);
typedef uint32_t __attribute__((may_alias)) word_t;
typedef uint16_t __attribute__((may_alias)) half_t;

// Packs 4 pixels (bytes p3 p2 p1 p0) into 2 bytes
static inline __attribute__((always_inline, const)) uint32_t pack4(uint32_t p) {
    p &= 0xF0F0F0F0;
    p |= p >> 12;                       // 1st byte: p0 p1, 3rd byte: p2 p3
    return (p & 0xFF) | ((p >> 8) & 0xFF00);
}

__attribute__((hot))
void gray4_pack(uint8_t *buff, int32_t w, int32_t h, uint32_t stride) {
    // The output never overtakes the input, as it's half the size
    uint8_t *dst = buff;
    for(int32_t y = 0; y < h; y++) {
        const word_t *src = (const word_t*)(buff + y*stride);
        if(w % 8 == 0 && ((uintptr_t)dst & 3) == 0) {
            word_t *out = (word_t*)dst;
            for(int32_t n = w/8; n > 0; n--, src += 2) {
                const uint32_t lo = pack4(src[0]);
                *out++ = lo | (pack4(src[1]) << 16);
            }
        } else {
            half_t *out = (half_t*)dst;
            for(int32_t n = w/4; n > 0; n--) *out++ = pack4(*src++);
        }
        dst += w/2;
    }
}

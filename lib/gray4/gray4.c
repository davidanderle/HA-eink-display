#include "gray4.h"
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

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

#ifdef CONFIG_IDF_TARGET_ESP32S3
#define VECTOR_BYTES  (16)
// Each step reads two vectors and writes one
#define VECTOR_PIXELS (2*VECTOR_BYTES)

/// @brief Same as pack_row() with the vector instructions of the ESP32-S3, about 12
/// times faster. FreeRTOS saves the q registers like the FPU's, so this must not be
/// called from an interrupt.
/// @param src, dst Aligned to 16 bytes, as the lower address bits are ignored
/// @param steps Number of VECTOR_PIXELS to pack
// GCC doesn't know that this uses the CPU's loop registers, so don't inline it
__attribute__((noinline, hot))
static void pack_vectors(const uint8_t *src, uint8_t *dst, int32_t steps) {
    static const uint8_t masks[2][VECTOR_BYTES] __attribute__((aligned(VECTOR_BYTES))) = {
        { [0 ... VECTOR_BYTES - 1] = 0xF0 },
        { [0 ... VECTOR_BYTES - 1] = 0x0F },
    };
    const uint8_t *mask = masks[0];
    __asm__ volatile(
        "ee.vld.128.ip  q6, %[mask], 16\n"
        "ee.vld.128.ip  q7, %[mask], 0\n"
        "ssai           4\n"
        "loopgtz        %[steps], 1f\n"
        "ee.vld.128.ip  q0, %[src], 16\n"
        "ee.vld.128.ip  q1, %[src], 16\n"
        "ee.vunzip.8    q0, q1\n"          // q0: left pixels, q1: right pixels
        "ee.vsr.32      q1, q1\n"          // Also shifts in bits of the next pixel...
        "ee.andq        q0, q0, q6\n"
        "ee.andq        q1, q1, q7\n"      // ...which this clears
        "ee.orq         q0, q0, q1\n"
        "ee.vst.128.ip  q0, %[dst], 16\n"
        "1:\n"
        : [src] "+r"(src), [dst] "+r"(dst), [mask] "+r"(mask)
        : [steps] "r"(steps)
        : "memory");
}
#endif

static inline __attribute__((always_inline)) void pack_row(const uint8_t *src, uint8_t *dst, int32_t w) {
    const word_t *in = (const word_t*)src;
    if(w % 8 == 0 && ((uintptr_t)dst & 3) == 0) {
        word_t *out = (word_t*)dst;
        for(int32_t n = w/8; n > 0; n--, in += 2) {
            const uint32_t lo = pack4(in[0]);
            *out++ = lo | (pack4(in[1]) << 16);
        }
    } else {
        half_t *out = (half_t*)dst;
        for(int32_t n = w/4; n > 0; n--) *out++ = pack4(*in++);
    }
}

__attribute__((hot))
void gray4_pack(uint8_t *buff, int32_t w, int32_t h, uint32_t stride) {
    // Without any padding, the image is the same as a single long row
    if(stride == (uint32_t)w) {
        w *= h;
        h = 1;
    }

    // The output never overtakes the input, as it's half the size
    uint8_t *dst = buff;
    for(int32_t y = 0; y < h; y++) {
        const uint8_t *src = buff + y*stride;
        int32_t done = 0;
#ifdef CONFIG_IDF_TARGET_ESP32S3
        // True for the full width strips of a complete redraw. The rows of narrower
        // areas are rarely aligned, but they take less than 1ms anyway
        if((((uintptr_t)src | (uintptr_t)dst) & (VECTOR_BYTES - 1)) == 0) {
            const int32_t steps = w/VECTOR_PIXELS;
            pack_vectors(src, dst, steps);
            done = steps*VECTOR_PIXELS;
        }
#endif
        pack_row(src + done, dst + done/2, w - done);
        dst += w/2;
    }
}

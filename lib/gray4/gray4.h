#ifndef GRAY4_H
#define GRAY4_H

#include <stdint.h>

/// @brief Reduces an 8 bit greyscale image to 4 bits per pixel in place, without any
/// padding between the rows. The left pixel is in the upper half of a byte.
/// @param buff Image, aligned to 4 bytes. Aligning it to 16 is faster on the ESP32-S3
/// @param w Width in pixels, a multiple of 4
/// @param h Height in pixels
/// @param stride Bytes between the rows of the 8 bit image, a multiple of 4
void gray4_pack(uint8_t *buff, int32_t w, int32_t h, uint32_t stride);

#endif

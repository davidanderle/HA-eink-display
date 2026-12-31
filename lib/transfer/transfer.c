#include <stdlib.h>
#include <string.h>
#include "transfer.h"

static uint32_t read_u32(const uint8_t *p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

// Same as zlib.crc32() in Python. The table holds the CRC of every 4 bit value, as a
// good compromise between the speed and the size
static uint32_t crc32(const uint8_t *data, size_t len) {
    static const uint32_t table[16] = {
        0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
        0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C,
    };
    uint32_t crc = UINT32_MAX;
    while(len--) {
        crc ^= *data++;
        crc = (crc >> 4) ^ table[crc & 0xF];
        crc = (crc >> 4) ^ table[crc & 0xF];
    }
    return ~crc;
}

void transfer_reset(transfer_t *t) {
    free(t->data);
    *t = (transfer_t){0};
}

static transfer_status_t start(transfer_t *t, const uint8_t *frame, size_t len) {
    transfer_reset(t);
    if(len != 10 || frame[1] != TRANSFER_VERSION) return TRANSFER_ERROR;

    const uint32_t length = read_u32(&frame[2]);
    if(length == 0 || length > TRANSFER_MAX_LEN) return TRANSFER_ERROR;

    t->data = malloc(length + 1);
    if(t->data == NULL) return TRANSFER_ERROR;
    t->length = length;
    t->crc = read_u32(&frame[6]);
    return TRANSFER_IN_PROGRESS;
}

static transfer_status_t append(transfer_t *t, const uint8_t *frame, size_t len, char **out) {
    if(t->data == NULL || len <= 5) goto Abort;

    const size_t n = len - 5;
    if(read_u32(&frame[1]) != t->received || n > t->length - t->received) goto Abort;

    memcpy(t->data + t->received, &frame[5], n);
    t->received += n;
    if(t->received < t->length) return TRANSFER_IN_PROGRESS;

    if(crc32((const uint8_t *)t->data, t->length) != t->crc) goto Abort;
    t->data[t->length] = '\0';
    *out = t->data;
    *t = (transfer_t){0};
    return TRANSFER_DONE;

Abort:
    transfer_reset(t);
    return TRANSFER_ERROR;
}

transfer_status_t transfer_feed(transfer_t *t, const uint8_t *frame, size_t len, char **out) {
    if(len > 0 && frame[0] == TRANSFER_FRAME_START) return start(t, frame, len);
    if(len > 0 && frame[0] == TRANSFER_FRAME_DATA)  return append(t, frame, len, out);
    transfer_reset(t);
    return TRANSFER_ERROR;
}

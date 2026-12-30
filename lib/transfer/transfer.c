#include <stdlib.h>
#include <string.h>
#include "transfer.h"

static uint32_t read_u32(const uint8_t *p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

// Same as zlib.crc32() in Python
static uint32_t crc32(const uint8_t *data, size_t len) {
    uint32_t crc = UINT32_MAX;
    while(len--) {
        crc ^= *data++;
        for(int i = 0; i < 8; i++) {
            crc = (crc >> 1) ^ (0xEDB88320u & -(crc & 1));
        }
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

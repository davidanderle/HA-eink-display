#include <stdlib.h>
#include <string.h>
#include "transfer.h"

static uint32_t read_u32(const uint8_t *p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

void transfer_reset(transfer_t *t) {
    free(t->data);
    *t = (transfer_t){0};
}

static transfer_status_t start(transfer_t *t, const uint8_t *frame, size_t len) {
    transfer_reset(t);
    if(len != TRANSFER_START_LEN || frame[1] != TRANSFER_VERSION) return TRANSFER_ERROR;

    const uint32_t length = read_u32(&frame[2]);
    if(length == 0 || length > TRANSFER_MAX_LEN) return TRANSFER_ERROR;

    t->data = malloc(length);
    if(t->data == NULL) return TRANSFER_ERROR;
    t->length = length;
    memcpy(t->start, frame, len);
    return TRANSFER_IN_PROGRESS;
}

static transfer_status_t append(transfer_t *t, const uint8_t *frame, size_t len) {
    const size_t n = len - 5;
    if(t->data == NULL || len <= 5 || read_u32(&frame[1]) != t->received || n > t->length - t->received) {
        transfer_reset(t);
        return TRANSFER_ERROR;
    }

    memcpy(t->data + t->received, &frame[5], n);
    t->received += n;
    return t->received < t->length ? TRANSFER_IN_PROGRESS : TRANSFER_DONE;
}

transfer_status_t transfer_feed(transfer_t *t, const uint8_t *frame, size_t len) {
    if(len > 0 && frame[0] == TRANSFER_FRAME_START) return start(t, frame, len);
    if(len > 0 && frame[0] == TRANSFER_FRAME_DATA)  return append(t, frame, len);
    transfer_reset(t);
    return TRANSFER_ERROR;
}

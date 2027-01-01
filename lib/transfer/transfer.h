#ifndef TRANSFER_H
#define TRANSFER_H

#include <stddef.h>
#include <stdint.h>

// A BLE attribute holds 512 bytes at most, so messages are sent in frames. All
// the integers are little-endian.
//   START: 0x01 | version (u8) | length of the data (u32) | counter (u64) | nonce (12 bytes)
//   DATA:  0x02 | offset (u32) | bytes...
// The data is encrypted, see secure.h. DATA frames must be sent in order. A START frame
// restarts the transfer.
// The last write has to be acknowledged, as its reply tells if the message is complete and
// authentic. Through an ESPHome Bluetooth proxy all of them have to be, as it also replies
// to those that aren't, which can't be told apart from the last reply.
#define TRANSFER_VERSION     (2)
#define TRANSFER_FRAME_START (0x01)
#define TRANSFER_FRAME_DATA  (0x02)
#define TRANSFER_START_LEN   (26)
#define TRANSFER_MAX_LEN     (32*1024)

typedef enum {
    TRANSFER_IN_PROGRESS,
    TRANSFER_DONE,  // All the data is here. Call transfer_reset() after using it
    TRANSFER_ERROR, // The transfer is aborted, start again
} transfer_status_t;

typedef struct {
    uint8_t start[TRANSFER_START_LEN]; // The whole START frame
    uint8_t *data; // NULL if there's no transfer going on
    size_t length;
    size_t received;
} transfer_t;

/// @brief Processes a frame
transfer_status_t transfer_feed(transfer_t *t, const uint8_t *frame, size_t len);
/// @brief Frees the data
void transfer_reset(transfer_t *t);

#endif

#ifndef TRANSFER_H
#define TRANSFER_H

#include <stddef.h>
#include <stdint.h>

// A BLE attribute holds 512 bytes at most, so messages are sent in frames. All
// the integers are little-endian.
//   START: 0x01 | version (u8) | message length (u32) | message CRC32 (u32)
//   DATA:  0x02 | offset (u32) | bytes...
// DATA frames must be sent in order. A START frame restarts the transfer.
// The first write has to be acknowledged (it triggers the pairing), and the last one
// too, as its reply tells if the message is complete and correct. Through an ESPHome
// Bluetooth proxy all of them have to be, as it also replies to those that aren't, which
// can't be told apart from the last reply.
#define TRANSFER_VERSION     (1)
#define TRANSFER_FRAME_START (0x01)
#define TRANSFER_FRAME_DATA  (0x02)
#define TRANSFER_MAX_LEN     (32*1024)

typedef enum {
    TRANSFER_IN_PROGRESS,
    TRANSFER_DONE,  // The message is complete and its CRC matches
    TRANSFER_ERROR, // The transfer is aborted, start again
} transfer_status_t;

typedef struct {
    char *data;
    size_t length;
    size_t received;
    uint32_t crc;
} transfer_t;

/// @brief Processes a frame. 
/// @param out [out] On TRANSFER_DONE it's set to the message, terminated with a 
/// '\0'. The caller must free it. 
transfer_status_t transfer_feed(transfer_t *t, const uint8_t *frame, size_t len, char **out);
void transfer_reset(transfer_t *t);

#endif

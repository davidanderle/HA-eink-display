#ifndef SECURE_H
#define SECURE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "transfer.h"

// HA and the display share a random 16 byte key. Until they do, the screen shows a one-time
// setup key, as a QR code. HA uses that once, to send the real one.
//
// Messages are encrypted with AES-256-GCM:
//   key:             HMAC-SHA256(shared key, "eink v2 msg")
//   nonce:           random, in the START frame
//   additional data: the whole START frame
// The data ends with the 16 byte tag. The counter in the START frame has to be higher than
// the last one, so that nobody can send a recorded message again.
//
// With the setup key, the only valid message is the 16 bytes of the real key.
//
// Advertisements are encrypted as BTHome defines it, see https://bthome.io/encryption. Their
// key is the first 16 bytes of HMAC-SHA256(shared key, "eink v2 bthome").

#define SECURE_KEY_LEN      (16)
// Counter and MIC at the end of an advertisement
#define SECURE_ADV_OVERHEAD (8)

typedef enum {
    SECURE_MESSAGE,
    SECURE_PAIRED,    // It was the real key, which is saved now
    SECURE_WRONG_KEY, // Or damaged. They can't be told apart
    SECURE_OLD,       // It's been sent before
    SECURE_FAILED,    // Something is wrong on this side
} secure_result_t;

/// @brief Loads the key. NVS must be initialised, and the Bluetooth controller enabled, as
/// that's the source of the random numbers
void secure_init(void);
bool secure_is_paired(void);
/// @brief Forgets the shared key, and makes a new setup key
void secure_forget(void);
/// @brief The setup key in hex
void secure_get_setup_key(char out[2*SECURE_KEY_LEN + 1]);
/// @brief Decrypts a complete transfer
/// @param out [out] On SECURE_MESSAGE it's set to the message, terminated with a '\0'. The
/// caller must free it
secure_result_t secure_open(const transfer_t *t, char **out);
/// @brief Encrypts the objects of a BTHome advertisement
/// @param addr Bluetooth address, in the order it's written
/// @param out [out] len + SECURE_ADV_OVERHEAD bytes
bool secure_seal_adv(const uint8_t addr[6], uint8_t device_info, const uint8_t *objects, size_t len, uint8_t *out);

#endif

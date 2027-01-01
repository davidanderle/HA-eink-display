#ifndef H_BLE
#define H_BLE

#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

typedef enum {
    BLE_EVENT_MESSAGE, // A message from HA, decrypted
    BLE_EVENT_PAIRED,  // HA has sent the shared key
    BLE_EVENT_BUTTON,  // Not from BLE, but it shares the queue
} ble_event_type_t;

typedef struct {
    ble_event_type_t type;
    char *msg; // Terminated with a '\0'. The consumer must free() it
} ble_event_t;

/// @brief Starts the BLE stack and advertises
/// @param rx_queue Queue of ble_event_t
/// @param adv_interval_ms Advertising interval
/// @param sleeps True if it only advertises for a moment, with long pauses
void ble_init(QueueHandle_t rx_queue, uint32_t adv_interval_ms, bool sleeps, uint8_t battery_percent);
/// @brief Must be called before deep sleep
void ble_deinit(void);
bool ble_is_connected(void);
void ble_set_battery_level(uint8_t percent);
/// @brief Reports to HA when the panel was last refreshed
/// @param unix_time Seconds since 1970, UTC
void ble_set_last_refresh(uint32_t unix_time);
/// @brief Tells HA that the button was pressed, which asks it for an update
void ble_announce_button(void);
/// @brief Advertises what it should, e.g. after the pairing was forgotten
void ble_update_adv(void);
/// @brief Reports app_error_get() to HA, if it has changed
void ble_update_error(void);

#endif

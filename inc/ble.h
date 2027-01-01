#ifndef H_BLE
#define H_BLE

#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

/// @brief Starts the BLE stack and advertises
/// @param rx_queue Queue of char*. Each complete message received is pushed as a 
/// '\0' terminated string, that the consumer must free().
/// @param adv_interval_ms Advertising interval
void ble_init(QueueHandle_t rx_queue, uint32_t adv_interval_ms, uint8_t battery_percent);
/// @brief Must be called before deep sleep
void ble_deinit(void);
bool ble_is_connected(void);
void ble_set_battery_level(uint8_t percent);
/// @brief Reports to HA when the panel was last refreshed
/// @param unix_time Seconds since 1970, UTC
void ble_set_last_refresh(uint32_t unix_time);
/// @brief Reports app_error_get() to HA, if it has changed
void ble_update_error(void);

#endif

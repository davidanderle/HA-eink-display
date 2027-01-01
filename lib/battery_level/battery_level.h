#ifndef BATTERY_LEVEL_H
#define BATTERY_LEVEL_H

#include <stdint.h>

/// @brief Moving average of the battery's voltage. Start with all zeros
typedef struct {
    uint32_t average; // In 1/256 mV
    uint8_t readings; // Until it has the full length
    uint8_t percent;
} battery_level_t;

/// @brief Adds a reading to the average. The percentage only changes once the average
/// has moved by a whole percent, so that noise can't make it flicker
/// @param length Of the moving average, in readings
/// @return State of charge in percent (0-100)
uint8_t battery_level_update(battery_level_t *level, uint32_t mv, uint8_t length);

#endif

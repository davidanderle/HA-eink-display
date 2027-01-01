#ifndef BATTERY_H
#define BATTERY_H

#include <stdbool.h>
#include <stdint.h>

/// @param average_len Length of the moving average, in readings
/// @return False if the ADC is not available
bool battery_init(uint8_t average_len);
/// @brief Measures the battery and adds that to the moving average, so call it at
/// regular intervals
/// @return State of charge in percent (0-100), or 100 if the ADC is not available
uint8_t battery_measure(void);

#endif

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
/// @brief True if the average is so low that going on would damage the battery
/// @param was_empty It takes a higher voltage to start again, as it rises without a load
bool battery_is_empty(bool was_empty);
/// @brief Starts the average again, as the battery may have been charged in the meantime
void battery_restart(void);

#endif

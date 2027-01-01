#ifndef BUTTON_H
#define BUTTON_H

#include <stdbool.h>
#include "driver/gpio.h"

// The BOOT button of the ProS3. It only enters the download mode if it's held while the
// ESP32 is being reset, otherwise it's free to use
#define BUTTON_GPIO    (0)
#define BUTTON_LONG_MS (5*1000)

typedef enum {
    BUTTON_NOTHING, // Just a glitch
    BUTTON_SHORT,
    BUTTON_LONG,
} button_press_t;

/// @brief The ISR service of the GPIOs has to be installed
/// @param isr Called once when the button is pressed, then not until button_rearm()
void button_init(gpio_isr_t isr, void *arg);
/// @brief Waits until it's released, or it's been held for BUTTON_LONG_MS
button_press_t button_wait(void);
/// @brief Waits until it's released, and gets ready for the next press
void button_rearm(void);
/// @brief Lets the button end the deep sleep
void button_prepare_deep_sleep(void);

#endif

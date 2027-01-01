#include "button.h"
#include "esp_sleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define POLL_MS     (20)
#define DEBOUNCE_MS (2*POLL_MS)

static bool is_pressed(void) {
    return gpio_get_level(BUTTON_GPIO) == 0;
}

static gpio_isr_t callback;
static void button_isr(void *arg) {
    // It's triggered by the level, as only that works in light sleep
    gpio_intr_disable(BUTTON_GPIO);
    callback(arg);
}

static void configure_pin(void) {
    gpio_hold_dis(BUTTON_GPIO);
    gpio_config(&(gpio_config_t) {
        .pin_bit_mask = 1ULL << BUTTON_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    });
}

void button_init(gpio_isr_t isr, void *arg) {
    callback = isr;
    configure_pin();
    gpio_sleep_sel_dis(BUTTON_GPIO);
    gpio_isr_handler_add(BUTTON_GPIO, button_isr, arg);
    // Sets the type of the interrupt too
    gpio_wakeup_enable(BUTTON_GPIO, GPIO_INTR_LOW_LEVEL);
    esp_sleep_enable_gpio_wakeup();
    gpio_intr_enable(BUTTON_GPIO);
}

button_press_t button_wait(void) {
    const TickType_t start = xTaskGetTickCount();
    button_press_t press = BUTTON_NOTHING;
    while(is_pressed() && press != BUTTON_LONG) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        const TickType_t held = xTaskGetTickCount() - start;
        press = held >= pdMS_TO_TICKS(BUTTON_LONG_MS) ? BUTTON_LONG
              : held >= pdMS_TO_TICKS(DEBOUNCE_MS)    ? BUTTON_SHORT : BUTTON_NOTHING;
    }
    return press;
}

void button_rearm(void) {
    while(is_pressed()) vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    vTaskDelay(pdMS_TO_TICKS(DEBOUNCE_MS));
    gpio_intr_enable(BUTTON_GPIO);
}

void button_prepare_deep_sleep(void) {
    // Only works in light sleep, and it would keep the RTC peripherals powered
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_GPIO);
    // It may go back to sleep before button_init(). Without the pull-up it would be pressed
    configure_pin();
    gpio_hold_en(BUTTON_GPIO); // Keeps the pull-up
    esp_sleep_enable_ext1_wakeup_io(1ULL << BUTTON_GPIO, ESP_EXT1_WAKEUP_ANY_LOW);
}

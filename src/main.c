#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_sleep.h"
#include "esp_spiffs.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "src/core/lv_refr_private.h"
#include "app_error.h"
#include "battery.h"
#include "button.h"
#include "ble.h"
#include "display.h"
#include "json_pool.h"
#include "model.h"
#include "secure.h"
#include "ui.h"

// TODO: Using TinyUSB, an USB mass storage device should be implemented to
// store json files that are displayed on the UI. This setup is rather involved.
// TODO: Separate the IT8951 in a git submodule and add it as a library
// TODO: ESP32-S3/esptool has a bug that sometimes prevents the unit from
// rebooting from the bootloader using the RTS/DTS pins (see here: 
// https://github.com/espressif/arduino-esp32/issues/6762#issuecomment-1182821492)
// Try to set ESP_CONSOLE_USB_SERIAL_JTAG in the menuconfig (prevents USB mass 
// storage from working) and set init state of RTS/DTS to 0 at upload
// TODO: Could merge the ext_montserrat_14 and the lv_montserrat_14 (to get the
// extra icon glyps) to save some flash

// 0: Always connectable, light sleeps in between
// 1: Deep sleeps, and wakes up periodically to ask HA for new data
#ifndef APP_DEEP_SLEEP
#define APP_DEEP_SLEEP 0
#endif

#define WAKEUP_PERIOD_US     (15*60*1000000ULL)
// With an empty battery it only measures if that has been charged, which takes ~0.1s
#define EMPTY_PERIOD_US      (60*60*1000000ULL)
// How long to advertise for after waking up. HA has to connect in this window
#define ADV_WINDOW_MS        (5*1000)
// After a reset, leave more time to pair
#define ADV_WINDOW_RESET_MS  (60*1000)
// The same without a pairing, as that takes a few steps in HA
#define ADV_WINDOW_SETUP_MS  (10*60*1000)
// After the button was pressed. HA collects the data first, unlike after other wake-ups
#define ADV_WINDOW_BUTTON_MS (20*1000)
// How long to advertise for after a refresh, to report it
#define ADV_REFRESHED_MS     (1*1000)
// How much longer it may stay awake, in case HA doesn't disconnect
#define MAX_AWAKE_MS         (120*1000)
#define ADV_INTERVAL_MS      (APP_DEEP_SLEEP ? 100 : 250)

// Enables the regulator of the ProS3's RGB LED. Nothing on the board pulls this pin
#define LED_PWR_EN_GPIO      (17)

#define BATTERY_PERIOD_MS    (60*1000)
// The readings are noisy, so they are averaged over ~1 hour. In deep sleep there's only one
// at each wake-up, and the average covers ~8 hours
#define BATTERY_AVERAGE      (APP_DEEP_SLEEP ? 32 : 64)

// ~6KB is used
#define UI_TASK_STACK_SIZE   (10*1024)
// The clock starts from 1970, until a message sets it
#define CLOCK_SET_AFTER      (1700000000)
// HA sends everything at midnight, even if nothing has changed
#define NO_DATA_AFTER_S      (25*60*60)
// Received messages that wait for the UI task
#define RX_QUEUE_LEN         (4)

static const char *tag = "main";
static const char *const json_path = "/spiffs/ui_data.json";
static lv_display_t *disp;
// Charge on the screen. It has to survive the deep sleep, just like the image
static RTC_DATA_ATTR uint8_t shown_battery;
// Error on the screen, it has to survive too
static RTC_DATA_ATTR uint8_t shown_error;
static RTC_DATA_ATTR time_t last_message;
// The QR code is on the screen instead of the data
static RTC_DATA_ATTR bool is_setup_shown;
// The battery is empty, so it doesn't use Bluetooth or the display until it's charged
static RTC_DATA_ATTR bool is_empty;
// Crashes in a row. Unlike the rest, it also survives the reset after a crash
static RTC_NOINIT_ATTR struct { uint32_t magic, count; bool in_display; } crashes;
#define CRASHES_MAGIC        (0xC4A54E5)
// After this many it only tries again after a deep sleep, which gets longer with each one
#define CRASHES_TOLERATED    (2)
#define CRASHED_SLEEP_MAX_US (12*60*60*1000000ULL)
// Measured before the BLE stack starts
static uint8_t boot_battery;

static uint32_t lv_tick_ms(void) {
    return (uint32_t)(esp_timer_get_time() / 1000);
}

/// @brief Updates the battery on the screen. It isn't worth a refresh of its own, and it would
/// draw during HA's quiet hours too, so only call it if something else is drawn. HA gets it
/// from the advertisements
static void show_battery(uint8_t percent) {
    if(percent != shown_battery) {
        shown_battery = percent;
        ui_set_battery(percent);
    }
}

/// @brief Updates the error on the screen. Drawn by the next render()
static void show_error(void) {
    const app_error_t error = app_error_get_visible();
    if(error != shown_error) {
        shown_error = error;
        ui_set_error(error, app_error_name(error));
        ui_apply(model_get());
    }
}

static void show_setup(bool show) {
    is_setup_shown = show;
    if(show) {
        char key[2*SECURE_KEY_LEN + 1];
        secure_get_setup_key(key);
        // For pairing with a PC, see README. Whoever has the USB cable can see the screen too
        ESP_LOGI(tag, "Setup key: %s", key);
        ui_show_setup(key);
    } else {
        ui_hide_setup();
    }
    display_refresh_all();
}

/// @brief Draws what has changed and refreshes those parts of the panel
/// @param save Save the data as well, while the panel is busy
static void render(bool save) {
    lv_refr_now(disp);
    const bool is_refreshing = display_is_refreshing();
    // After a reset the panel is redrawn from this file
    if(save) {
        const bool saved = model_save(json_path);
        if(!saved) ESP_LOGE(tag, "Failed to save the data");
        app_error_report(ERROR_STORAGE, !saved);
    }
    if(!display_finish() && display_recover()) {
        // The panel has been cleared, so redraw everything
        lv_obj_invalidate(lv_screen_active());
        lv_refr_now(disp);
        display_finish();
    }
    app_error_report(ERROR_DISPLAY, !display_is_ok());
    if(!display_is_ok()) {
        ESP_LOGE(tag, "Failed to update the display");
    } else if(is_refreshing && time(NULL) > CLOCK_SET_AFTER) {
        ble_set_last_refresh(time(NULL));
    }
}

/// @brief Loads the data that was on the screen. As it takes a while, it's only done
/// when it's needed, and not at each wake-up from deep sleep
static void load_data(void) {
    // SPI Flash File System. Stores the data shown on the UI, received thru BLE
    esp_err_t err = esp_vfs_spiffs_register(&(esp_vfs_spiffs_conf_t) {
      .base_path = "/spiffs",
      .partition_label = NULL,
      .max_files = 1,
      .format_if_mount_failed = true
    });
    if(err != ESP_OK) ESP_LOGE(tag, "Failed to mount SPIFFS: %s", esp_err_to_name(err));
    app_error_report(ERROR_STORAGE, err != ESP_OK);
    model_load(json_path);
}

/// @brief Builds the UI from the saved data
/// @param from_deep_sleep If the panel still shows that data, nothing is drawn. Otherwise
/// everything is drawn by the next render(), together with the new data
static void ui_start(uint8_t battery, bool from_deep_sleep) {
    // 1872x1404 E-Ink VB3300-KCA 4bpp display, mounted in portrait. LVGL 
    // renders in L8 into two ping-pong buffers: while one is being sent, it draws
    // the next strip into the other. display_flush() reduces them to 4bpp in place,
    // and the controller rotates the image
    // DMA_ATTR would make them part of the image, and loading those zeros takes 6ms at each
    // wake-up. Static data is in the internal RAM anyway, where the DMA can reach it
    __attribute__((aligned(16))) static uint8_t draw_buff[2][DISPLAY_DRAW_BUF_SIZE];
    static_assert(DISPLAY_DRAW_BUF_SIZE % 16 == 0, "gray4_pack() is slower if a buffer isn't aligned");

    // After a reset the IT8951 may have to boot and clear the panel, so start with that
    if(!from_deep_sleep) {
        display_init();
        load_data();
    }

    lv_init();
    lv_tick_set_cb(lv_tick_ms);
    disp = lv_display_create(DISPLAY_UI_W, DISPLAY_UI_H);
    // display_flush() expects L8
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_L8);
    lv_display_add_event_cb(disp, display_rounder, LV_EVENT_INVALIDATE_AREA, NULL);
    lv_display_set_buffers(disp, draw_buff[0], draw_buff[1], sizeof(draw_buff[0]), LV_DISPLAY_RENDER_MODE_PARTIAL);
    // A new display is entirely invalid. Forget that, instead of drawing a blank frame
    lv_inv_area(disp, NULL);
    lv_display_set_flush_cb(disp, display_flush);

    // If the panel already shows the saved data, just rebuild the widgets without
    // drawing them, so that the next render() only refreshes what's new
    if(!from_deep_sleep) {
        shown_battery = battery;
        shown_error = app_error_get_visible();
        is_setup_shown = !secure_is_paired();
    }
    lv_display_enable_invalidation(disp, false);
    ui_init();
    ui_set_error(shown_error, app_error_name(shown_error));
    ui_apply(model_get());
    ui_set_battery(shown_battery);
    if(is_setup_shown) show_setup(true);
    lv_obj_update_layout(lv_screen_active());
    lv_display_enable_invalidation(disp, true);

    if(!from_deep_sleep) {
        lv_obj_invalidate(lv_screen_active());
        render(false);
        return;
    }

    // The IT8951 draws a lot of power, so it's only woken up now that the UI is ready
    display_init();
    if(!display_is_image_retained()) lv_obj_invalidate(lv_screen_active());
}

// First day of the calendar (yesterday), or an empty string
static void get_first_day(char *out, size_t len) {
    const cJSON *calendar = cJSON_GetArrayItem(cJSON_GetObjectItem(model_get(), "calendars"), 0);
    const cJSON *day = cJSON_GetArrayItem(cJSON_GetObjectItem(calendar, "days"), 0);
    const char *date = cJSON_GetStringValue(cJSON_GetObjectItem(day, "date"));
    strlcpy(out, date ? date : "", len);
}

static void handle_message(const char *msg, uint8_t battery) {
    char before[16], after[16];
    get_first_day(before, sizeof(before));
    int64_t timestamp;
    const model_result_t result = model_merge(msg, &timestamp);
    get_first_day(after, sizeof(after));

    if(result == MODEL_INVALID) ESP_LOGE(tag, "The message is not a JSON object");
    if(timestamp > CLOCK_SET_AFTER) settimeofday(&(struct timeval) { .tv_sec = timestamp }, NULL);
    app_error_report(ERROR_MESSAGE, result == MODEL_INVALID);
    if(result != MODEL_INVALID) {
        app_error_report(ERROR_RESTART, false);
        app_error_report(ERROR_NO_DATA, false);
        last_message = time(NULL);
    }
    if(result == MODEL_UNCHANGED) crashes.count = 0;
    if(result != MODEL_UPDATED) return;

    display_wake();
    ui_apply(model_get());
    show_battery(battery);
    show_error();
    // Partial updates leave faint ghosts behind, so refresh everything daily
    if(strcmp(before, after) != 0) display_refresh_all();
    render(true);
    // It was drawn and saved
    crashes.count = 0;
}

/// @param press What the button did. The UI must have been started
static void handle_button(button_press_t press) {
    if(press == BUTTON_LONG) {
        ESP_LOGW(tag, "Forgetting the pairing");
        secure_forget();
        app_error_report(ERROR_NOT_PAIRED, true);
        ble_update_adv();
        show_setup(true);
    } else if(secure_is_paired()) {
        ble_announce_button();
        return;
    } else {
        show_setup(!is_setup_shown);
    }
    show_error();
    render(false);
}

/// @brief Sleeps right away. Bluetooth must be off
static void enter_deep_sleep(uint64_t period_us) {
    display_prepare_deep_sleep();
    // The pins float in deep sleep, which could turn the supply of the LED on
    gpio_hold_en(LED_PWR_EN_GPIO);
    // The ROM would print its boot messages at each wake-up
    esp_deep_sleep_disable_rom_logging();
    esp_sleep_enable_timer_wakeup(period_us);
    button_prepare_deep_sleep();
    esp_deep_sleep_start();
}

static void deep_sleep(void) {
    ESP_LOGI(tag, "Entering deep sleep");
    ble_deinit();
    enter_deep_sleep(is_empty ? EMPTY_PERIOD_US : WAKEUP_PERIOD_US);
}

static void button_isr(void *arg) {
    BaseType_t xHigherPriorityTaskWoken = pdFALSE;
    xQueueSendFromISR((QueueHandle_t)arg, &(ble_event_t) { .type = BLE_EVENT_BUTTON }, &xHigherPriorityTaskWoken);
    portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}

// LVGL's rendering needs far more stack than the default main task provides, so
// everything LVGL related runs in a dedicated task.
static void ui_task(void *arg) {
    QueueHandle_t rx_queue = arg;
    uint8_t battery = boot_battery;
    const bool from_deep_sleep = esp_reset_reason() == ESP_RST_DEEPSLEEP;
    const bool from_button = from_deep_sleep && (esp_sleep_get_wakeup_causes() & BIT(ESP_SLEEP_WAKEUP_EXT1));
    bool ui_started = false;

    // After a deep sleep the panel still shows the last data, so there's no need
    // to start the UI until there's something new to show
    if(!from_deep_sleep) {
        ui_start(battery, false);
        ui_started = true;
    }

    const uint32_t start = lv_tick_ms();
    uint32_t measured = start;
    // Time awake after which it may go back to deep sleep
    uint32_t window = (from_button || !from_deep_sleep) && !secure_is_paired() ? ADV_WINDOW_SETUP_MS
                    : from_button ? ADV_WINDOW_BUTTON_MS
                    : from_deep_sleep ? ADV_WINDOW_MS : ADV_WINDOW_RESET_MS;
    button_init(button_isr, rx_queue);
    // A short press is over by now, so it can't trigger the interrupt
    bool is_press_missed = from_button && gpio_get_level(BUTTON_GPIO) != 0;
    while(true) {
        const uint32_t since_measured = lv_tick_ms() - measured;
        uint32_t timeout = since_measured < BATTERY_PERIOD_MS ? BATTERY_PERIOD_MS - since_measured : 0;
        if(APP_DEEP_SLEEP) {
            const uint32_t awake = lv_tick_ms() - start;
            // Sleep through the window, and only poll while waiting for a disconnection
            timeout = awake < window && !ble_is_connected() ? window - awake + 1 : 100;
        }
        ble_event_t event;
        if(is_press_missed || xQueueReceive(rx_queue, &event, pdMS_TO_TICKS(timeout))) {
            if(is_press_missed) event = (ble_event_t) { .type = BLE_EVENT_BUTTON };
            if(model_get() == NULL) load_data();
            button_press_t press = BUTTON_NOTHING;
            if(event.type == BLE_EVENT_BUTTON) press = is_press_missed ? BUTTON_SHORT : button_wait();
            is_press_missed = false;

            // After a deep sleep it's only started if there's something to draw
            const bool is_needed = event.type == BLE_EVENT_MESSAGE ? model_is_news(event.msg)
                                 : event.type == BLE_EVENT_PAIRED  ? is_setup_shown
                                 : press == BUTTON_LONG || (press == BUTTON_SHORT && !secure_is_paired());
            if(!ui_started && is_needed) {
                ui_start(battery, true);
                ui_started = true;
            }

            switch(event.type) {
                case BLE_EVENT_MESSAGE: {
                    handle_message(event.msg, battery);
                    free(event.msg);
                    // HA has nothing more to send, so only stay awake to report the refresh.
                    // After a reset leave the time to set it up
                    const uint32_t reported = lv_tick_ms() - start + ADV_REFRESHED_MS;
                    window = from_deep_sleep ? reported : LV_MAX(window, reported);
                    break;
                }
                case BLE_EVENT_PAIRED:
                    last_message = time(NULL);
                    if(is_setup_shown) {
                        show_setup(false);
                        show_error();
                        render(false);
                    }
                    // The data comes next
                    window = lv_tick_ms() - start + ADV_WINDOW_RESET_MS;
                    break;
                case BLE_EVENT_BUTTON:
                    if(press != BUTTON_NOTHING) {
                        handle_button(press);
                        window = lv_tick_ms() - start + (secure_is_paired() ? ADV_WINDOW_BUTTON_MS : ADV_WINDOW_SETUP_MS);
                    }
                    button_rearm();
                    break;
            }
        } else if(!APP_DEEP_SLEEP) {
            measured = lv_tick_ms();
            battery = battery_measure();
            ble_set_battery_level(battery);
            show_error();
            render(false);
        }
        app_error_report(ERROR_NO_DATA, secure_is_paired() && time(NULL) - last_message > NO_DATA_AFTER_S);
        ble_update_error();

        const uint32_t awake = lv_tick_ms() - start;
        if(APP_DEEP_SLEEP && uxQueueMessagesWaiting(rx_queue) == 0 &&
           ((awake > window && !ble_is_connected()) || awake > window + MAX_AWAKE_MS)) {
            if(app_error_get_visible() != shown_error) {
                if(model_get() == NULL) load_data();
                if(!ui_started) ui_start(battery, true);
                show_error();
                render(false);
            }
            deep_sleep();
        }
    }
}

// malloc() would take small blocks from the internal RAM. A large message would use all
// of it up, and then even opening a file aborts
static void *psram_malloc(size_t size) {
    return heap_caps_malloc_prefer(size, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_DEFAULT);
}

void app_main(void) {
    ESP_LOGI(tag, "Starting HA E-Ink display...");

    json_pool_init(psram_malloc);
    cJSON_InitHooks(&(cJSON_Hooks) { .malloc_fn = json_pool_malloc, .free_fn = json_pool_free });

    // Light sleep automatically whenever all the tasks are idle
    ESP_ERROR_CHECK(esp_pm_configure(&(esp_pm_config_t) {
        .max_freq_mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
        .min_freq_mhz = 40,
        .light_sleep_enable = true,
    }));
    
    // The LED draws current even when it's dark, so keep it off, in light sleep too
    gpio_config(&(gpio_config_t) {
        .pin_bit_mask = (1ULL << LED_PWR_EN_GPIO),
        .mode = GPIO_MODE_OUTPUT,
    });
    gpio_set_level(LED_PWR_EN_GPIO, false);
    gpio_sleep_sel_dis(LED_PWR_EN_GPIO);
    // Held during deep sleep
    gpio_hold_dis(LED_PWR_EN_GPIO);

    if(crashes.magic != CRASHES_MAGIC) {
        crashes.magic = CRASHES_MAGIC;
        crashes.count = 0;
        crashes.in_display = false;
    }
    switch(esp_reset_reason()) {
        case ESP_RST_PANIC:
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT:
        case ESP_RST_BROWNOUT:
            app_error_report(ERROR_RESTART, true);
            crashes.count++;
            if(APP_DEEP_SLEEP && crashes.count > CRASHES_TOLERATED) {
                // Otherwise it could restart all the time, until the battery is empty
                const uint32_t doubled = LV_MIN(crashes.count - CRASHES_TOLERATED - 1, 6);
                ESP_LOGE(tag, "Crashed %lu times in a row", (unsigned long)crashes.count);
                // The IT8951 would stay awake all that time. Skip it if that's what has crashed
                if(!crashes.in_display) {
                    crashes.in_display = true;
                    ESP_ERROR_CHECK(gpio_install_isr_service(0));
                    display_init();
                    display_finish();
                }
                crashes.in_display = false;
                enter_deep_sleep(LV_MIN(WAKEUP_PERIOD_US << doubled, CRASHED_SLEEP_MAX_US));
            }
            break;
        default:
            break;
    }

    app_error_report(ERROR_BATTERY, !battery_init(BATTERY_AVERAGE));
    const bool was_empty = is_empty;
    if(was_empty) battery_restart();
    boot_battery = battery_measure();
    is_empty = APP_DEEP_SLEEP && battery_is_empty(was_empty);
    // A press of the button still shows what's wrong, and tells HA
    if(was_empty && is_empty && (esp_sleep_get_wakeup_causes() & BIT(ESP_SLEEP_WAKEUP_TIMER))) {
        enter_deep_sleep(EMPTY_PERIOD_US);
    }
    app_error_report(ERROR_EMPTY, is_empty);
    // The clock keeps going during a reset, but this is lost
    if(last_message == 0) last_message = time(NULL);

    static StaticQueue_t rx_queue_ctrl;
    static uint8_t rx_queue_storage[RX_QUEUE_LEN * sizeof(ble_event_t)];
    QueueHandle_t rx_queue = xQueueCreateStatic(RX_QUEUE_LEN, sizeof(ble_event_t), rx_queue_storage, &rx_queue_ctrl);

    ESP_ERROR_CHECK(gpio_install_isr_service(0));
    ble_init(rx_queue, ADV_INTERVAL_MS, APP_DEEP_SLEEP, boot_battery);

    static StaticTask_t ui_task_ctrl;
    static StackType_t ui_task_stack[UI_TASK_STACK_SIZE];
    xTaskCreateStatic(ui_task, "ui", UI_TASK_STACK_SIZE, rx_queue, 5, ui_task_stack, &ui_task_ctrl);
}

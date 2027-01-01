#include "it8951.h"
#include "gray4.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_sleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "hal/spi_ll.h"
#include "display.h"

static const char *tag = "DISPLAY";

static bool it8951_transcieve(const void *txdata, void *rxdata, size_t len);
static bool it8951_write_begin(const void *txdata, size_t len);
static bool it8951_write_end(void);
static void it8951_delay_ms(uint32_t ms);
static void it8951_set_ncs(bool state);
static bool it8951_wait_hrdy(void);
static bool it8951_get_hrdy(void);

static stIT8951_Handler_t it8951_hdlr = {
    .spi_transcieve  = it8951_transcieve,
    .spi_write_begin = it8951_write_begin,
    .spi_write_end   = it8951_write_end,
    .set_ncs         = it8951_set_ncs,
    .wait_hrdy       = it8951_wait_hrdy,
    .get_hrdy        = it8951_get_hrdy,
    .delay_ms        = it8951_delay_ms,
    .vcom_mv         = DISPLAY_VCOM_MV,
};
static spi_device_handle_t spi;
// Blocks the light sleep while the IT8951 is in use, except in display_finish()
static esp_pm_lock_handle_t pm_lock;
static bool is_ok = false;
static bool is_awake = false;
// The panel has been told to refresh, see display_finish()
static bool is_refreshing = false;
static bool is_full_refresh_due = false;
// The panel is being cleared, see controller_init()
static bool is_clearing = false;
// It has been woken up, but it may have lost its power while it was asleep
static bool is_check_due = false;

static const gpio_num_t ncs = 34;
static const gpio_num_t hrdy = 9;
static const gpio_num_t spi_mosi = 35;
static const gpio_num_t spi_miso = 37;
static const gpio_num_t spi_clk = 36;

#define min(a,b)             \
({                           \
    __typeof__ (a) _a = (a); \
    __typeof__ (b) _b = (b); \
    _a < _b ? _a : _b;       \
})

// Max DMA transfer byte length on the ESP32-S3 is (1<<18)/8=32768. A strip of the
// screen has to fit in one transfer
#define SPI_MAX_TRANSFER_SIZE (SPI_LL_DMA_MAX_BIT_LEN/8)
static_assert(SPI_MAX_TRANSFER_SIZE*8 == SPI_LL_DMA_MAX_BIT_LEN, "SPI_LL_DMA_MAX_BIT_LEN must be a whole number of bytes");
static_assert(DISPLAY_DRAW_BUF_SIZE/2 <= SPI_MAX_TRANSFER_SIZE, "DISPLAY_DRAW_BUF_ROWS is too large");
static_assert(DISPLAY_UI_W % 4 == 0 && DISPLAY_UI_H % 4 == 0, "The UI size must be a multiple of 4 for the IT8951 x alignment");

static bool it8951_transcieve(const void *txdata, void *rxdata, size_t len) {
    int32_t bit_size = len*8;
    uint32_t ptr_off = 0;
    bool status = true;
    while(bit_size > 0 && status) {
        const int32_t bit_to_tx = min(SPI_LL_DMA_MAX_BIT_LEN, bit_size);
        status = spi_device_polling_transmit(spi, &(spi_transaction_t) {
            .length = bit_to_tx,
            .tx_buffer = txdata ? (txdata + ptr_off) : NULL,
            .rx_buffer = rxdata ? (rxdata + ptr_off) : NULL,
        }) == ESP_OK;
        bit_size -= bit_to_tx;
        ptr_off += bit_to_tx/8;
    }
    return status;
}

// The CPU draws the next strip while the DMA sends this one
static bool it8951_write_begin(const void *txdata, size_t len) {
    static spi_transaction_t trans;
    if(len > SPI_MAX_TRANSFER_SIZE) return false;

    trans = (spi_transaction_t) { .length = 8*len, .tx_buffer = txdata };
    return spi_device_queue_trans(spi, &trans, portMAX_DELAY) == ESP_OK;
}

static bool it8951_write_end(void) {
    spi_transaction_t *done;
    return spi_device_get_trans_result(spi, &done, portMAX_DELAY) == ESP_OK;
}

static void it8951_set_ncs(bool state) {
    gpio_set_level(ncs, state);
}

// Only used while the IT8951 is busy, so there's nothing else to do than to sleep
static void it8951_delay_ms(uint32_t ms) {
    esp_pm_lock_release(pm_lock);
    vTaskDelay(pdMS_TO_TICKS(ms) + 1);
    esp_pm_lock_acquire(pm_lock);
}

static SemaphoreHandle_t hrdy_semaphore;
static void hrdy_isr(void *arg) {
    BaseType_t xHigherPriorityTaskWoken = pdFALSE;
    // It's triggered by the level, so it would fire over and over. This also keeps
    // it quiet during the transfers, when HRDY toggles all the time
    gpio_intr_disable(hrdy);
    xSemaphoreGiveFromISR((SemaphoreHandle_t)arg, &xHigherPriorityTaskWoken);
    portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}

// Covers the boot of the IT8951 too
#define HRDY_TIMEOUT_MS (3000)

static bool it8951_get_hrdy(void) {
    return gpio_get_level(hrdy) != 0;
}

static bool it8951_wait_hrdy(void) {
    if(gpio_get_level(hrdy) != 0) return true;

    gpio_intr_enable(hrdy);
    if(xSemaphoreTake(hrdy_semaphore, pdMS_TO_TICKS(HRDY_TIMEOUT_MS)) == pdTRUE) return true;

    gpio_intr_disable(hrdy);
    // It may have fired right after the timeout
    xSemaphoreTake(hrdy_semaphore, 0);
    ESP_LOGE(tag, "The IT8951 is not ready, check its supply and wiring");
    return false;
}

static void set_awake(bool awake) {
    if(awake == is_awake) return;
    is_awake = awake;
    // The pull-down makes an unpowered board look busy. HRDY is high while the
    // IT8951 sleeps though, so the pull-down would draw ~70uA all the time
    if(awake) {
        gpio_pulldown_en(hrdy);
        esp_pm_lock_acquire(pm_lock);
        // Nothing else uses the bus, and this makes each short transfer ~7us faster
        spi_device_acquire_bus(spi, portMAX_DELAY);
    } else {
        spi_device_release_bus(spi);
        gpio_pulldown_dis(hrdy);
        esp_pm_lock_release(pm_lock);
    }
}

/// @brief Puts the IT8951 to sleep, once the panel has finished refreshing
static void controller_sleep(void) {
#if DISPLAY_IDLE_IN_STANDBY
    is_ok = is_ok && it8951_standby(&it8951_hdlr);
#else
    is_ok = is_ok && it8951_sleep(&it8951_hdlr);
#endif
    set_awake(false);
}

/// @brief False if the IT8951 has lost its settings and its frame buffer, or if it
/// doesn't respond. Either way it needs display_recover()
static bool controller_check(void) {
    bool is_retained;
    if(!it8951_read_state_retained(&it8951_hdlr, &is_retained)) return false;
    if(!is_retained) ESP_LOGW(tag, "The IT8951 has lost its power");
    return is_retained;
}

void display_wake(void) {
    if(!is_ok || is_awake) return;
    set_awake(true);
    is_ok = it8951_wake(&it8951_hdlr);
    // It takes a few ms to respond, so leave that to display_flush()
    is_check_due = true;
}

void display_refresh_all(void) {
    is_full_refresh_due = true;
}

void display_flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map) {
    static const stIT8951_ImageInfo_t img_info = {
        .rotation = IT8951_ROTATION_MODE_90,
        .bpp = IT8951_COLOR_DEPTH_BPP_4BIT,
        .endianness = IT8951_ENDIANNESS_BIG,
    };
    // Bounding box of what has been written since the last refresh. Only used if
    // is_dirty. The IT8951 refreshes separate areas one after the other, ~0.7s each.
    // The board draws ~1.2W meanwhile, and typically ~0.15W of that depends on the
    // number of pixels, so one large refresh takes less energy than two small ones
    static stRectangle_t dirty;
    static bool is_dirty;
    // True while the previous strip is being sent
    static bool is_writing;

    const int32_t w = lv_area_get_width(area);
    const int32_t h = lv_area_get_height(area);
    // display_rounder() guarantees that w and h are multiples of 4.
    // The pixels are loaded with the coordinates of the UI...
    const stRectangle_t ui_rect = {
        .x      = area->x1,
        .y      = area->y1,
        .width  = w,
        .height = h
    };
    // ...but the panel is refreshed with its own (UI x -> panel -y, UI y -> panel x)
    const stRectangle_t panel_rect = {
        .x      = area->y1,
        .y      = DISPLAY_UI_W - 1 - area->x2,
        .width  = h,
        .height = w
    };

    // The previous strip is being sent while LVGL renders this one and it's packed
    gray4_pack(px_map, w, h, lv_draw_buf_width_to_stride(w, LV_COLOR_FORMAT_L8));
    if(is_writing) {
        is_ok = it8951_write_packed_pixels_end(&it8951_hdlr);
        is_writing = false;
    }
    display_wake();
    if(is_check_due) {
        is_ok = is_ok && controller_check();
        is_check_due = false;
    }
    if(is_clearing) {
        // Some of the pixels would be corrupted if they were sent meanwhile
        is_ok = is_ok && it8951_wait_display_idle(&it8951_hdlr);
        is_clearing = false;
    }
    if(is_ok) {
        // The IT8951 rotates the image while it's being loaded. Each strip has to be a
        // separate image: it hung when the whole screen was sent as a single one
        is_ok = it8951_write_packed_pixels_begin(&it8951_hdlr, &img_info, &ui_rect, px_map, (uint32_t)w*h);
        is_writing = is_ok;
        dirty = is_dirty ? rectangle_union(&dirty, &panel_rect) : panel_rect;
        is_dirty = true;
    }

    // Refresh the panel once, after the last strip of this render cycle
    if(lv_display_flush_is_last(disp)) {
        if(is_writing) {
            is_ok = it8951_write_packed_pixels_end(&it8951_hdlr);
            is_writing = false;
        }
        if(is_full_refresh_due) dirty = it8951_hdlr.panel_area;
        is_ok = is_ok && it8951_display_area(&it8951_hdlr, &dirty, IT8951_DISPLAY_MODE_GC16);
        if(is_ok) ESP_LOGI(tag, "Refreshing %ux%u pixels", dirty.width, dirty.height);
        is_refreshing = is_ok;
        is_full_refresh_due = is_dirty = false;
        // The panel is still refreshing, see display_finish()
    }

    lv_display_flush_ready(disp);
}

void display_rounder(lv_event_t *e) {
    // The IT8951 expects the x coordinates of a rectangle to be padded to the
    // nearest (16/bpp) pixel (4 pixels in our case). This applies to the UI's x
    // axis when the pixels are loaded, and to the panel's x axis, which is the
    // UI's y axis, when they are displayed. So expand the invalidated area to 4
    // pixel boundaries on both axes.
    lv_area_t *area = lv_event_get_param(e);
    area->x1 &= ~0b11;
    area->y1 &= ~0b11;
    // x2 and y2 are inclusive pixel bounds!
    area->x2 = ROUND_UP(area->x2 + 1, 4) - 1;
    area->y2 = ROUND_UP(area->y2 + 1, 4) - 1;
}

bool display_finish(void) {
    if(!is_awake) return is_ok;

    // The refresh takes ~1s, so sleep until HRDY goes high. The pins keep their
    // function meanwhile, see gpio_sleep_sel_dis()
    gpio_wakeup_enable(hrdy, GPIO_INTR_HIGH_LEVEL);
    esp_sleep_enable_gpio_wakeup();
    esp_pm_lock_release(pm_lock);
    is_ok = is_ok && it8951_wait_hrdy();
    esp_pm_lock_acquire(pm_lock);
    gpio_wakeup_disable(hrdy);

    // A refresh draws the most power, so a weak supply would fail during that
    if(is_refreshing) is_ok = is_ok && controller_check();
    is_refreshing = false;

    controller_sleep();
    return is_ok;
}

static bool controller_init(bool force_clear) {
    set_awake(true);
    is_ok = it8951_init(&it8951_hdlr);
    if(is_ok && (it8951_hdlr.panel_area.width != DISPLAY_HOR_RES || it8951_hdlr.panel_area.height != DISPLAY_VER_RES)) {
        ESP_LOGE(tag, "Unexpected panel size");
        is_ok = false;
    }
    if(force_clear) it8951_hdlr.state_retained = false;
    if(is_ok && !it8951_hdlr.state_retained) {
        // It's unknown what the panel shows, so clear it to white. This
        // takes ~2s, but there's the UI to build in the meantime
        is_ok = it8951_fill_rect(&it8951_hdlr, &it8951_hdlr.panel_area, IT8951_DISPLAY_MODE_INIT, 0xF);
        is_clearing = is_ok;
    }
    // Something is about to be drawn, and going to sleep and back takes ~170ms. So
    // leave that to display_finish()
    if(!is_ok) set_awake(false);
    return is_ok;
}

bool display_init(void) {
#if DISPLAY_PWR_EN_GPIO >= 0
    gpio_config(&(gpio_config_t){
        .pin_bit_mask = (1ULL << DISPLAY_PWR_EN_GPIO),
        .mode = GPIO_MODE_OUTPUT,
    });
    gpio_set_level(DISPLAY_PWR_EN_GPIO, true);
    gpio_hold_dis(DISPLAY_PWR_EN_GPIO);
    // Keep the pin's state during light sleep
    gpio_sleep_sel_dis(DISPLAY_PWR_EN_GPIO);
#endif

    ESP_ERROR_CHECK(esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "display", &pm_lock));

    gpio_config(&(gpio_config_t){
        .pin_bit_mask = (1ULL << ncs),
        .mode = GPIO_MODE_OUTPUT,
    });
    gpio_set_level(ncs, true);
    // The level was held during deep sleep, see display_prepare_deep_sleep()
    gpio_hold_dis(ncs);
    gpio_sleep_sel_dis(ncs);

    gpio_config(&(gpio_config_t){
        .pin_bit_mask = (1ULL << hrdy),
        .mode = GPIO_MODE_INPUT,
        // Has a pull-down while it's in use, see set_awake()
    });
    static StaticSemaphore_t hrdy_semaphore_ctrl;
    hrdy_semaphore = xSemaphoreCreateBinaryStatic(&hrdy_semaphore_ctrl);
    gpio_isr_handler_add(hrdy, hrdy_isr, (void*)hrdy_semaphore);
    // That has enabled it, but it's only used while waiting, see it8951_wait_hrdy(). The type
    // comes last, as the level would trigger it forever while there's no handler
    gpio_intr_disable(hrdy);
    gpio_set_intr_type(hrdy, GPIO_INTR_HIGH_LEVEL);

    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &(spi_bus_config_t){
        .miso_io_num = spi_miso,
        .mosi_io_num = spi_mosi,
        .sclk_io_num = spi_clk,
        .quadwp_io_num = -1, // Unused
        .quadhd_io_num = -1, // Unused
        .max_transfer_sz = SPI_MAX_TRANSFER_SIZE,
    }, SPI_DMA_CH_AUTO));
    gpio_sleep_sel_dis(spi_clk);
    gpio_sleep_sel_dis(spi_mosi);
    gpio_sleep_sel_dis(hrdy);

    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &(spi_device_interface_config_t){
        // TODO: The max of the IT8951 is 24MHz, but the divider can only do 80/3=26.7MHz
        // (used for this setting) or 80/4=20MHz
        .clock_speed_hz = 24000000,
        .mode = 0,
        .spics_io_num = -1, // Controlled externally
        .queue_size = 1,
        .pre_cb = NULL,
        .post_cb = NULL,
        .flags = 0,
    }, &spi));
    // They were held during deep sleep too. The bus drives them now
    gpio_hold_dis(spi_clk);
    gpio_hold_dis(spi_mosi);
    return controller_init(false);
}

bool display_recover(void) {
    ESP_LOGW(tag, "Re-initialising the IT8951");
    return controller_init(true);
}

bool display_is_refreshing(void) {
    return is_refreshing;
}

bool display_is_ok(void) {
    return is_ok;
}

bool display_is_image_retained(void) {
    return is_ok && it8951_hdlr.state_retained;
}

void display_prepare_deep_sleep(void) {
    if(spi == NULL) {
        // It's still held, unless there was a reset. Then it would be floating
        gpio_set_level(ncs, true);
        gpio_config(&(gpio_config_t){
            .pin_bit_mask = (1ULL << ncs),
            .mode = GPIO_MODE_OUTPUT,
        });
    }
#if DISPLAY_CUT_POWER_IN_DEEP_SLEEP
    // The IT8951 is still turning the panel off for ~150ms after the SLEEP command
    if(spi != NULL) it8951_wait_hrdy();
    // Do not back-power the unpowered board through nCS
    gpio_set_level(ncs, false);
    gpio_set_level(DISPLAY_PWR_EN_GPIO, false);
#endif
#if DISPLAY_PWR_EN_GPIO >= 0
    gpio_hold_en(DISPLAY_PWR_EN_GPIO);
#endif
    // A floating nCS could let noise through as commands
    gpio_hold_en(ncs);
    // The inputs of the IT8951 would draw current if they were floating around the middle.
    // If the display wasn't used since the last deep sleep, they are still held
    gpio_set_level(spi_clk, false);
    gpio_set_level(spi_mosi, false);
    gpio_config(&(gpio_config_t){
        .pin_bit_mask = (1ULL << spi_clk) | (1ULL << spi_mosi),
        .mode = GPIO_MODE_OUTPUT,
    });
    gpio_hold_en(spi_clk);
    gpio_hold_en(spi_mosi);
    gpio_deep_sleep_hold_en();
}

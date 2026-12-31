#include "it8951.h"
#include "dirty_rects.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_pm.h"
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
static void it8951_wait_hrdy(void);

static stIT8951_Handler_t it8951_hdlr = {
    .spi_transcieve  = it8951_transcieve,
    .spi_write_begin = it8951_write_begin,
    .spi_write_end   = it8951_write_end,
    .set_ncs         = it8951_set_ncs,
    .wait_hrdy       = it8951_wait_hrdy,
    .delay_ms        = it8951_delay_ms,
    .vcom_mv         = DISPLAY_VCOM_MV,
};
static spi_device_handle_t spi;
// Light sleep would miss the edges of HRDY, so it's blocked during an update
static esp_pm_lock_handle_t pm_lock;
static bool is_ok = false;
static bool is_awake = false;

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

// Packed 4bpp copy of the rotated partial buffer that is sent to the IT8951
#define GRAY4_BUFF_SIZE (DISPLAY_DRAW_BUF_SIZE/2)
EXT_RAM_BSS_ATTR static uint8_t gray4_buff[GRAY4_BUFF_SIZE] __attribute__((aligned(64)));

// Max DMA transfer byte length on the ESP32-S3 is (1<<18)/8=32768, so gray4_buff
// is sent in several transactions. The queue can hold all of them, so the CPU is
// free until the end.
#define SPI_MAX_TRANSFER_SIZE (SPI_LL_DMA_MAX_BIT_LEN/8)
#define SPI_QUEUE_SIZE DIV_ROUND_UP(GRAY4_BUFF_SIZE, SPI_MAX_TRANSFER_SIZE)
static_assert(SPI_MAX_TRANSFER_SIZE*8 == SPI_LL_DMA_MAX_BIT_LEN, "SPI_LL_DMA_MAX_BIT_LEN must be a whole number of bytes");
static_assert(DISPLAY_UI_H % 4 == 0, "UI height must be a multiple of 4 for the IT8951 x alignment");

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

// Transactions in the SPI queue. Only accessed from the UI task
static uint32_t spi_pending;

static bool it8951_write_end(void) {
    bool status = true;
    // Collect all of them, even after an error
    for(; spi_pending > 0; spi_pending--) {
        spi_transaction_t *done;
        status = spi_device_get_trans_result(spi, &done, portMAX_DELAY) == ESP_OK && status;
    }
    gpio_intr_enable(hrdy);
    return status;
}

static bool it8951_write_begin(const void *txdata, size_t len) {
    static spi_transaction_t trans[SPI_QUEUE_SIZE];
    if(len > SPI_QUEUE_SIZE*SPI_MAX_TRANSFER_SIZE) return false;

    // HRDY keeps toggling while the IT8951 takes the pixels. Its interrupts would
    // use up all the CPU time that the queue frees up
    gpio_intr_disable(hrdy);

    for(size_t off = 0; off < len; off += SPI_MAX_TRANSFER_SIZE) {
        spi_transaction_t *t = &trans[spi_pending];
        *t = (spi_transaction_t) {
            .length = 8*min((size_t)SPI_MAX_TRANSFER_SIZE, len - off),
            .tx_buffer = (const uint8_t*)txdata + off,
            // Otherwise the driver copies the data to the internal RAM first
            .flags = SPI_TRANS_DMA_USE_PSRAM,
        };
        if(spi_device_queue_trans(spi, t, portMAX_DELAY) != ESP_OK) {
            it8951_write_end();
            return false;
        }
        spi_pending++;
    }
    return true;
}

static void it8951_set_ncs(bool state) {
    gpio_set_level(ncs, state);
}

static void it8951_delay_ms(uint32_t ms) {
    vTaskDelay(pdMS_TO_TICKS(ms) + 1);
}

static SemaphoreHandle_t hrdy_semaphore;
static void IRAM_ATTR hrdy_isr(void *arg) {
    BaseType_t xHigherPriorityTaskWoken = pdFALSE;
    xSemaphoreGiveFromISR((SemaphoreHandle_t)arg, &xHigherPriorityTaskWoken);
    portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}

// Covers the boot of the IT8951 too
#define HRDY_TIMEOUT_MS (3000)

static bool it8951_wait_hrdy(void) {
    // The semaphore may hold a stale token from an earlier edge, so re-check the level
    while(gpio_get_level(hrdy) == 0) {
        if(xSemaphoreTake(hrdy_semaphore, pdMS_TO_TICKS(HRDY_TIMEOUT_MS)) != pdTRUE) {
            // The edge may have come right after the level was read
            if(gpio_get_level(hrdy) != 0) break;
            ESP_LOGE(tag, "The IT8951 is not ready, check its supply and wiring");
            return false;
        }
    }
    return true;
}

static void set_awake(bool awake) {
    if(awake == is_awake) return;
    is_awake = awake;
    if(awake) esp_pm_lock_acquire(pm_lock);
    else      esp_pm_lock_release(pm_lock);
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

// Rotates the L8 partial render (w x h) into a packed 4bpp image of h x w
// pixels (UI x -> panel -y, UI y -> panel x). The source is read in tiles of 
// 16 rows so that the cache lines of the PSRAM source stay hot.
__attribute__((optimize("Ofast")))
static void l8_to_rotated_gray4(const uint8_t *src, int32_t w, int32_t h, uint32_t stride, uint8_t *dst) {
    const int32_t dst_stride = h >> 1;
    for(int32_t yb = 0; yb < h; yb += 16) {
        const int32_t ye = min(yb + 16, h);
        for(int32_t py = 0; py < w; py++) {
            const uint8_t *p = src + yb*stride + (w - 1 - py);
            uint8_t *o = dst + py*dst_stride + (yb >> 1);
            for(int32_t y = yb; y < ye; y += 2, p += 2*stride) {
                *o++ = (p[0] & 0xF0) | (p[stride] >> 4);
            }
        }
    }
}

void display_flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map) {
    static const stIT8951_ImageInfo_t img_info = {
        .rotation = IT8951_ROTATION_MODE_0,
        .bpp = IT8951_COLOR_DEPTH_BPP_4BIT,
        .endianness = IT8951_ENDIANNESS_BIG,
    };
    // Areas written since the last refresh
    static dirty_rects_t dirty;
    // True while gray4_buff is being sent
    static bool is_writing;

    const int32_t w = lv_area_get_width(area);
    const int32_t h = lv_area_get_height(area);
    // display_rounder() guarantees that h is a multiple of 4
    const stRectangle_t rect = {
        .x      = area->y1,
        .y      = DISPLAY_UI_W - 1 - area->x2,
        .width  = h,
        .height = w
    };

    // The previous chunk was sent while LVGL was rendering this one
    if(is_writing) {
        is_ok = it8951_write_packed_pixels_end(&it8951_hdlr);
        is_writing = false;
    }
    if(is_ok && !is_awake) {
        set_awake(true);
        is_ok = it8951_wake(&it8951_hdlr);
    }
    if(is_ok) {
        l8_to_rotated_gray4(px_map, w, h, lv_draw_buf_width_to_stride(w, LV_COLOR_FORMAT_L8), gray4_buff);
        is_ok = it8951_write_packed_pixels_begin(&it8951_hdlr, &img_info, &rect, gray4_buff, (uint32_t)w*h);
        is_writing = is_ok;
        dirty_rects_add(&dirty, rect);
    }

    // Refresh the panel once, after the last chunk of this render cycle
    if(lv_display_flush_is_last(disp)) {
        if(is_writing) {
            is_ok = it8951_write_packed_pixels_end(&it8951_hdlr);
            is_writing = false;
        }
        is_ok = is_ok && it8951_display_areas(&it8951_hdlr, dirty.rects, dirty.count, IT8951_DISPLAY_MODE_GC16);
        if(is_ok) ESP_LOGI(tag, "Refreshed %lu area(s)", dirty.count);
        dirty.count = 0;
        controller_sleep();
    }

    lv_display_flush_ready(disp);
}

__attribute__((optimize("Ofast"))) 
void IRAM_ATTR display_rounder(lv_event_t *e) {
    // The IT8951 expects the x coordinates of the rectangle to be padded to the 
    // nearest (16/bpp) pixel (padding to 4 pixels in our case). The UI is 
    // rotated by 90 degrees before it is sent, so the panel's x axis is the 
    // UI's y axis. Expanding the invalidated area so that y1 and y2+1 always 
    // land on a 4 pixel boundary meets this with no post-processing. The panel
    // x offset is either y1 or DISPLAY_UI_H-1-y2, both multiples of 4.
    lv_area_t * area = lv_event_get_param(e);
    area->y1 =   area->y1    & ~0b11;
    // y2 is an inclusive pixel bound!
    area->y2 = ROUND_UP(area->y2 + 1, 4) - 1;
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
        // It's unknown what the panel shows, so clear it to white
        is_ok = it8951_fill_rect(&it8951_hdlr, &it8951_hdlr.panel_area, IT8951_DISPLAY_MODE_INIT, 0xF);
    }
    controller_sleep();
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
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_POSEDGE,
    });
    static StaticSemaphore_t hrdy_semaphore_ctrl;
    hrdy_semaphore = xSemaphoreCreateBinaryStatic(&hrdy_semaphore_ctrl);
    gpio_install_isr_service(0);
    gpio_isr_handler_add(hrdy, hrdy_isr, (void*)hrdy_semaphore);

    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &(spi_bus_config_t){
        .miso_io_num = spi_miso,
        .mosi_io_num = spi_mosi,
        .sclk_io_num = spi_clk,
        .quadwp_io_num = -1, // Unused
        .quadhd_io_num = -1, // Unused
        .max_transfer_sz = SPI_MAX_TRANSFER_SIZE,
    }, SPI_DMA_CH_AUTO));

    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &(spi_device_interface_config_t){
        // TODO: The max of the IT8951 is 24MHz, but the divider can only do 80/3=26.7MHz
        // (used for this setting) or 80/4=20MHz
        .clock_speed_hz = 24000000,
        .mode = 0,
        .spics_io_num = -1, // Controlled externally
        .queue_size = SPI_QUEUE_SIZE,
        .pre_cb = NULL,
        .post_cb = NULL,
        .flags = 0,
    }, &spi));
    return controller_init(false);
}

bool display_recover(void) {
    ESP_LOGW(tag, "Re-initialising the IT8951");
    return controller_init(true);
}

bool display_is_ok(void) {
    return is_ok;
}

bool display_is_image_retained(void) {
    return is_ok && it8951_hdlr.state_retained;
}

void display_prepare_deep_sleep(void) {
#if DISPLAY_CUT_POWER_IN_DEEP_SLEEP
    // Do not back-power the unpowered board through nCS
    gpio_set_level(ncs, false);
    gpio_set_level(DISPLAY_PWR_EN_GPIO, false);
#endif
#if DISPLAY_PWR_EN_GPIO >= 0
    gpio_hold_en(DISPLAY_PWR_EN_GPIO);
#endif
    // A floating nCS could let noise through as commands
    gpio_hold_en(ncs);
    gpio_deep_sleep_hold_en();
}

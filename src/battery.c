#include "battery.h"
#include "battery_level.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_attr.h"
#include "esp_log.h"

// The UM ProS3 senses the LiPo voltage on IO10 through a 442k/160k divider, so
// 4.2V reads as 1.12V
#define BATTERY_SENSE_GPIO (10)
#define BATTERY_R_TOP      (442)
#define BATTERY_R_BOTTOM   (160)
// In 1/1000, as the resistors and the ADC are a few percent off. It differs per board:
// 1000 * the voltage by a multimeter / the voltage measured here (4.18V/4.07V)
#define BATTERY_CALIBRATION (1027)
// ~5% is left at this voltage. The protection of the battery only trips at ~2.5-3V
#define BATTERY_EMPTY_MV    (3500)
#define BATTERY_CHARGED_MV  (3700)
// Powered by USB, without a battery
#define BATTERY_MISSING_MV  (2500)
// Measures up to 1.25V
#define BATTERY_ATTEN      (ADC_ATTEN_DB_2_5)
// The noise of a single reading is ~85mV (standard deviation). The average of 16 still
// varied by ~100mV, i.e. up to 20%. 128 take 6ms, and vary by ~20mV
#define BATTERY_SAMPLES    (128)

static adc_oneshot_unit_handle_t adc;
static adc_cali_handle_t cali;
static adc_channel_t channel;
static uint8_t average_len;

// Survives the deep sleep, but not a reset
static RTC_DATA_ATTR battery_level_t level;

bool battery_init(uint8_t len) {
    average_len = len;
    adc_unit_t unit;
    if(adc_oneshot_io_to_channel(BATTERY_SENSE_GPIO, &unit, &channel) != ESP_OK ||
       adc_oneshot_new_unit(&(adc_oneshot_unit_init_cfg_t){ .unit_id = unit }, &adc) != ESP_OK ||
       adc_oneshot_config_channel(adc, channel, &(adc_oneshot_chan_cfg_t){
           .atten = BATTERY_ATTEN, .bitwidth = ADC_BITWIDTH_DEFAULT }) != ESP_OK ||
       adc_cali_create_scheme_curve_fitting(&(adc_cali_curve_fitting_config_t){
           .unit_id = unit, .chan = channel, .atten = BATTERY_ATTEN,
           .bitwidth = ADC_BITWIDTH_DEFAULT }, &cali) != ESP_OK) {
        ESP_LOGE("BATT", "Failed to initialise the battery ADC");
        adc = NULL;
    }
    return adc != NULL;
}

bool battery_is_empty(bool was_empty) {
    const uint32_t mv = level.average/256;
    return mv > BATTERY_MISSING_MV && mv < (was_empty ? BATTERY_CHARGED_MV : BATTERY_EMPTY_MV);
}

void battery_restart(void) {
    level = (battery_level_t){0};
}

uint8_t battery_measure(void) {
    if(adc == NULL) return 100;

    // The average starts with this reading, so make it a better one
    const int samples = level.readings == 0 ? 8*BATTERY_SAMPLES : BATTERY_SAMPLES;
    uint32_t sum_mv = 0;
    uint32_t n = 0;
    for(int i = 0; i < samples; i++) {
        int raw, mv;
        if(adc_oneshot_read(adc, channel, &raw) == ESP_OK && adc_cali_raw_to_voltage(cali, raw, &mv) == ESP_OK) {
            sum_mv += mv;
            n++;
        }
    }
    if(n == 0) return level.readings == 0 ? 100 : level.percent;

    const uint32_t pin_mv_1000 = (uint64_t)sum_mv * BATTERY_CALIBRATION / n;
    const uint32_t vbat = (uint64_t)pin_mv_1000 * (BATTERY_R_TOP + BATTERY_R_BOTTOM) / (BATTERY_R_BOTTOM * 1000);
    ESP_LOGD("BATT", "%lu mV", (unsigned long)vbat);
    return battery_level_update(&level, vbat, average_len);
}

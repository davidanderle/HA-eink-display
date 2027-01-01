#include "app_error.h"
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#else
#define RTC_DATA_ATTR
#endif

// How many times each has failed in a row
static RTC_DATA_ATTR volatile uint8_t failures[ERROR_COUNT];

void app_error_report(app_error_t error, bool failed) {
    if(!failed) failures[error] = 0;
    else if(failures[error] < UINT8_MAX) failures[error]++;
}

app_error_t app_error_get(void) {
    for(app_error_t e = ERROR_NONE + 1; e < ERROR_COUNT; e++) {
        if(failures[e]) return e;
    }
    return ERROR_NONE;
}

app_error_t app_error_get_visible(void) {
    for(app_error_t e = ERROR_DISPLAY + 1; e < ERROR_COUNT; e++) {
        if(failures[e] > (e == ERROR_TRANSFER)) return e;
    }
    return ERROR_NONE;
}

const char *app_error_name(app_error_t error) {
    static const char *const name[ERROR_COUNT] = {
        [ERROR_NONE]     = "none",
        [ERROR_DISPLAY]  = "display",
        [ERROR_TRANSFER] = "transfer",
        [ERROR_MESSAGE]  = "message",
        [ERROR_STORAGE]  = "storage",
        [ERROR_BATTERY]  = "battery",
        [ERROR_RESTART]  = "restart",
        [ERROR_NO_DATA]  = "no data",
        [ERROR_NOT_PAIRED] = "not paired",
        [ERROR_EMPTY]    = "battery empty",
    };
    return name[error];
}

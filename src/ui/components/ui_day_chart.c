#include <math.h>
#include <string.h>
#include "../ui.h"

// Hourly temperature (line) and precipitation (bars) of a day

// Full height of the bars. Heavier rain scales the chart
#define RAIN_FULL_MM   (4.0f)
// Don't blow up the noise on a day with a steady temperature
#define TEMP_MIN_SPAN  (5.0f)
#define LINE_W         (5)
#define TEMP_PAD       (8)

static lv_obj_t * chart;
static float temps[UI_HOURS];
static float rains[UI_HOURS];

static void rect(lv_layer_t * layer, int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint8_t grey) {
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = lv_color_make(grey, grey, grey);
    const lv_area_t a = { x1, y1, x2, y2 };
    lv_draw_rect(layer, &dsc, &a);
}

static void draw_cb(lv_event_t * e) {
    lv_layer_t * layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target_obj(e), &a);
    const int32_t pitch = lv_area_get_width(&a) / UI_HOURS;
    const float h = lv_area_get_height(&a);

    float rain_full = RAIN_FULL_MM, lo = INFINITY, hi = -INFINITY;
    for(int i = 0; i < UI_HOURS; i++) {
        // fminf() and fmaxf() ignore the missing (NAN) values
        rain_full = fmaxf(rain_full, rains[i]);
        lo = fminf(lo, temps[i]);
        hi = fmaxf(hi, temps[i]);
    }

    // The FPU can't divide, so only do it once
    const float rain_scale = h / rain_full;
    for(int i = 0; i < UI_HOURS; i++) {
        if(!(rains[i] > 0)) continue;
        const int32_t bar_h = LV_MAX(4, (int32_t)(rains[i] * rain_scale));
        rect(layer, a.x1 + i*pitch + 1, a.y2 - bar_h + 1, a.x1 + (i + 1)*pitch - 2, a.y2, 0x99);
    }
    rect(layer, a.x1, a.y2 - 2, a.x2, a.y2, 0x80);

    if(hi - lo < TEMP_MIN_SPAN) {
        const float mid = (hi + lo) / 2;
        lo = mid - TEMP_MIN_SPAN / 2;
        hi = mid + TEMP_MIN_SPAN / 2;
    }
    const float temp_scale = (h - 2*TEMP_PAD) / (hi - lo);
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color = lv_color_black();
    line.width = LINE_W;
    line.round_start = line.round_end = 1;
    int prev = -1;
    for(int i = 0; i < UI_HOURS; i++) {
        if(isnan(temps[i])) continue;
        // Forecasts may have a value every few hours only, so bridge the gaps
        line.p2.x = a.x1 + i*pitch + pitch/2;
        line.p2.y = a.y1 + TEMP_PAD + (int32_t)((hi - temps[i]) * temp_scale);
        if(prev >= 0) lv_draw_line(layer, &line);
        line.p1 = line.p2;
        prev = i;
    }
}

lv_obj_t * ui_day_chart_create(lv_obj_t * parent, int32_t w, int32_t h) {
    for(int i = 0; i < UI_HOURS; i++) temps[i] = rains[i] = NAN;
    chart = lv_obj_create(parent);
    lv_obj_remove_style_all(chart);
    lv_obj_set_scrollable(chart, false);
    lv_obj_set_clickable(chart, false);
    lv_obj_set_size(chart, w, h);
    lv_obj_add_event_cb(chart, draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    return chart;
}

static bool update(float * dst, const float * src) {
    bool changed = false;
    for(int i = 0; i < UI_HOURS; i++) {
        if(dst[i] == src[i] || (isnan(dst[i]) && isnan(src[i]))) continue;
        dst[i] = src[i];
        changed = true;
    }
    return changed;
}

void ui_day_chart_set(const float * temp, const float * rain) {
    const bool temp_changed = update(temps, temp);
    const bool rain_changed = update(rains, rain);
    if(temp_changed || rain_changed) lv_obj_invalidate(chart);
}

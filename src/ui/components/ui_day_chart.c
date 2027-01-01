#include <math.h>
#include <string.h>
#include "../ui.h"

// Hourly temperature (line, left axis) and precipitation (bars, right axis) of a day

// Both axes have this many steps, so they share the grid lines
#define STEPS          (4)
#define LINE_W         (5)
// Space for the numbers of the axes
#define AXIS_LEFT_W    (50)
#define AXIS_RIGHT_W   (42)
#define AXIS_GAP       (6)
// Between the lower end of the axes and the hours
#define HOURS_GAP      (9)
#define FONT           UI_FONT_MEDIUM
#define GREY_GRID      (0xBB)
#define GREY_BAR       (0x99)
// The numbers of the bars. Darker than them, so that they are easy to read
#define GREY_RAIN_TEXT (0x55)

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

static void text(lv_layer_t * layer, int32_t x1, int32_t x2, int32_t y, lv_text_align_t align, uint8_t grey, const char * str) {
    lv_draw_label_dsc_t dsc;
    lv_draw_label_dsc_init(&dsc);
    dsc.font = FONT;
    dsc.color = lv_color_make(grey, grey, grey);
    dsc.align = align;
    // Never wrap
    dsc.flag = LV_TEXT_FLAG_EXPAND;
    dsc.text = str;
    // It's drawn later, so LVGL needs its own copy
    dsc.text_local = 1;
    const lv_area_t a = { x1, y, x2, y + lv_font_get_line_height(FONT) - 1 };
    lv_draw_label(layer, &dsc, &a);
}

/// @brief Smallest of 1, 2, 5, 10, 20... which makes the axis long enough
/// @param lo Lowest value. Returns the start of the axis
static int32_t axis_step(float * lo, float hi) {
    static const uint8_t steps[] = { 1, 2, 5, 10, 20, 50 };
    for(size_t i = 0; i < sizeof(steps); i++) {
        const float start = floorf(*lo / steps[i]) * steps[i];
        if(start + STEPS*steps[i] < hi && i + 1 < sizeof(steps)) continue;
        *lo = start;
        return steps[i];
    }
    return 1;
}

static void draw_cb(lv_event_t * e) {
    lv_layer_t * layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target_obj(e), &a);
    const int32_t text_h = lv_font_get_line_height(FONT);
    // The units are at the top, the hours at the bottom
    const int32_t x1 = a.x1 + AXIS_LEFT_W, top = a.y1 + text_h + text_h/2 + 2, bottom = a.y2 - text_h - HOURS_GAP;
    const int32_t pitch = (lv_area_get_width(&a) - AXIS_LEFT_W - AXIS_RIGHT_W) / UI_HOURS;
    const int32_t x2 = x1 + UI_HOURS*pitch;
    const float h = bottom - top;

    float rain_max = 0, lo = INFINITY, hi = -INFINITY;
    for(int i = 0; i < UI_HOURS; i++) {
        // fminf() and fmaxf() ignore the missing (NAN) values
        rain_max = fmaxf(rain_max, rains[i]);
        lo = fminf(lo, temps[i]);
        hi = fmaxf(hi, temps[i]);
    }
    const bool has_temp = lo <= hi;
    float rain_lo = 0;
    const int32_t rain_step = axis_step(&rain_lo, rain_max);
    int32_t temp_step = 1;
    if(has_temp) {
        temp_step = axis_step(&lo, hi);
        // Move a steady temperature to the middle
        const int32_t unused = STEPS - (int32_t)ceilf((hi - lo) / temp_step);
        if(unused > 1) lo -= unused/2 * temp_step;
    }

    char str[12];
    for(int i = 0; i <= STEPS; i++) {
        const int32_t y = bottom - (bottom - top)*i/STEPS;
        if(i > 0) rect(layer, x1, y, x2, y + 1, GREY_GRID);
        if(has_temp) {
            lv_snprintf(str, sizeof(str), "%d", (int)lo + i*(int)temp_step);
            text(layer, a.x1, x1 - AXIS_GAP, y - text_h/2, LV_TEXT_ALIGN_RIGHT, 0x00, str);
        }
        lv_snprintf(str, sizeof(str), "%d", i*(int)rain_step);
        text(layer, x2 + AXIS_GAP, a.x2, y - text_h/2, LV_TEXT_ALIGN_LEFT, GREY_RAIN_TEXT, str);
    }
    text(layer, a.x1, x1 + 40, a.y1, LV_TEXT_ALIGN_LEFT, 0x00, "\xC2\xB0""C");
    text(layer, x2 - 40, a.x2, a.y1, LV_TEXT_ALIGN_RIGHT, GREY_RAIN_TEXT, "mm");
    for(int hour = 0; hour <= UI_HOURS; hour += 6) {
        const int32_t x = x1 + hour*pitch;
        if(hour % UI_HOURS != 0) rect(layer, x - 1, top, x, bottom, GREY_GRID);
        lv_snprintf(str, sizeof(str), "%d", hour);
        text(layer, x - 30, x + 30, bottom + HOURS_GAP, LV_TEXT_ALIGN_CENTER, 0x00, str);
    }

    // The FPU can't divide, so only do it once
    const float rain_scale = h / (STEPS*rain_step);
    for(int i = 0; i < UI_HOURS; i++) {
        if(!(rains[i] > 0)) continue;
        const int32_t bar_h = LV_MAX(4, (int32_t)(rains[i] * rain_scale));
        rect(layer, x1 + i*pitch + 1, bottom - bar_h + 1, x1 + (i + 1)*pitch - 2, bottom, GREY_BAR);
    }
    rect(layer, x1, bottom - 2, x2, bottom, 0x80);

    const float temp_scale = h / (STEPS*temp_step);
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color = lv_color_black();
    line.width = LINE_W;
    line.round_start = line.round_end = 1;
    int prev = -1;
    for(int i = 0; i < UI_HOURS; i++) {
        if(isnan(temps[i])) continue;
        // Forecasts may have a value every few hours only, so bridge the gaps
        line.p2.x = x1 + i*pitch + pitch/2;
        line.p2.y = bottom - (int32_t)((temps[i] - lo) * temp_scale);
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

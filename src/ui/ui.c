#include <math.h>
#include <stdio.h>
#include <string.h>
#include "ui.h"

void ui_init(void) {
    ui_screen_main_init();
    lv_screen_load(ui_screen_main);
}

static const cJSON * get(const cJSON * obj, const char * key) {
    return cJSON_GetObjectItemCaseSensitive(obj, key);
}

static const char * get_str(const cJSON * obj, const char * key) {
    return cJSON_GetStringValue(get(obj, key));
}

static ui_icon_t condition_to_icon(const char * c) {
    static const struct { const char * name; ui_icon_t icon; } map[] = {
        {"sun", UI_ICON_SUN}, {"sun_cloud", UI_ICON_PARTLY_CLOUDY},
        {"cloud", UI_ICON_CLOUD}, {"rain", UI_ICON_RAIN},
        // Home Assistant's own names
        {"sunny", UI_ICON_SUN}, {"partlycloudy", UI_ICON_PARTLY_CLOUDY},
        {"cloudy", UI_ICON_CLOUD}, {"fog", UI_ICON_CLOUD},
        {"rainy", UI_ICON_RAIN}, {"pouring", UI_ICON_RAIN}, {"lightning-rainy", UI_ICON_RAIN},
    };
    for(size_t i = 0; c && i < sizeof(map)/sizeof(map[0]); i++) {
        if(strcmp(c, map[i].name) == 0) return map[i].icon;
    }
    return UI_ICON_NONE;
}

static void apply_day(int row, const cJSON * d) {
    char temp[16] = "";
    const cJSON * t = get(d, "temperature");
    if(cJSON_IsNumber(t)) snprintf(temp, sizeof(temp), "%.0f\xC2\xB0""C", t->valuedouble);

    // YYYY-MM-DD -> D
    char date[4] = "";
    const char * iso = get_str(d, "date");
    int day;
    if(iso && sscanf(iso, "%*d-%*d-%2d", &day) == 1) snprintf(date, sizeof(date), "%d", day);

    ui_set_day(row, condition_to_icon(get_str(d, "condition")), temp, get_str(d, "name"), date);

    for(int p = 0; p < UI_PERSONS; p++) {
        const cJSON * events = cJSON_GetArrayItem(get(d, "events"), p);
        const int count = cJSON_GetArraySize(events);
        for(int s = 0; s < UI_CHIPS; s++) {
            const char * title = get_str(cJSON_GetArrayItem(events, s), "title");
            char more[16];
            if(s == UI_CHIPS - 1 && count > UI_CHIPS) {
                snprintf(more, sizeof(more), "+%d", count - s);
                title = more;
            }
            ui_set_event(row, p, s, title);
        }
    }
}

static float get_float(const cJSON * item) {
    return cJSON_IsNumber(item) ? (float)item->valuedouble : NAN;
}

// The range and the total come from the hourly values, unless they're also sent
static void apply_weather(const cJSON * w) {
    const cJSON * hourly_temp = get(w, "hourly_temperature");
    const cJSON * hourly_rain = get(w, "hourly_precipitation");
    float temp[UI_HOURS], rain[UI_HOURS];
    float low = NAN, high = NAN, total = NAN;
    for(int i = 0; i < UI_HOURS; i++) {
        temp[i] = get_float(cJSON_GetArrayItem(hourly_temp, i));
        rain[i] = get_float(cJSON_GetArrayItem(hourly_rain, i));
        // fminf() and fmaxf() ignore NAN
        low = fminf(low, temp[i]);
        high = fmaxf(high, temp[i]);
        if(!isnan(rain[i])) total = (isnan(total) ? 0 : total) + rain[i];
    }
    const float sent_low = get_float(get(w, "low")), sent_high = get_float(get(w, "high"));
    const float sent_total = get_float(get(w, "precipitation"));
    const float chance = get_float(get(w, "precipitation_probability"));
    if(!isnan(sent_low)) low = sent_low;
    if(!isnan(sent_high)) high = sent_high;
    if(!isnan(sent_total)) total = sent_total;

    char range[32] = "--", text[32] = "--";
    if(!isnan(low) && !isnan(high)) {
        snprintf(range, sizeof(range), "%ld / %ld\xC2\xB0""C", lroundf(low), lroundf(high));
    }
    if(!isnan(total) && !isnan(chance)) snprintf(text, sizeof(text), "%.1f mm, %.0f%%", total, chance);
    else if(!isnan(total)) snprintf(text, sizeof(text), "%.1f mm", total);
    else if(!isnan(chance)) snprintf(text, sizeof(text), "%.0f%%", chance);

    ui_set_weather(condition_to_icon(get_str(w, "condition")), range, text);
    ui_day_chart_set(temp, rain);
}

static void apply_consumption(const cJSON * c) {
    char text[48];
    const cJSON * e = get(c, "electricity");
    const cJSON * v;
    if(cJSON_IsNumber(v = get(e, "solar"))) {
        snprintf(text, sizeof(text), "%.1f kWh", v->valuedouble);
        ui_set_energy(UI_ENERGY_SOLAR, text);
    }
    const cJSON * in = get(e, "import"), * out = get(e, "export");
    if(cJSON_IsNumber(in) && cJSON_IsNumber(out)) {
        snprintf(text, sizeof(text), "-%.1f kWh\n%.1f kWh", fabs(out->valuedouble), in->valuedouble);
        ui_set_energy(UI_ENERGY_GRID, text);
    }
    if(cJSON_IsNumber(v = get(c, "heating"))) {
        snprintf(text, sizeof(text), "%.0f kWh", v->valuedouble);
        ui_set_energy(UI_ENERGY_HEAT, text);
    }
    if(cJSON_IsNumber(v = get(c, "water"))) {
        snprintf(text, sizeof(text), "%.0f L", v->valuedouble);
        ui_set_energy(UI_ENERGY_WATER, text);
    }
}

// Appends to a string and truncates it if it doesn't fit
#define APPEND(buf, ...) do { \
    const size_t len_ = strlen(buf); \
    snprintf((buf) + len_, sizeof(buf) - len_, __VA_ARGS__); \
} while(0)

// "Updated 16:22 | Week 35 | Away, Home"
static void apply_message(const cJSON * data) {
    char text[160] = "";
    const cJSON * item;

    const char * updated = get_str(data, "updated");
    if(updated) APPEND(text, "Updated %s", updated);

    const cJSON * week = get(data, "week_number");
    if(cJSON_IsNumber(week)) APPEND(text, "%sWeek %d", text[0] ? " | " : "", week->valueint);

    const char * sep = text[0] ? " | " : "";
    cJSON_ArrayForEach(item, get(data, "locations")) {
        const char * place = get_str(item, "place");
        if(place) {
            APPEND(text, "%s%s", sep, place);
            sep = ", ";
        }
    }

    ui_set_message(text);
}

void ui_apply(const cJSON * data) {
    const cJSON * days = get(cJSON_GetArrayItem(get(data, "calendars"), 0), "days");
    for(int r = 0; r < UI_DAYS; r++) apply_day(r, cJSON_GetArrayItem(days, r));

    apply_consumption(get(data, "consumption"));
    apply_weather(get(data, "weather"));

    const cJSON * tasks = get(data, "tasks");
    for(int i = 0; i < UI_CHORES; i++) ui_set_chore(i, cJSON_GetStringValue(cJSON_GetArrayItem(tasks, i)));

    const cJSON * steps = get(data, "steps");
    for(int i = 0; i < UI_PERSONS; i++) {
        const cJSON * s = cJSON_GetArrayItem(steps, i);
        if(cJSON_IsNumber(s)) ui_set_steps(i, s->valueint);
    }

    const cJSON * commute = get(data, "commute");
    for(int i = 0; i < UI_PERSONS; i++) {
        const cJSON * time = get(cJSON_GetArrayItem(commute, i), "time");
        char text[16] = "--";
        if(cJSON_IsNumber(time)) snprintf(text, sizeof(text), "%d min", time->valueint);
        ui_set_commute(i, text);
    }

    const cJSON * entities = get(data, "entities");
    for(int i = 0; i < UI_ENTITIES; i++) {
        const cJSON * item = cJSON_GetArrayItem(entities, i);
        const char * value = get_str(item, "value");
        ui_set_entity(i, get_str(item, "name"), value ? value : "--");
    }

    apply_message(data);
}

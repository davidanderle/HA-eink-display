#include <math.h>
#include <stdio.h>
#include <stdlib.h>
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

// Numbers are printed as integers, since printf() converts the floats to doubles, which
// the CPU has to emulate
#define TENTHS_FMT   "%s%d.%d"
#define TENTHS(x)    (x) < 0 ? "-" : "", abs(x)/10, abs(x)%10

static int get_rounded(const cJSON * item) {
    return cJSON_GetFixed(item, 0);
}

static int get_tenths(const cJSON * item) {
    return cJSON_GetFixed(item, 1);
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
    if(cJSON_IsNumber(t)) snprintf(temp, sizeof(temp), "%d\xC2\xB0""C", get_rounded(t));

    // YYYY-MM-DD -> D
    char date[4] = "";
    const char * iso = get_str(d, "date");
    const char * day = iso ? strrchr(iso, '-') : NULL;
    if(day) snprintf(date, sizeof(date), "%d", atoi(day + 1));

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

// The range and the total come from the hourly values, unless they're also sent
static void apply_weather(const cJSON * w) {
    const cJSON * hourly_temp = get(w, "hourly_temperature");
    const cJSON * hourly_rain = get(w, "hourly_precipitation");
    float temp[UI_HOURS], rain[UI_HOURS];
    float low = NAN, high = NAN, total = NAN;
    for(int i = 0; i < UI_HOURS; i++) {
        temp[i] = cJSON_GetFloat(cJSON_GetArrayItem(hourly_temp, i));
        rain[i] = cJSON_GetFloat(cJSON_GetArrayItem(hourly_rain, i));
        // fminf() and fmaxf() ignore NAN
        low = fminf(low, temp[i]);
        high = fmaxf(high, temp[i]);
        if(!isnan(rain[i])) total = (isnan(total) ? 0 : total) + rain[i];
    }
    const float sent_low = cJSON_GetFloat(get(w, "low")), sent_high = cJSON_GetFloat(get(w, "high"));
    const float sent_total = cJSON_GetFloat(get(w, "precipitation"));
    if(!isnan(sent_low)) low = sent_low;
    if(!isnan(sent_high)) high = sent_high;
    if(!isnan(sent_total)) total = sent_total;

    char range[32] = "--", text[32] = "--";
    if(!isnan(low) && !isnan(high)) {
        snprintf(range, sizeof(range), "%ld / %ld\xC2\xB0""C", lroundf(low), lroundf(high));
    }
    const cJSON * chance = get(w, "precipitation_probability");
    const int tenths = isnan(total) ? 0 : lroundf(total*10);
    if(!isnan(total) && cJSON_IsNumber(chance)) {
        snprintf(text, sizeof(text), TENTHS_FMT " mm, %d%%", TENTHS(tenths), get_rounded(chance));
    } else if(!isnan(total)) {
        snprintf(text, sizeof(text), TENTHS_FMT " mm", TENTHS(tenths));
    } else if(cJSON_IsNumber(chance)) {
        snprintf(text, sizeof(text), "%d%%", get_rounded(chance));
    }

    ui_set_weather(condition_to_icon(get_str(w, "condition")), range, text);
    ui_day_chart_set(temp, rain);
}

static void apply_consumption(const cJSON * c) {
    char text[48];
    const cJSON * e = get(c, "electricity");
    const cJSON * v;
    if(cJSON_IsNumber(v = get(e, "solar"))) {
        const int solar = get_tenths(v);
        snprintf(text, sizeof(text), TENTHS_FMT " kWh", TENTHS(solar));
        ui_set_energy(UI_ENERGY_SOLAR, text);
    }
    const cJSON * in = get(e, "import"), * out = get(e, "export");
    if(cJSON_IsNumber(in) && cJSON_IsNumber(out)) {
        const int exported = abs(get_tenths(out)), imported = get_tenths(in);
        snprintf(text, sizeof(text), "-" TENTHS_FMT " kWh\n" TENTHS_FMT " kWh", TENTHS(exported), TENTHS(imported));
        ui_set_energy(UI_ENERGY_GRID, text);
    }
    if(cJSON_IsNumber(v = get(c, "heating"))) {
        snprintf(text, sizeof(text), "%d kWh", get_rounded(v));
        ui_set_energy(UI_ENERGY_HEAT, text);
    }
    if(cJSON_IsNumber(v = get(c, "water"))) {
        snprintf(text, sizeof(text), "%d L", get_rounded(v));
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
    if(cJSON_IsNumber(week)) APPEND(text, "%sWeek %d", text[0] ? " | " : "", cJSON_GetInt(week));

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
        if(cJSON_IsNumber(s)) ui_set_steps(i, cJSON_GetInt(s));
    }

    const cJSON * commute = get(data, "commute");
    for(int i = 0; i < UI_PERSONS; i++) {
        const cJSON * time = get(cJSON_GetArrayItem(commute, i), "time");
        char text[16] = "--";
        if(cJSON_IsNumber(time)) snprintf(text, sizeof(text), "%d min", cJSON_GetInt(time));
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

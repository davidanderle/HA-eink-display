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
        {"snowy", UI_ICON_RAIN}, {"snowy-rainy", UI_ICON_RAIN}, {"hail", UI_ICON_RAIN},
        {"lightning", UI_ICON_CLOUD}, {"windy", UI_ICON_CLOUD},
        {"windy-variant", UI_ICON_PARTLY_CLOUDY}, {"clear-night", UI_ICON_SUN},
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
        const char * titles[UI_CHIPS];
        char more[16];
        for(int s = 0; s < UI_CHIPS; s++) {
            titles[s] = get_str(cJSON_GetArrayItem(events, s), "title");
        }
        if(count > UI_CHIPS) {
            snprintf(more, sizeof(more), "+%d", count - (UI_CHIPS - 1));
            titles[UI_CHIPS - 1] = more;
        }
        ui_set_events(row, p, titles);
    }
}

// The total precipitation comes from the hourly values. It's left out if they don't cover
// the day, as it would be too low. One may be missing: there's no such hour when the
// summer time starts
static void apply_weather(const cJSON * w) {
    const cJSON * hourly_temp = get(w, "hourly_temperature");
    const cJSON * hourly_rain = get(w, "hourly_precipitation");
    float temp[UI_HOURS], rain[UI_HOURS];
    float total = 0;
    int missing = 0;
    for(int i = 0; i < UI_HOURS; i++) {
        temp[i] = cJSON_GetFloat(cJSON_GetArrayItem(hourly_temp, i));
        rain[i] = cJSON_GetFloat(cJSON_GetArrayItem(hourly_rain, i));
        if(isnan(rain[i])) missing++;
        else total += rain[i];
    }
    ui_day_chart_set(temp, rain);

    const cJSON * chance = get(w, "precipitation_probability");
    char text[32] = "--";
    size_t len = 0;
    if(missing <= 1) {
        const int tenths = lroundf(total*10);
        // There's no space for a decimal from 100mm
        if(tenths < 1000) len = snprintf(text, sizeof(text), TENTHS_FMT "mm", TENTHS(tenths));
        else len = snprintf(text, sizeof(text), "%dmm", (tenths + 5)/10);
    }
    if(cJSON_IsNumber(chance)) snprintf(text + len, sizeof(text) - len, "%s%d%%", len ? ", " : "", get_rounded(chance));
    ui_set_weather(condition_to_icon(get_str(w, "condition")), text);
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
        snprintf(text, sizeof(text), TENTHS_FMT " kWh\n" TENTHS_FMT " kWh", TENTHS(-exported), TENTHS(imported));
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

static int error_code;
static const char * error_name;

void ui_set_error(int code, const char * name) {
    error_code = code;
    error_name = name;
}

// "Week 35 | 🐸 Home | 🎃 Away" on the left, "Updated 16:22 | Status: OK" on the right
static void apply_bottom_line(const cJSON * data) {
    char text[160] = "";
    const cJSON * week = get(data, "week_number");
    if(cJSON_IsNumber(week)) APPEND(text, "Week %d", cJSON_GetInt(week));

    static const char * const icon[UI_PERSONS] = UI_PERSON_ICONS;
    for(int i = UI_PERSONS - 1; i >= 0; i--) {
        const char * place = get_str(cJSON_GetArrayItem(get(data, "locations"), i), "place");
        if(place) APPEND(text, "%s%s %s", text[0] ? " | " : "", icon[i], place);
    }
    ui_set_message(text);

    text[0] = '\0';
    const char * updated = get_str(data, "updated");
    if(updated) APPEND(text, "Updated %s | ", updated);
    if(error_code) APPEND(text, "Status: %s (%d)", error_name, error_code);
    else           APPEND(text, "Status: OK");
    ui_set_status(text);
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

    apply_bottom_line(data);
}

#ifndef UI_H
#define UI_H

#ifdef __cplusplus
extern "C" {
#endif

#include "cJSON.h"
#include "lvgl.h"
#include "display.h"

#define UI_FONT_LARGE (&ext_montserrat_48)
#define UI_FONT_MEDIUM (&ext_montserrat_28)

#define UI_DAYS      (8)  // Rows of the calendar: yesterday, today, and the next days
#define UI_PERSONS   (2)  // Event lines per day
// Marks the events, steps and commute of each person. Must be in ext_montserrat_48 and ext_emoji_28
#define UI_PERSON_ICONS { "🎃", "🐸" }
#define UI_CHIPS     (3)  // Event chips per person and day
#define UI_CHORES    (6)
#define UI_ENTITY_COLS (3) // Grid of titles and values, like thermostats
#define UI_ENTITY_ROWS (2)
#define UI_ENTITIES  (UI_ENTITY_COLS*UI_ENTITY_ROWS)
#define UI_HOURS     (24)

typedef enum {
    UI_ICON_NONE,
    UI_ICON_SUN,
    UI_ICON_PARTLY_CLOUDY,
    UI_ICON_CLOUD,
    UI_ICON_RAIN,
    UI_ICON_HOUSE,
    UI_ICON_DROP,
    UI_ICON_FLAME,
    UI_ICON_BOLT,
} ui_icon_t;

// Energy flow nodes around the house
typedef enum {
    UI_ENERGY_SOLAR,
    UI_ENERGY_GRID,
    UI_ENERGY_HEAT,
    UI_ENERGY_WATER,
    UI_ENERGY_COUNT,
} ui_energy_t;

void ui_screen_main_init(void);

extern lv_obj_t * ui_screen_main;

// Icons are drawn with LVGL primitives, so they cost no flash and scale freely
lv_obj_t * ui_icon_create(lv_obj_t * parent, ui_icon_t type, int32_t size);
void ui_icon_set(lv_obj_t * icon, ui_icon_t type);

// Hourly temperature and precipitation. There can only be one
lv_obj_t * ui_day_chart_create(lv_obj_t * parent, int32_t w, int32_t h);
/// @brief Sets UI_HOURS temperatures and mm of precipitation, from midnight. NAN if missing
void ui_day_chart_set(const float * temp, const float * rain);

// The setters only redraw if the value has changed
/// @brief Sets the left of the bottom line
void ui_set_message(const char * text);
/// @brief Sets the right of the bottom line, which is about the display itself
void ui_set_status(const char * text);
void ui_set_battery(uint8_t percent);
/// @brief Sets today's weather. See ui_day_chart_set() for the chart
/// @param rain Total and chance of precipitation
void ui_set_weather(ui_icon_t icon, const char * rain);
void ui_set_steps(int person, int32_t steps);
/// @brief Sets how long it takes to get to work
void ui_set_commute(int person, const char * text);
void ui_set_chore(int index, const char * text);
void ui_set_energy(ui_energy_t node, const char * text);
/// @brief Sets a cell of the entity grid, row by row. A NULL name hides it
void ui_set_entity(int index, const char * name, const char * value);
/// @brief Sets a calendar row (0 is yesterday, 1 is today)
void ui_set_day(int row, ui_icon_t icon, const char * temp, const char * weekday, const char * date);
/// @brief Sets the events of a person in a calendar row. The first NULL ends the list
void ui_set_events(int row, int person, const char * const titles[UI_CHIPS]);

/// @brief Sets the error at the bottom of the screen. Shown by the next ui_apply()
/// @param code 0 if there's none
void ui_set_error(int code, const char * name);

/// @brief Shows the setup key as a QR code, instead of the data
void ui_show_setup(const char * key);
/// @brief Shows the data again
void ui_hide_setup(void);

void ui_init(void);
/// @brief Shows the data received from HA. See example_ble_data.json
void ui_apply(const cJSON * data);

#ifdef __cplusplus
} /*extern "C"*/
#endif

#endif

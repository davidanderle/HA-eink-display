#include <string.h>
#include "../ui.h"

// Layout of the 1404x1872 portrait UI (see example_layout.jpg)
#define MARGIN      (32)
#define GAP         (12)
#define CONTENT_W   (DISPLAY_UI_W - 2*MARGIN)
#define CARD_RADIUS (28)

#define ROW1_Y      (16)
#define ROW1_H      (312)
#define DIVIDER1_Y  (348)
#define ROW2_Y      (372)
#define ROW2_H      (186)
#define DIVIDER2_Y  (578)
#define ENTITY_PAD  (18)
#define ENTITY_MIN_GAP (10)
#define ENTITY_DIVIDER_W (4)
#define CAL_Y       (598)
#define CAL_ROW_H   (136)
#define CAL_PITCH   (146)
#define CAL_COL1_W  (130)
#define CAL_COL2_W  (134)
#define CAL_EVENTS_X (CAL_COL1_W + CAL_COL2_W + 16)
#define CHIP_H      (56)
#define PERSON_W    (76)
#define CHIP_GAP    (16)
#define CHIP_PAD    (22)
#define LANE_W      (CONTENT_W - CAL_EVENTS_X - 20 - PERSON_W)
#define BAR_Y       (CAL_Y + UI_DAYS*CAL_PITCH + 20)
#define BAR_H       (56)
#define BATTERY_W   (120)
#define STATUS_W    (620) // The longest status is ~550
// Between the outside of the battery and its fill
#define BATTERY_PAD (13)

// 4bpp panel: keep the greys at least 0x10 apart
#define GREY_LIGHT  (0xEE)
#define GREY_DARK   (0xDD)
#define GREY_CHIP   (0xAA)
#define GREY_LINE   (0x80)

lv_obj_t * ui_screen_main;

static lv_obj_t * message_label;
static lv_obj_t * status_label;
static lv_obj_t * battery_fill;
// The same text in black, and on top of the fill in white
static lv_obj_t * battery_label[2];
static lv_obj_t * weather_icon;
static lv_obj_t * weather_rain;
static const char * const person_icon[UI_PERSONS] = UI_PERSON_ICONS;
static lv_obj_t * steps_label[UI_PERSONS];
static lv_obj_t * commute_label[UI_PERSONS];
static lv_obj_t * chore_label[UI_CHORES];
static lv_obj_t * energy_label[UI_ENERGY_COUNT];

// Generic grid: a title (entity) and its value in each cell
static struct {
    lv_obj_t * name;
    lv_obj_t * value;
    int32_t text_w; // Of the wider one, without truncation
} entity[UI_ENTITIES];
static lv_obj_t * entity_divider[UI_ENTITY_COLS - 1];
static int32_t entity_card_w;

static struct {
    lv_obj_t * icon;
    lv_obj_t * temp;
    lv_obj_t * weekday;
    lv_obj_t * date;
    lv_obj_t * lane[UI_PERSONS];
    // Created once there's an event, as most of them stay empty
    lv_obj_t * chip[UI_PERSONS][UI_CHIPS];
    lv_obj_t * chip_label[UI_PERSONS][UI_CHIPS];
} day[UI_DAYS];

// LVGL redraws a label even if its text stays the same. On an e-ink panel that's a
// needless refresh, so compare with a hash of the last text (LVGL overwrites the 
// end of the original with dots if it's too long).
// Returns true if it has changed.
static bool set_text(lv_obj_t * l, const char * text) {
    if(text == NULL) text = "";
    uintptr_t hash = 2166136261u; // FNV-1a
    for(const char * c = text; *c; c++) hash = (uint32_t)((hash ^ (uint8_t)*c) * 16777619u);
    if((uintptr_t)lv_obj_get_user_data(l) == hash) return false;
    lv_obj_set_user_data(l, (void *)hash);
    lv_label_set_text(l, text);
    return true;
}

static lv_obj_t * box(lv_obj_t * parent, int32_t x, int32_t y, int32_t w, int32_t h, uint8_t grey, int32_t radius) {
    lv_obj_t * o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_clickable(o, false);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_make(grey, grey, grey), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    return o;
}

static lv_obj_t * transparent_box(lv_obj_t * parent, int32_t x, int32_t y, int32_t w, int32_t h) {
    lv_obj_t * o = box(parent, x, y, w, h, 0xFF, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    return o;
}

static lv_obj_t * label(lv_obj_t * parent, const lv_font_t * font, int32_t x, int32_t y, int32_t w, lv_text_align_t align) {
    lv_obj_t * l = lv_label_create(parent);
    lv_label_set_text(l, "");
    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_black(), 0);
    lv_obj_set_style_text_align(l, align, 0);
    return l;
}

// Without a fixed height, a long text wraps instead of ending in dots
static void single_line(lv_obj_t * l, const lv_font_t * font) {
    lv_obj_set_height(l, lv_font_get_line_height(font));
}

static void outline(lv_obj_t * o, int32_t width, int32_t radius) {
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(o, width, 0);
    lv_obj_set_style_border_color(o, lv_color_black(), 0);
    lv_obj_set_style_radius(o, radius, 0);
}

static lv_obj_t * card(int32_t x, int32_t y, int32_t w, int32_t h, uint8_t grey) {
    return box(ui_screen_main, x, y, w, h, grey, CARD_RADIUS);
}

static void titled_card_header(lv_obj_t * card, int32_t w, const char * title, const lv_font_t * font, int32_t y_line) {
    lv_obj_t * t = label(card, font, 0, 6, w, LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(t, title);
    box(card, 24, y_line, w - 48, 6, GREY_LINE, 3);
}

// Today's weather: the total and the chance of precipitation, and an hourly chart
static void build_weather(void) {
    const int32_t w = 388;
    lv_obj_t * c = card(MARGIN, ROW1_Y, w, ROW1_H, GREY_LIGHT);
    lv_obj_set_pos(ui_day_chart_create(c, w - 8, ROW1_H - 52), 4, 48);
    weather_icon = ui_icon_create(c, UI_ICON_NONE, 76);
    lv_obj_set_pos(weather_icon, 54, 6);
    // Above the unit of the right axis
    weather_rain = label(c, &lv_font_montserrat_32, 142, 12, w - 142 - 8, LV_TEXT_ALIGN_LEFT);
    single_line(weather_rain, &lv_font_montserrat_32);
}

static void build_chores(void) {
    lv_obj_t * c = card(MARGIN + 388 + GAP, ROW1_Y, 540, ROW1_H, GREY_DARK);
    titled_card_header(c, 540, "Chores", UI_FONT_LARGE, 74);
    for(int i = 0; i < UI_CHORES; i++) {
        chore_label[i] = label(c, UI_FONT_MEDIUM, 24, 92 + i*35, 492, LV_TEXT_ALIGN_LEFT);
        single_line(chore_label[i], UI_FONT_MEDIUM);
    }
}

static void build_energy(void) {
    const int32_t x = MARGIN + 388 + GAP + 540 + GAP;
    lv_obj_t * c = card(x, ROW1_Y, 388, ROW1_H, GREY_LIGHT);
    const int32_t N = 80;       // node diameter
    const int32_t cx = 194, cy = 156;
    // Node centres: solar (top), grid (left), heat (right), water (bottom)
    static const lv_point_t off[UI_ENERGY_COUNT] = { {0, -108}, {-124, 0}, {124, 0}, {0, 108} };
    static const ui_icon_t icons[UI_ENERGY_COUNT] = { UI_ICON_SUN, UI_ICON_BOLT, UI_ICON_FLAME, UI_ICON_DROP };

    // Connectors first, so that they sit behind the nodes
    box(c, cx - 2, cy - 108, 4, 216, GREY_LINE, 0);
    box(c, cx - 124, cy - 2, 248, 4, GREY_LINE, 0);

    lv_obj_t * center = box(c, cx - N/2, cy - N/2, N, N, 0xFF, LV_RADIUS_CIRCLE);
    outline(center, 5, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_opa(center, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(center, lv_color_white(), 0);
    lv_obj_align(ui_icon_create(center, UI_ICON_HOUSE, 54), LV_ALIGN_CENTER, 0, 0);

    for(int i = 0; i < UI_ENERGY_COUNT; i++) {
        const int32_t nx = cx + off[i].x - N/2, ny = cy + off[i].y - N/2;
        lv_obj_t * n = box(c, nx, ny, N, N, 0xFF, LV_RADIUS_CIRCLE);
        outline(n, 5, LV_RADIUS_CIRCLE);
        lv_obj_set_style_bg_opa(n, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(n, lv_color_white(), 0);
        lv_obj_align(ui_icon_create(n, icons[i], 54), LV_ALIGN_CENTER, 0, 0);

        // Top and bottom values sit next to the node, left and right ones below
        const bool vertical = (i == UI_ENERGY_SOLAR || i == UI_ENERGY_WATER);
        energy_label[i] = vertical ?
            label(c, UI_FONT_MEDIUM, nx + N + 10, ny + N/2 - 16, 142, LV_TEXT_ALIGN_LEFT) :
            label(c, UI_FONT_MEDIUM, i == UI_ENERGY_GRID ? 4 : 238, ny + N + 4, 146, LV_TEXT_ALIGN_CENTER);
    }
}

// Card with a title and a value for each person
static void build_person_card(int32_t x, int32_t w, const char * title, lv_obj_t ** out_labels) {
    lv_obj_t * c = card(x, ROW2_Y, w, ROW2_H, GREY_DARK);
    titled_card_header(c, w, title, UI_FONT_MEDIUM, 44);
    for(int i = 0; i < UI_PERSONS; i++) {
        const int32_t y = 54 + i*64;
        lv_obj_t * icon = label(c, UI_FONT_LARGE, 24, y, PERSON_W, LV_TEXT_ALIGN_LEFT);
        lv_label_set_text_static(icon, person_icon[i]);
        out_labels[i] = label(c, UI_FONT_LARGE, 24 + PERSON_W, y, w - PERSON_W - 32, LV_TEXT_ALIGN_LEFT);
        single_line(out_labels[i], UI_FONT_LARGE);
    }
}

// Makes each column as wide as its text, and spreads the remaining space evenly
// around the dividers. If the text doesn't fit, the widest column is truncated.
static void layout_entities(void) {
    const int32_t avail = entity_card_w - 2*ENTITY_PAD - (UI_ENTITY_COLS - 1)*(ENTITY_DIVIDER_W + 2*ENTITY_MIN_GAP);
    int32_t col_w[UI_ENTITY_COLS] = { 0 }, total = 0;
    for(int i = 0; i < UI_ENTITIES; i++) {
        const int c = i % UI_ENTITY_COLS;
        col_w[c] = LV_MAX(col_w[c], entity[i].text_w);
    }
    for(int c = 0; c < UI_ENTITY_COLS; c++) {
        col_w[c] = LV_MIN(col_w[c], avail);
        total += col_w[c];
    }
    for(; total > avail; total--) {
        int widest = 0;
        for(int c = 1; c < UI_ENTITY_COLS; c++) if(col_w[c] > col_w[widest]) widest = c;
        col_w[widest]--;
    }

    const int32_t gap = ENTITY_MIN_GAP + (avail - total)/(2*(UI_ENTITY_COLS - 1));
    int32_t x = ENTITY_PAD;
    for(int c = 0; c < UI_ENTITY_COLS; c++) {
        for(int i = c; i < UI_ENTITIES; i += UI_ENTITY_COLS) {
            lv_obj_set_x(entity[i].name, x);
            lv_obj_set_width(entity[i].name, col_w[c]);
            lv_obj_set_x(entity[i].value, x);
            lv_obj_set_width(entity[i].value, col_w[c]);
        }
        x += col_w[c] + gap;
        if(c < UI_ENTITY_COLS - 1) lv_obj_set_x(entity_divider[c], x);
        x += ENTITY_DIVIDER_W + gap;
    }
}

static void build_row2(void) {
    const int32_t steps_w = 290, commute_w = 310;
    const int32_t home_w = CONTENT_W - steps_w - commute_w - 2*GAP;

    int32_t x = MARGIN;
    build_person_card(x, steps_w, "Step Count", steps_label);
    x += steps_w + GAP;
    build_person_card(x, commute_w, "Commute", commute_label);
    x += commute_w + GAP;

    lv_obj_t * c = card(x, ROW2_Y, home_w, ROW2_H, GREY_DARK);
    for(int i = 0; i < UI_ENTITIES; i++) {
        const int32_t y = (i / UI_ENTITY_COLS)*(ROW2_H/UI_ENTITY_ROWS);
        entity[i].name = label(c, UI_FONT_MEDIUM, 0, y + 6, 0, LV_TEXT_ALIGN_LEFT);
        single_line(entity[i].name, UI_FONT_MEDIUM);
        entity[i].value = label(c, UI_FONT_LARGE, 0, y + 28, 0, LV_TEXT_ALIGN_LEFT);
        single_line(entity[i].value, UI_FONT_LARGE);
    }
    for(int i = 0; i < UI_ENTITY_COLS - 1; i++) {
        entity_divider[i] = box(c, 0, 18, ENTITY_DIVIDER_W, ROW2_H - 36, GREY_LINE, 2);
    }
    entity_card_w = home_w;
    layout_entities();
}

static lv_obj_t * chip_create(lv_obj_t * parent, lv_obj_t ** out_label) {
    lv_obj_t * chip = box(parent, 0, 0, LV_SIZE_CONTENT, CHIP_H, GREY_CHIP, LV_RADIUS_CIRCLE);
    lv_obj_set_style_pad_hor(chip, CHIP_PAD, 0);
    lv_obj_t * l = lv_label_create(chip);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    single_line(l, UI_FONT_LARGE);
    lv_obj_set_style_text_font(l, UI_FONT_LARGE, 0);
    lv_obj_set_style_text_color(l, lv_color_black(), 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_hidden(chip, true);
    *out_label = l;
    return chip;
}

static void build_calendar(void) {
    memset(day, 0, sizeof(day));
    for(int r = 0; r < UI_DAYS; r++) {
        const int32_t y = CAL_Y + r*CAL_PITCH;
        lv_obj_t * row = box(ui_screen_main, MARGIN, y, CONTENT_W, CAL_ROW_H, (r & 1) ? GREY_DARK : GREY_LIGHT, CARD_RADIUS);

        day[r].icon = ui_icon_create(row, UI_ICON_NONE, 64);
        lv_obj_align(day[r].icon, LV_ALIGN_TOP_LEFT, (CAL_COL1_W - 64)/2, 14);
        day[r].temp = label(row, UI_FONT_MEDIUM, 0, 88, CAL_COL1_W, LV_TEXT_ALIGN_CENTER);
        box(row, CAL_COL1_W, 18, 4, CAL_ROW_H - 36, GREY_LINE, 2);

        day[r].weekday = label(row, UI_FONT_LARGE, CAL_COL1_W + 4, 10, CAL_COL2_W, LV_TEXT_ALIGN_CENTER);
        day[r].date = label(row, UI_FONT_LARGE, CAL_COL1_W + 4, 70, CAL_COL2_W, LV_TEXT_ALIGN_CENTER);
        box(row, CAL_COL1_W + CAL_COL2_W + 4, 18, 4, CAL_ROW_H - 36, GREY_LINE, 2);

        const int32_t ev_w = CONTENT_W - CAL_EVENTS_X - 20;
        box(row, CAL_EVENTS_X, CAL_ROW_H/2 - 2, ev_w, 4, GREY_LINE, 2);
        for(int p = 0; p < UI_PERSONS; p++) {
            const int32_t lane_y = p * CAL_ROW_H/2;
            lv_obj_t * icon = label(row, UI_FONT_LARGE, CAL_EVENTS_X, lane_y, PERSON_W, LV_TEXT_ALIGN_LEFT);
            lv_label_set_text_static(icon, person_icon[p]);
            lv_obj_t * lane = transparent_box(row, CAL_EVENTS_X + PERSON_W, lane_y, LANE_W, CAL_ROW_H/2);
            lv_obj_set_flex_flow(lane, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(lane, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(lane, CHIP_GAP, 0);
            day[r].lane[p] = lane;
        }
        // Each label waits for this with an event handler of the display, and setting any
        // property goes through all of those, which got slow with all the rows
        lv_obj_update_layout(row);
    }
}

static void build_status_bar(void) {
    const int32_t text_h = lv_font_get_line_height(UI_FONT_MEDIUM);
    const int32_t text_y = BAR_Y + (BAR_H - text_h)/2, text_w = CONTENT_W - 12 - BATTERY_W - 24;
    message_label = label(ui_screen_main, UI_FONT_MEDIUM, MARGIN, text_y, text_w - STATUS_W - 20, LV_TEXT_ALIGN_LEFT);
    single_line(message_label, UI_FONT_MEDIUM);
    status_label = label(ui_screen_main, UI_FONT_MEDIUM, MARGIN + text_w - STATUS_W, text_y, STATUS_W, LV_TEXT_ALIGN_RIGHT);
    single_line(status_label, UI_FONT_MEDIUM);

    // Battery: outline, terminal nub and a fill proportional to the charge
    const int32_t border = 5, pad = BATTERY_PAD - border, right = DISPLAY_UI_W - MARGIN;
    const int32_t w = BATTERY_W - 2*BATTERY_PAD, h = BAR_H - 2*BATTERY_PAD;
    lv_obj_t * body = transparent_box(ui_screen_main, right - 12 - BATTERY_W, BAR_Y, BATTERY_W, BAR_H);
    outline(body, border, 10);
    box(ui_screen_main, right - 12, BAR_Y + BAR_H/2 - 13, 12, 26, 0x00, 4);
    // The fill covers the black text, and cuts off the white one where it ends
    battery_label[0] = label(body, UI_FONT_MEDIUM, pad, pad + (h - text_h)/2, w, LV_TEXT_ALIGN_CENTER);
    battery_fill = box(body, pad, pad, w, h, 0x00, 4);
    battery_label[1] = label(battery_fill, UI_FONT_MEDIUM, 0, (h - text_h)/2, w, LV_TEXT_ALIGN_CENTER);
    lv_obj_set_style_text_color(battery_label[1], lv_color_white(), 0);
    for(int i = 0; i < 2; i++) single_line(battery_label[i], UI_FONT_MEDIUM);
}

// Note: observer/subject could be used if multiple UI elements depend on a
// single variable change
void ui_screen_main_init(void) {
    ui_screen_main = lv_obj_create(NULL);
    lv_obj_set_scrollable(ui_screen_main, false);
    lv_obj_set_style_bg_color(ui_screen_main, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(ui_screen_main, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(ui_screen_main, 0, 0);

    build_weather();
    build_chores();
    build_energy();
    box(ui_screen_main, MARGIN, DIVIDER1_Y, CONTENT_W, 6, 0x00, 3);
    build_row2();
    box(ui_screen_main, MARGIN, DIVIDER2_Y, CONTENT_W, 6, 0x00, 3);
    build_calendar();
    build_status_bar();
}

void ui_set_message(const char * text) {
    set_text(message_label, text);
}

void ui_set_status(const char * text) {
    set_text(status_label, text);
}

void ui_set_battery(uint8_t percent) {
    percent = LV_MIN(percent, 100);
    lv_obj_set_width(battery_fill, LV_MAX(1, (BATTERY_W - 2*BATTERY_PAD) * percent / 100));
    char text[8];
    lv_snprintf(text, sizeof(text), "%u%%", percent);
    for(int i = 0; i < 2; i++) set_text(battery_label[i], text);
}

void ui_set_weather(ui_icon_t icon, const char * rain) {
    ui_icon_set(weather_icon, icon);
    set_text(weather_rain, rain);
}

void ui_set_steps(int person, int32_t steps) {
    if(person < 0 || person >= UI_PERSONS) return;
    char text[12];
    lv_snprintf(text, sizeof(text), "%" LV_PRId32, steps);
    set_text(steps_label[person], text);
}

void ui_set_commute(int person, const char * text) {
    if(person < 0 || person >= UI_PERSONS) return;
    set_text(commute_label[person], text);
}

void ui_set_chore(int index, const char * text) {
    if(index < 0 || index >= UI_CHORES) return;
    set_text(chore_label[index], text);
}

void ui_set_energy(ui_energy_t node, const char * text) {
    if(node >= UI_ENERGY_COUNT) return;
    set_text(energy_label[node], text);
}

void ui_set_entity(int index, const char * name, const char * value) {
    if(index < 0 || index >= UI_ENTITIES) return;
    if(name == NULL) name = value = "";
    const bool name_changed = set_text(entity[index].name, name);
    const bool value_changed = set_text(entity[index].value, value);
    if(!name_changed && !value_changed) return;

    lv_point_t n, v;
    lv_text_get_size(&n, name, UI_FONT_MEDIUM, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_text_get_size(&v, value, UI_FONT_LARGE, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    entity[index].text_w = LV_MAX(n.x, v.x) + 1;
    layout_entities();
}

void ui_set_day(int row, ui_icon_t icon, const char * temp, const char * weekday, const char * date) {
    if(row < 0 || row >= UI_DAYS) return;
    ui_icon_set(day[row].icon, icon);
    set_text(day[row].temp, temp);
    set_text(day[row].weekday, weekday);
    set_text(day[row].date, date);
}

void ui_set_events(int row, int person, const char * const titles[UI_CHIPS]) {
    if(row < 0 || row >= UI_DAYS || person < 0 || person >= UI_PERSONS) return;
    lv_obj_t ** chips = day[row].chip[person];
    lv_obj_t ** labels = day[row].chip_label[person];

    int count = 0;
    int32_t width[UI_CHIPS];
    while(count < UI_CHIPS && titles[count]) {
        lv_point_t size;
        lv_text_get_size(&size, titles[count], UI_FONT_LARGE, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        width[count++] = size.x;
    }

    // If the titles don't all fit, only the longest ones are truncated: each title gets an
    // equal share of the lane, and what the shorter ones don't need is for the others
    int32_t space = LANE_W - count*2*CHIP_PAD - (count - 1)*CHIP_GAP;
    int32_t limit = LV_COORD_MAX;
    bool fits[UI_CHIPS] = {0};
    for(int left = count; left > 0;) {
        limit = space/left;
        const int before = left;
        for(int s = 0; s < count; s++) {
            if(fits[s] || width[s] > limit) continue;
            fits[s] = true;
            space -= width[s];
            left--;
        }
        if(left == before) break;
    }

    for(int s = 0; s < UI_CHIPS; s++) {
        if(s >= count) {
            if(chips[s]) lv_obj_set_hidden(chips[s], true);
            continue;
        }
        if(chips[s] == NULL) chips[s] = chip_create(day[row].lane[person], &labels[s]);
        lv_obj_set_width(labels[s], fits[s] ? width[s] : limit);
        set_text(labels[s], titles[s]);
        lv_obj_set_hidden(chips[s], false);
    }
}

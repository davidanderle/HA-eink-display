#include <stdio.h>
#include <string.h>
#include "../ui.h"
#include "src/libs/qrcode/qrcodegen.h"

// Shown until HA has the key of the display

// 41x41 modules, for up to 106 characters with medium error correction
#define QR_VERSION  (6)
#define QR_SIZE     (820)
#define QR_Y        (330)
#define TEXT_MARGIN (110)

static lv_obj_t * screen;
static uint8_t qr[qrcodegen_BUFFER_LEN_FOR_VERSION(QR_VERSION)];

// LVGL's own widget would need an image, and the code for drawing that
static void draw_qr_cb(lv_event_t * e) {
    lv_layer_t * layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target_obj(e), &a);
    const int n = qrcodegen_getSize(qr);
    const int32_t px = lv_area_get_width(&a) / n;
    const int32_t left = a.x1 + (lv_area_get_width(&a) - n*px)/2;

    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = lv_color_black();
    for(int y = 0; y < n; y++) {
        const int32_t y1 = a.y1 + y*px;
        // It's drawn in strips, most of the rows aren't in this one
        if(y1 > layer->_clip_area.y2 || y1 + px <= layer->_clip_area.y1) continue;
        for(int x = 0, end; x < n; x = end + 1) {
            for(end = x; qrcodegen_getModule(qr, end, y); end++); // False outside of the code
            if(end == x) continue;
            lv_draw_rect(layer, &dsc, &(lv_area_t) { left + x*px, y1, left + end*px - 1, y1 + px - 1 });
        }
    }
}

static void add_text(const lv_font_t * font, int32_t y, lv_text_align_t align, const char * text) {
    lv_obj_t * l = lv_label_create(screen);
    lv_obj_set_pos(l, TEXT_MARGIN, y);
    lv_obj_set_width(l, DISPLAY_UI_W - 2*TEXT_MARGIN);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_black(), 0);
    lv_obj_set_style_text_align(l, align, 0);
    lv_obj_set_style_text_line_space(l, 14, 0);
    lv_label_set_text(l, text);
}

void ui_show_setup(const char * key) {
    lv_obj_t * old = screen;
    screen = lv_obj_create(NULL);
    lv_obj_set_scrollable(screen, false);
    lv_obj_set_style_bg_color(screen, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);

    // The HA app opens these links, and tells HA what comes after the last slash
    char text[128];
    uint8_t temp[sizeof(qr)];
    snprintf(text, sizeof(text), "https://www.home-assistant.io/tag/eink-%s", key);
    qrcodegen_encodeText(text, temp, qr, qrcodegen_Ecc_MEDIUM, qrcodegen_VERSION_MIN, QR_VERSION, qrcodegen_Mask_AUTO, true);

    add_text(UI_FONT_LARGE, 120, LV_TEXT_ALIGN_CENTER, "Connect me to Home Assistant");
    add_text(UI_FONT_MEDIUM, 210, LV_TEXT_ALIGN_CENTER, "Settings > Devices & services");

    lv_obj_t * o = lv_obj_create(screen);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, (DISPLAY_UI_W - QR_SIZE)/2, QR_Y);
    lv_obj_set_size(o, QR_SIZE, QR_SIZE);
    lv_obj_add_event_cb(o, draw_qr_cb, LV_EVENT_DRAW_MAIN, NULL);

    add_text(UI_FONT_MEDIUM, QR_Y + QR_SIZE + 70, LV_TEXT_ALIGN_LEFT,
             "1. Start adding the display there, or select Reconfigure if it's asking for it.\n"
             "2. Choose to scan the code.\n"
             "3. Scan it with the camera of a phone that has the Home Assistant app.");

    // In groups, so that it's easier to type
    size_t len = snprintf(text, sizeof(text), "Or type this key:\n");
    for(size_t i = 0; key[i]; i++) {
        if(i && i % 4 == 0) text[len++] = ' ';
        text[len++] = key[i];
    }
    text[len] = '\0';
    add_text(UI_FONT_MEDIUM, QR_Y + QR_SIZE + 290, LV_TEXT_ALIGN_CENTER, text);
    add_text(UI_FONT_MEDIUM, DISPLAY_UI_H - 130, LV_TEXT_ALIGN_CENTER,
             "The BOOT button switches between this and the last data.");

    lv_screen_load(screen);
    if(old) lv_obj_delete(old);
}

void ui_hide_setup(void) {
    if(screen == NULL) return;
    lv_screen_load(ui_screen_main);
    lv_obj_delete(screen);
    screen = NULL;
}

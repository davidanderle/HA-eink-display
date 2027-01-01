#ifndef DISPLAY_H
#define DISPLAY_H

#include <stdbool.h>
#include "lvgl.h"

// Native (landscape) resolution of the panel
#define DISPLAY_HOR_RES (1872)
#define DISPLAY_VER_RES (1404)
// The panel is mounted in portrait: LVGL renders a 1404x1872 UI and
// the IT8951 rotates it to the panel's native orientation while it's being loaded
#define DISPLAY_UI_W (DISPLAY_VER_RES)
#define DISPLAY_UI_H (DISPLAY_HOR_RES)
// LVGL renders in L8 (1 byte per pixel), one strip of the screen at a time. The two
// strips are in the internal RAM, as the PSRAM is several times slower
#ifndef DISPLAY_DRAW_BUF_ROWS
#define DISPLAY_DRAW_BUF_ROWS (44)
#endif
#define DISPLAY_DRAW_BUF_SIZE (DISPLAY_UI_W*DISPLAY_DRAW_BUF_ROWS)

// VCOM printed on the cable of the panel, in mV. It differs from panel to panel. A
// wrong value reduces the contrast, and may damage the panel in the long run.
#ifndef DISPLAY_VCOM_MV
#define DISPLAY_VCOM_MV (-1580)
#endif

// GPIO of the load switch that supplies the IT8951 board (active high). Leave it
// at -1 if the board is always powered.
#ifndef DISPLAY_PWR_EN_GPIO
#define DISPLAY_PWR_EN_GPIO (-1)
#endif
// Low power mode of the IT8951 between updates. Both keep the frame buffer.
// 0: SLEEP. Turns the PLL, the oscillator and the panel's supply off as well.
// 1: STANDBY. Only gates the clocks. The GxEPD2 library reports that some boards
//    draw less in this mode, so measure both.
#ifndef DISPLAY_IDLE_IN_STANDBY
#define DISPLAY_IDLE_IN_STANDBY (0)
#endif
// What to do with the load switch while the ESP32 is in deep sleep:
// 0: keep the IT8951 powered but asleep. Its frame buffer survives, so the next
//    update only refreshes what has changed.
// 1: cut the power. The frame buffer is lost, so the next update clears and 
//    redraws the whole panel.
#ifndef DISPLAY_CUT_POWER_IN_DEEP_SLEEP
#define DISPLAY_CUT_POWER_IN_DEEP_SLEEP (0)
#endif
#if DISPLAY_CUT_POWER_IN_DEEP_SLEEP && DISPLAY_PWR_EN_GPIO < 0
#error "Cutting the power needs a load switch, set DISPLAY_PWR_EN_GPIO"
#endif

/// @brief Sets up the bus and the IT8951. The ISR service of the GPIOs has to be installed.
/// The panel is cleared, unless the
/// IT8951 still has the image that's shown (see display_is_image_retained). It stays
/// awake until display_finish()
/// @return False if the IT8951 doesn't respond
bool display_init(void);
/// @brief Wakes the IT8951 up, without waiting for it. Drawing does this as well, but the
/// first refresh only starts ~25ms after this. So call it as soon as it's known that
/// there's something to draw, followed by lv_refr_now() and display_finish()
void display_wake(void);
/// @brief Makes the next refresh cover the whole panel, which removes the ghosts that
/// partial refreshes leave behind. The IT8951 still has the pixels that didn't change
void display_refresh_all(void);
/// @brief Waits until the panel is refreshed and puts the IT8951 to sleep. Must be
/// called after lv_refr_now(), which only starts the refresh. There's ~1s in between
/// for work that doesn't use the display.
/// @return Same as @ref display_is_ok
bool display_finish(void);
/// @brief True from the start of a refresh until display_finish()
bool display_is_refreshing(void);
/// @brief Re-initialises the IT8951 after an error and clears the panel. It stays awake
/// until display_finish()
bool display_recover(void);
/// @brief False if the communication with the IT8951 has failed since the last
/// display_init() or display_recover()
bool display_is_ok(void);
bool display_is_image_retained(void);
/// @brief Sets the pins to a safe state for the deep sleep of the ESP32. The 
/// IT8951 itself is already asleep, except during updates.
void display_prepare_deep_sleep(void);

// LVGL callbacks
void display_flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map);
void display_rounder(lv_event_t *e);

#endif

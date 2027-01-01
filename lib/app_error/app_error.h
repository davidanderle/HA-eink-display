#ifndef APP_ERROR_H
#define APP_ERROR_H

#include <stdbool.h>
#include <stdint.h>

/// @brief What's wrong with the display. Advertised to HA and shown at the bottom of the
/// screen, so don't renumber them. If there are several, the first one is reported.
typedef enum {
    ERROR_NONE,
    ERROR_DISPLAY,  // The IT8951 doesn't respond. It can't be shown on the screen
    ERROR_TRANSFER, // A message was cut off or damaged
    ERROR_MESSAGE,  // A message isn't a JSON object
    ERROR_STORAGE,  // The data can't be saved, so it's lost at the next reset
    ERROR_BATTERY,  // The battery can't be measured
    ERROR_RESTART,  // It has restarted after a crash or a voltage drop. Until the next message
    ERROR_NO_DATA,  // Nothing has arrived for over a day
    ERROR_NOT_PAIRED, // HA doesn't have the key yet
    ERROR_EMPTY,    // It only wakes up for the button now
    ERROR_COUNT,
} app_error_t;

/// @brief Call it each time something has been tried. They are remembered in deep sleep,
/// but not after a reset. Always report the same error from the same task.
/// @param failed False clears the error
void app_error_report(app_error_t error, bool failed);
/// @brief The current error for HA
app_error_t app_error_get(void);
/// @brief The current error for the screen. Refreshing that is slow, so a failed transfer
/// is left out until it has failed twice in a row, as HA soon tries it again.
app_error_t app_error_get_visible(void);
/// @brief Short name for the screen
const char *app_error_name(app_error_t error);

#endif

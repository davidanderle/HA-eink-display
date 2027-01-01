#ifndef MODEL_H
#define MODEL_H

#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"

typedef enum {
    MODEL_INVALID,   // Not a JSON object, ignored
    MODEL_UNCHANGED,
    MODEL_UPDATED,
} model_result_t;

/// @brief Loads the last saved data, or starts empty
void model_load(const char *path);
/// @brief True if model_merge() would change the data. Doesn't change anything itself
bool model_is_news(const char *json);
/// @brief Replaces the top-level keys that are present in the message and keeps 
/// the rest. This way HA only has to send the sections that have changed.
/// @param timestamp The message's "timestamp" (Unix time in seconds), or 0 if it has
/// none. It's not part of the data, so it doesn't count as a change.
model_result_t model_merge(const char *json, /*out*/ int64_t *timestamp);
/// @brief Saves the data in a way that a power loss can't corrupt it
bool model_save(const char *path);
/// @brief NULL until model_load()
const cJSON *model_get(void);

#endif

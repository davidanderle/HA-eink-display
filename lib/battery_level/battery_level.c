#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include "battery_level.h"

// Typical LiPo discharge curve (mV -> %) at a low load. A full one settles just below
// the 4.2V it's charged to
static const struct { uint16_t mv; uint8_t percent; } curve[] = {
    {3300, 0}, {3500, 5}, {3600, 15}, {3700, 35}, {3800, 55},
    {3900, 70}, {4000, 80}, {4100, 90}, {4180, 100},
};
#define CURVE_LEN (sizeof(curve)/sizeof(curve[0]))

/// @param voltage In 1/256 mV
/// @return State of charge in 1/100 percent
static int32_t to_percent(uint32_t voltage) {
    if(voltage <= curve[0].mv*256u) return 0;
    for(size_t i = 1; i < CURVE_LEN; i++) {
        if(voltage > curve[i].mv*256u) continue;
        const uint32_t span = (curve[i].mv - curve[i-1].mv)*256u;
        const uint32_t steps = (curve[i].percent - curve[i-1].percent)*100u;
        return curve[i-1].percent*100 + steps*(voltage - curve[i-1].mv*256u)/span;
    }
    return 100*100;
}

uint8_t battery_level_update(battery_level_t *level, uint32_t mv, uint8_t length) {
    const bool is_first = level->readings == 0;
    // A plain average of the readings until there are enough of them
    if(level->readings < length) level->readings++;
    level->average += ((int32_t)(mv*256) - (int32_t)level->average) / level->readings;

    const int32_t percent = to_percent(level->average);
    const uint8_t rounded = (percent + 50)/100;
    // The ends of the scale can't be passed by a whole percent
    if(is_first || abs(percent - level->percent*100) >= 100 || rounded == 0 || rounded == 100) {
        level->percent = rounded;
    }
    return level->percent;
}

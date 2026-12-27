/*
 * Is a battery fitted? The Tab5's pack has two Li-ion cells: a real one reads over 5 V, also when it is empty. With
 * no pack the same place read 2.17 V and 0 mA, charger on. Plain C with no ESP-IDF in it:
 * tests/host/tab5_battery_test.c runs it on a PC.
 */
#pragma once

#include <stdbool.h>

#define BATTERY_PACK_MIN_MV 5000
#define BATTERY_AGREE       2       /* readings in a row that say otherwise before the answer changes */

typedef struct {
    bool fitted;
    int  against;
} battery_seen_t;

static inline bool battery_reads_fitted(int pack_mv)
{
    return pack_mv >= BATTERY_PACK_MIN_MV;
}

/* One more reading; true when the answer changed */
static inline bool battery_seen_step(battery_seen_t *b, int pack_mv)
{
    if (battery_reads_fitted(pack_mv) == b->fitted) {
        b->against = 0;
        return false;
    }
    if (++b->against < BATTERY_AGREE) return false;
    b->fitted = !b->fitted;
    b->against = 0;
    return true;
}

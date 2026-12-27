/*
 * Host test for "is a battery fitted?" on the Tab5 (boards/m5stack_tab5/board/board_battery.h). From the repo root:
 *
 *   cc -std=c11 -Wall -Wextra -Werror -Iboards/m5stack_tab5/board tests/host/tab5_battery_test.c \
 *      -o /tmp/tab5_battery_test && /tmp/tab5_battery_test
 */
#include "board_battery.h"

#include <assert.h>
#include <stdio.h>

int main(void)
{
    battery_seen_t b = { false, 0 };
    for (int i = 0; i < 1000; i++) assert(!battery_seen_step(&b, 2167) && !b.fitted);     /* the measured board */
    assert(!battery_seen_step(&b, 8300) && !battery_seen_step(&b, 0) && !b.fitted);       /* one stray reading */
    assert(!battery_seen_step(&b, 7400) && battery_seen_step(&b, 7400) && b.fitted);      /* clipped on */
    for (int mv = 8400; mv >= 5000; mv -= 10) assert(!battery_seen_step(&b, mv) && b.fitted);
    assert(!battery_seen_step(&b, 2167) && !battery_seen_step(&b, 6000) && b.fitted);
    assert(!battery_seen_step(&b, 2167) && battery_seen_step(&b, 2167) && !b.fitted);     /* taken off */
    puts("tab5 battery: ok");
    return 0;
}

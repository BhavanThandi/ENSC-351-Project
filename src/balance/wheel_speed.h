/*
 * wheel_speed.h - wheel speed from encoder counts.
 *
 * One encoder count is under 0.2 mm of travel, so at 200 Hz a single tick's
 * count change is too coarse to give a useful speed. Instead the speed is the
 * count change over the last WHEEL_SPEED_WINDOW ticks.
 */
#ifndef BALANCE_WHEEL_SPEED_H
#define BALANCE_WHEEL_SPEED_H

#include <stdint.h>

#define WHEEL_SPEED_WINDOW 10 /* 50 ms at 200 Hz */

typedef struct {
    int32_t counts[WHEEL_SPEED_WINDOW];
    uint32_t next; /* index the next sample goes into (also the oldest sample) */
    uint32_t filled;
    float metres_per_count;
    float dt;
} wheel_speed_t;

void wheel_speed_init(wheel_speed_t *ws, float counts_per_rev, float wheel_diameter_m, float dt);

/* Add this tick's cumulative count and return the speed in m/s. */
float wheel_speed_update(wheel_speed_t *ws, int32_t count);

#endif /* BALANCE_WHEEL_SPEED_H */

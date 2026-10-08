#include "balance/wheel_speed.h"

#define PI_F 3.14159265f

void wheel_speed_init(wheel_speed_t *ws, float counts_per_rev, float wheel_diameter_m, float dt)
{
    for (int i = 0; i < WHEEL_SPEED_WINDOW; i++) {
        ws->counts[i] = 0;
    }
    ws->next = 0;
    ws->filled = 0;
    ws->metres_per_count = PI_F * wheel_diameter_m / counts_per_rev;
    ws->dt = dt;
}

float wheel_speed_update(wheel_speed_t *ws, int32_t count)
{
    float speed = 0.0f;
    if (ws->filled > 0) {
        /* oldest sample: the slot we're about to overwrite once the window is full */
        uint32_t oldest = ws->filled < WHEEL_SPEED_WINDOW ? 0 : ws->next;
        uint32_t ticks = ws->filled < WHEEL_SPEED_WINDOW ? ws->filled : WHEEL_SPEED_WINDOW;
        /* subtracting as unsigned handles the counter wrapping around */
        int32_t delta = (int32_t)((uint32_t)count - (uint32_t)ws->counts[oldest]);
        speed = (float)delta * ws->metres_per_count / ((float)ticks * ws->dt);
    }

    ws->counts[ws->next] = count;
    ws->next = (ws->next + 1) % WHEEL_SPEED_WINDOW;
    if (ws->filled < WHEEL_SPEED_WINDOW) {
        ws->filled++;
    }
    return speed;
}

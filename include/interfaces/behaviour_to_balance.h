/*
 * behaviour_to_balance.h - Behaviour -> Balance
 *
 * Motion and camera commands for the balance loop.
 * State interface: Behaviour publishes this every loop, even if nothing changed,
 * so Balance can tell Behaviour is still alive.
 *
 * If Balance moves to the R5F core, this struct is what gets sent over RPMsg,
 * so keep it plain (no pointers).
 */
#ifndef INTERFACES_BEHAVIOUR_TO_BALANCE_H
#define INTERFACES_BEHAVIOUR_TO_BALANCE_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint64_t timestamp_ns;   /* time_now_ns() when the command was made */
    float forward_speed_mps; /* + forward, - backward (m/s) */
    float turn_rate_dps;     /* + turn left (counter-clockwise seen from above), - turn right (deg/s) */
    float camera_pitch_deg;  /* camera angle relative to the ground: 0 = level, + = up (deg) */
    bool enable;             /* false = motors off. A zeroed struct is therefore safe.
                              * "Stop" means enable = true with zero speed (keep balancing). */
} behaviour_to_balance_t;

#endif /* INTERFACES_BEHAVIOUR_TO_BALANCE_H */

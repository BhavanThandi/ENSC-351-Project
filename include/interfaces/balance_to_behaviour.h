/*
 * balance_to_behaviour.h - Balance -> Behaviour
 *
 * Status from the balance loop.
 * State interface: Balance publishes this every loop.
 *
 * If Balance moves to the R5F core, this struct is what comes back over RPMsg,
 * so keep it plain (no pointers).
 */
#ifndef INTERFACES_BALANCE_TO_BEHAVIOUR_H
#define INTERFACES_BALANCE_TO_BEHAVIOUR_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint64_t timestamp_ns; /* time_now_ns() when the status was measured */
    float tilt_deg;        /* body tilt from vertical: 0 = upright, + = leaning forward (deg) */
    float left_wheel_mps;  /* left wheel ground speed, + = forward (m/s) */
    float right_wheel_mps; /* right wheel ground speed, + = forward (m/s) */
    bool fallen;           /* tilt is past the recovery limit and Balance has cut the motors */
} balance_to_behaviour_t;

#endif /* INTERFACES_BALANCE_TO_BEHAVIOUR_H */

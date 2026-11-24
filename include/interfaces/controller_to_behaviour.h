/*
 * controller_to_behaviour.h - Bluetooth game controller -> Behaviour
 *
 * Manual driving input. The controller always overrides following.
 * State interface: published at a fixed 50 Hz with the latest state, also when
 * nothing changed (a held stick sends no input events), so it acts as a
 * heartbeat. With no controller connected it is still published at 50 Hz, with
 * connected = false and zeroed sticks/buttons.
 * Behaviour stops the robot if timestamp_ns gets too old (the controller thread
 * stalled) or connected is false.
 */
#ifndef INTERFACES_CONTROLLER_TO_BEHAVIOUR_H
#define INTERFACES_CONTROLLER_TO_BEHAVIOUR_H

#include <stdbool.h>
#include <stdint.h>

/* Button bits for controller_to_behaviour_t.buttons (1 = pressed).
 * Named by position so they work for PlayStation and Xbox pads. */
#define CTRL_BTN_SOUTH  (1u << 0) /* Cross / A */
#define CTRL_BTN_EAST   (1u << 1) /* Circle / B */
#define CTRL_BTN_WEST   (1u << 2) /* Square / X */
#define CTRL_BTN_NORTH  (1u << 3) /* Triangle / Y */
#define CTRL_BTN_L1     (1u << 4)
#define CTRL_BTN_R1     (1u << 5)
#define CTRL_BTN_L2     (1u << 6)
#define CTRL_BTN_R2     (1u << 7)
#define CTRL_BTN_SELECT (1u << 8) /* Share / View */
#define CTRL_BTN_START  (1u << 9) /* Options / Menu */

typedef struct {
    uint64_t timestamp_ns; /* time_now_ns() when published (every 20 ms) */
    bool connected;
    /* Sticks, -1..1. y is +1 when pushed up/forward (flip the raw axis if needed). */
    float left_x;  /* -1 left, +1 right */
    float left_y;  /* -1 back, +1 forward */
    float right_x;
    float right_y;
    uint32_t buttons; /* CTRL_BTN_* bitmask */
} controller_to_behaviour_t;

#endif /* INTERFACES_CONTROLLER_TO_BEHAVIOUR_H */

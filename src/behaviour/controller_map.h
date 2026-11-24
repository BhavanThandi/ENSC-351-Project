/*
 * controller_map.h - turns Linux evdev gamepad events into controller_to_behaviour_t
 * (part of the controller, owner: Albert)
 *
 * Pure logic, no I/O, so the tests can drive it with made-up events:
 *   1. controller_map_init(), then controller_map_set_axis() for every axis the
 *      device has (min/max/value from EVIOCGABS).
 *   2. controller_map_apply() for every struct input_event read from the device.
 *      If it returns CONTROLLER_MAP_RESYNC, events were lost (SYN_DROPPED): read
 *      the full state (EVIOCGKEY, EVIOCGABS) and pass it to controller_map_resync().
 *   3. controller_map_state() fills in the sticks and buttons.
 *
 * Sticks: ABS_X/ABS_Y (left), ABS_RX/ABS_RY (right). Pads with no ABS_RX/ABS_RY
 * but with ABS_GAS/ABS_BRAKE triggers (some Bluetooth HID layouts) have the right
 * stick on ABS_Z/ABS_RZ instead.
 * Triggers: ABS_Z or ABS_BRAKE -> L2, ABS_RZ or ABS_GAS -> R2 (pressed past half
 * travel), or the BTN_TL2/BTN_TR2 keys.
 */
#ifndef BEHAVIOUR_CONTROLLER_MAP_H
#define BEHAVIOUR_CONTROLLER_MAP_H

#include <linux/input.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "interfaces/controller_to_behaviour.h"

/* Stick values closer to 0 than this are reported as exactly 0. */
#define CONTROLLER_STICK_SNAP 0.02f

/* Size of an unsigned long array holding n bits (the format EVIOCGBIT/EVIOCGKEY use). */
#define CONTROLLER_BITS_PER_LONG (8 * sizeof(unsigned long))
#define CONTROLLER_BIT_LONGS(n) (((n) + CONTROLLER_BITS_PER_LONG - 1) / CONTROLLER_BITS_PER_LONG)

typedef struct {
    bool present; /* the device has this axis */
    int32_t min;
    int32_t max;
} controller_axis_info_t;

typedef struct {
    controller_axis_info_t axis[ABS_CNT];
    int32_t raw[ABS_CNT]; /* latest raw value of each axis */
    uint32_t key_buttons; /* CTRL_BTN_* set by EV_KEY events */
    bool swap_north_west; /* see controller_map_button_bit() */
    bool dropping;        /* after SYN_DROPPED: ignore events up to the next SYN_REPORT */
    bool got_report;      /* a SYN_REPORT has arrived since init: the raw values are real */
} controller_map_t;

/* Microsoft's USB vendor ID: Xbox pads, wired (xpad) or Bluetooth. */
#define CONTROLLER_VENDOR_MICROSOFT 0x045e

/* CONTROLLER_SWAP_NORTH_WEST values */
#define CONTROLLER_SWAP_AUTO (-1) /* unset: swap for Xbox pads only */
#define CONTROLLER_SWAP_OFF 0
#define CONTROLLER_SWAP_ON 1

typedef enum {
    CONTROLLER_MAP_OK,
    CONTROLLER_MAP_RESYNC, /* events were dropped: read the full state and call controller_map_resync() */
} controller_map_result_t;

/* Forget every axis and button (and got_report). swap_north_west: see controller_map_button_bit(). */
void controller_map_init(controller_map_t *m, bool swap_north_west);

/* Record one axis the device has, with its range and current value. */
void controller_map_set_axis(controller_map_t *m, unsigned int code, int32_t min, int32_t max,
                             int32_t value);

/* Apply one event to the state. */
controller_map_result_t controller_map_apply(controller_map_t *m, const struct input_event *ev);

/*
 * Replace the whole state after SYN_DROPPED.
 * key_bits:   KEY_CNT bits from EVIOCGKEY (CONTROLLER_BIT_LONGS(KEY_CNT) longs).
 * abs_values: current value of every axis, indexed by ABS_* code (only present axes are used).
 */
void controller_map_resync(controller_map_t *m, const unsigned long *key_bits,
                           const int32_t abs_values[ABS_CNT]);

/*
 * Fill out's sticks and buttons (timestamp_ns and connected are left alone).
 * All zero until the first SYN_REPORT: HID pads can report every axis as 0
 * (= full left/forward) until they send their first input report.
 */
void controller_map_state(const controller_map_t *m, controller_to_behaviour_t *out);

/* Raw stick value -> -1..1 around the centre of the range, clamped, small values snapped to 0. */
float controller_map_stick(const controller_axis_info_t *axis, int32_t raw);

/* True if a trigger axis is pressed past half its travel. */
bool controller_map_trigger_pressed(const controller_axis_info_t *axis, int32_t raw);

/*
 * CTRL_BTN_* bit for an evdev key code, or 0 if it isn't mapped.
 * BTN_NORTH/BTN_WEST follow the kernel's positional convention (top / left
 * button); swap_north_west swaps them for drivers that report them the other way.
 */
uint32_t controller_map_button_bit(unsigned int code, bool swap_north_west);

/*
 * Whether to swap BTN_NORTH/BTN_WEST for a device. Xbox drivers (xpad,
 * hid-microsoft, hid-generic, xpadneo) send BTN_X (= BTN_NORTH) for the left X
 * button and BTN_Y (= BTN_WEST) for the top Y button, so AUTO swaps for
 * Microsoft pads; hid-playstation is already positional.
 * override: CONTROLLER_SWAP_AUTO, _OFF or _ON.
 */
bool controller_map_swap_for(uint16_t vendor, int override);

/* CONTROLLER_SWAP_NORTH_WEST string -> override: NULL/empty = AUTO, "0" = OFF, anything else = ON. */
int controller_map_parse_swap(const char *env_value);

/* True if bit is set in an EVIOCGBIT/EVIOCGKEY style bit array. */
bool controller_map_test_bit(const unsigned long *bits, unsigned int bit);

/* True if a device's capabilities look like a gamepad: EV_ABS with ABS_X and ABS_Y,
 * EV_KEY with BTN_SOUTH. Arrays are EV_CNT, ABS_CNT and KEY_CNT bits. */
bool controller_map_is_gamepad(const unsigned long *ev_bits, const unsigned long *abs_bits,
                               const unsigned long *key_bits);

#endif /* BEHAVIOUR_CONTROLLER_MAP_H */

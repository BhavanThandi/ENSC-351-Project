/*
 * controller_map.c - evdev gamepad events -> sticks and CTRL_BTN_* bits (no I/O)
 */
#include "behaviour/controller_map.h"

#include <string.h>

void controller_map_init(controller_map_t *m, bool swap_north_west)
{
    memset(m, 0, sizeof(*m));
    m->swap_north_west = swap_north_west;
}

void controller_map_set_axis(controller_map_t *m, unsigned int code, int32_t min, int32_t max,
                             int32_t value)
{
    if (code >= ABS_CNT) {
        return;
    }
    m->axis[code] = (controller_axis_info_t){ .present = true, .min = min, .max = max };
    m->raw[code] = value;
}

uint32_t controller_map_button_bit(unsigned int code, bool swap_north_west)
{
    switch (code) {
    case BTN_SOUTH:
        return CTRL_BTN_SOUTH;
    case BTN_EAST:
        return CTRL_BTN_EAST;
    case BTN_NORTH:
        return swap_north_west ? CTRL_BTN_WEST : CTRL_BTN_NORTH;
    case BTN_WEST:
        return swap_north_west ? CTRL_BTN_NORTH : CTRL_BTN_WEST;
    case BTN_TL:
        return CTRL_BTN_L1;
    case BTN_TR:
        return CTRL_BTN_R1;
    case BTN_TL2:
        return CTRL_BTN_L2;
    case BTN_TR2:
        return CTRL_BTN_R2;
    case BTN_SELECT:
        return CTRL_BTN_SELECT;
    case BTN_START:
        return CTRL_BTN_START;
    default:
        return 0;
    }
}

bool controller_map_swap_for(uint16_t vendor, int override)
{
    if (override == CONTROLLER_SWAP_OFF) {
        return false;
    }
    if (override == CONTROLLER_SWAP_ON) {
        return true;
    }
    return vendor == CONTROLLER_VENDOR_MICROSOFT;
}

int controller_map_parse_swap(const char *env_value)
{
    if (env_value == NULL || env_value[0] == '\0') {
        return CONTROLLER_SWAP_AUTO;
    }
    return strcmp(env_value, "0") == 0 ? CONTROLLER_SWAP_OFF : CONTROLLER_SWAP_ON;
}

controller_map_result_t controller_map_apply(controller_map_t *m, const struct input_event *ev)
{
    if (m->dropping) {
        /* the state is unknown until the next SYN_REPORT; then the caller re-reads it */
        if (ev->type == EV_SYN && ev->code == SYN_REPORT) {
            m->dropping = false;
            m->got_report = true;
            return CONTROLLER_MAP_RESYNC;
        }
        return CONTROLLER_MAP_OK;
    }

    switch (ev->type) {
    case EV_SYN:
        if (ev->code == SYN_DROPPED) {
            m->dropping = true;
        } else if (ev->code == SYN_REPORT) {
            m->got_report = true;
        }
        break;
    case EV_KEY: {
        uint32_t bit = controller_map_button_bit(ev->code, m->swap_north_west);
        if (ev->value != 0) { /* 1 = pressed, 2 = auto-repeat */
            m->key_buttons |= bit;
        } else {
            m->key_buttons &= ~bit;
        }
        break;
    }
    case EV_ABS:
        if (ev->code < ABS_CNT && m->axis[ev->code].present) {
            m->raw[ev->code] = ev->value;
        }
        break;
    default:
        break;
    }
    return CONTROLLER_MAP_OK;
}

void controller_map_resync(controller_map_t *m, const unsigned long *key_bits,
                           const int32_t abs_values[ABS_CNT])
{
    static const unsigned int KEYS[] = {
        BTN_SOUTH, BTN_EAST, BTN_NORTH, BTN_WEST, BTN_TL,
        BTN_TR,    BTN_TL2,  BTN_TR2,   BTN_SELECT, BTN_START,
    };

    m->key_buttons = 0;
    for (size_t i = 0; i < sizeof(KEYS) / sizeof(KEYS[0]); i++) {
        if (controller_map_test_bit(key_bits, KEYS[i])) {
            m->key_buttons |= controller_map_button_bit(KEYS[i], m->swap_north_west);
        }
    }
    for (unsigned int code = 0; code < ABS_CNT; code++) {
        if (m->axis[code].present) {
            m->raw[code] = abs_values[code];
        }
    }
    m->dropping = false;
}

float controller_map_stick(const controller_axis_info_t *axis, int32_t raw)
{
    if (!axis->present || axis->max <= axis->min) {
        return 0.0f;
    }
    double centre = ((double)axis->min + (double)axis->max) / 2.0;
    double half = ((double)axis->max - (double)axis->min) / 2.0;
    double v = ((double)raw - centre) / half;
    if (v > 1.0) {
        v = 1.0;
    } else if (v < -1.0) {
        v = -1.0;
    }
    if (v > -CONTROLLER_STICK_SNAP && v < CONTROLLER_STICK_SNAP) {
        return 0.0f;
    }
    return (float)v;
}

bool controller_map_trigger_pressed(const controller_axis_info_t *axis, int32_t raw)
{
    if (!axis->present || axis->max <= axis->min) {
        return false;
    }
    return 2 * ((int64_t)raw - axis->min) > (int64_t)axis->max - axis->min;
}

/* Value of one stick axis, or 0 if the device doesn't have it. */
static float stick(const controller_map_t *m, unsigned int code)
{
    return controller_map_stick(&m->axis[code], m->raw[code]);
}

static bool trigger(const controller_map_t *m, unsigned int code)
{
    return controller_map_trigger_pressed(&m->axis[code], m->raw[code]);
}

void controller_map_state(const controller_map_t *m, controller_to_behaviour_t *out)
{
    if (!m->got_report) {
        /* raw values may be the kernel's placeholder 0s, not the pad's real state */
        out->left_x = out->left_y = out->right_x = out->right_y = 0.0f;
        out->buttons = 0;
        return;
    }

    /* No ABS_RX/ABS_RY but separate GAS/BRAKE triggers: the right stick is on Z/RZ. */
    bool right_on_z = !(m->axis[ABS_RX].present && m->axis[ABS_RY].present) &&
                      m->axis[ABS_Z].present && m->axis[ABS_RZ].present &&
                      (m->axis[ABS_GAS].present || m->axis[ABS_BRAKE].present);

    /* evdev y is + down; ours is + up. 0 - v keeps a centred stick at +0. */
    out->left_x = stick(m, ABS_X);
    out->left_y = 0.0f - stick(m, ABS_Y);
    if (right_on_z) {
        out->right_x = stick(m, ABS_Z);
        out->right_y = 0.0f - stick(m, ABS_RZ);
    } else {
        out->right_x = stick(m, ABS_RX);
        out->right_y = 0.0f - stick(m, ABS_RY);
    }

    uint32_t buttons = m->key_buttons;
    if (trigger(m, ABS_BRAKE) || (!right_on_z && trigger(m, ABS_Z))) {
        buttons |= CTRL_BTN_L2;
    }
    if (trigger(m, ABS_GAS) || (!right_on_z && trigger(m, ABS_RZ))) {
        buttons |= CTRL_BTN_R2;
    }
    out->buttons = buttons;
}

bool controller_map_test_bit(const unsigned long *bits, unsigned int bit)
{
    return (bits[bit / CONTROLLER_BITS_PER_LONG] >> (bit % CONTROLLER_BITS_PER_LONG)) & 1UL;
}

bool controller_map_is_gamepad(const unsigned long *ev_bits, const unsigned long *abs_bits,
                               const unsigned long *key_bits)
{
    return controller_map_test_bit(ev_bits, EV_ABS) && controller_map_test_bit(ev_bits, EV_KEY) &&
           controller_map_test_bit(abs_bits, ABS_X) && controller_map_test_bit(abs_bits, ABS_Y) &&
           controller_map_test_bit(key_bits, BTN_SOUTH);
}

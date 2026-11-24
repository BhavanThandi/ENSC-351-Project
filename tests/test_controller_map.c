/*
 * test_controller_map.c - the controller's evdev mapping (sticks, triggers,
 * buttons, X/Y swap, first-report guard, SYN_DROPPED), its read loop fed
 * through a pipe, and the module's 50 Hz "not connected" heartbeat when
 * there is no controller.
 */
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "behaviour/controller.h"
#include "behaviour/controller_evdev.h"
#include "behaviour/controller_map.h"
#include "common/mailbox.h"
#include "common/time_util.h"
#include "test_util.h"

#define XPAD_MIN (-32768)
#define XPAD_MAX 32767
#define HID_MIN 0
#define HID_MAX 65535

static bool near(float a, float b)
{
    return fabsf(a - b) < 1e-3f;
}

static struct input_event ev(unsigned int type, unsigned int code, int32_t value)
{
    struct input_event e;
    memset(&e, 0, sizeof(e));
    e.type = (uint16_t)type;
    e.code = (uint16_t)code;
    e.value = value;
    return e;
}

static void apply(controller_map_t *m, unsigned int type, unsigned int code, int32_t value)
{
    struct input_event e = ev(type, code, value);
    CHECK(controller_map_apply(m, &e) == CONTROLLER_MAP_OK);
}

static controller_to_behaviour_t state(const controller_map_t *m)
{
    controller_to_behaviour_t out;
    memset(&out, 0xAB, sizeof(out)); /* make sure every field gets written */
    out.timestamp_ns = 0;
    out.connected = true;
    controller_map_state(m, &out);
    return out;
}

static void set_bit(unsigned long *bits, unsigned int bit)
{
    bits[bit / CONTROLLER_BITS_PER_LONG] |= 1UL << (bit % CONTROLLER_BITS_PER_LONG);
}

/* A map that has already seen the pad's first report (see test_first_report). */
static void fresh(controller_map_t *m, bool swap)
{
    controller_map_init(m, swap);
    apply(m, EV_SYN, SYN_REPORT, 0);
}

/* Wired xpad layout: sticks -32768..32767, triggers on Z/RZ 0..255 (xpadneo: 0..1023). */
static void setup_xpad(controller_map_t *m, bool swap)
{
    fresh(m, swap);
    controller_map_set_axis(m, ABS_X, XPAD_MIN, XPAD_MAX, 0);
    controller_map_set_axis(m, ABS_Y, XPAD_MIN, XPAD_MAX, 0);
    controller_map_set_axis(m, ABS_RX, XPAD_MIN, XPAD_MAX, 0);
    controller_map_set_axis(m, ABS_RY, XPAD_MIN, XPAD_MAX, 0);
    controller_map_set_axis(m, ABS_Z, 0, 255, 0);
    controller_map_set_axis(m, ABS_RZ, 0, 1023, 0);
}

static void test_stick_ranges(void)
{
    const controller_axis_info_t xpad = { true, XPAD_MIN, XPAD_MAX };
    CHECK(controller_map_stick(&xpad, 0) == 0.0f);
    CHECK(controller_map_stick(&xpad, -1) == 0.0f);
    CHECK(controller_map_stick(&xpad, 300) == 0.0f); /* snapped */
    CHECK(controller_map_stick(&xpad, XPAD_MIN) == -1.0f);
    CHECK(controller_map_stick(&xpad, XPAD_MAX) == 1.0f);
    CHECK(near(controller_map_stick(&xpad, 16384), 0.5f));
    CHECK(near(controller_map_stick(&xpad, -16384), -0.5f));
    CHECK(controller_map_stick(&xpad, 40000) == 1.0f); /* clamped */
    CHECK(controller_map_stick(&xpad, -40000) == -1.0f);

    const controller_axis_info_t hid = { true, HID_MIN, HID_MAX };
    CHECK(controller_map_stick(&hid, 32768) == 0.0f);
    CHECK(controller_map_stick(&hid, 32767) == 0.0f);
    CHECK(controller_map_stick(&hid, HID_MIN) == -1.0f);
    CHECK(controller_map_stick(&hid, HID_MAX) == 1.0f);
    CHECK(near(controller_map_stick(&hid, 49152), 0.5f));
    CHECK(controller_map_stick(&hid, 70000) == 1.0f);
    CHECK(controller_map_stick(&hid, -5) == -1.0f);

    /* missing axis or a broken range reads as centred */
    const controller_axis_info_t missing = { false, 0, 0 };
    const controller_axis_info_t broken = { true, 10, 10 };
    CHECK(controller_map_stick(&missing, 1234) == 0.0f);
    CHECK(controller_map_stick(&broken, 1234) == 0.0f);
}

static void test_triggers_pressed(void)
{
    const controller_axis_info_t t255 = { true, 0, 255 };
    CHECK(!controller_map_trigger_pressed(&t255, 0));
    CHECK(!controller_map_trigger_pressed(&t255, 127));
    CHECK(controller_map_trigger_pressed(&t255, 128));
    CHECK(controller_map_trigger_pressed(&t255, 255));
    const controller_axis_info_t t1023 = { true, 0, 1023 };
    CHECK(!controller_map_trigger_pressed(&t1023, 511));
    CHECK(controller_map_trigger_pressed(&t1023, 512));
    const controller_axis_info_t missing = { false, 0, 255 };
    CHECK(!controller_map_trigger_pressed(&missing, 255));
}

static void test_sticks_and_y_flip(void)
{
    controller_map_t m;
    setup_xpad(&m, false);

    controller_to_behaviour_t s = state(&m);
    CHECK(s.left_x == 0.0f && s.left_y == 0.0f && s.right_x == 0.0f && s.right_y == 0.0f);
    CHECK(!signbit(s.left_y) && !signbit(s.right_y)); /* centred is +0, not -0 */
    CHECK(s.buttons == 0);
    CHECK(s.connected && s.timestamp_ns == 0); /* left alone */

    apply(&m, EV_ABS, ABS_X, XPAD_MAX);
    apply(&m, EV_ABS, ABS_Y, XPAD_MIN); /* evdev: up is negative */
    apply(&m, EV_SYN, SYN_REPORT, 0);
    s = state(&m);
    CHECK(s.left_x == 1.0f && s.left_y == 1.0f);

    apply(&m, EV_ABS, ABS_X, XPAD_MIN);
    apply(&m, EV_ABS, ABS_Y, XPAD_MAX);
    apply(&m, EV_ABS, ABS_RX, 16384);
    apply(&m, EV_ABS, ABS_RY, -16384);
    s = state(&m);
    CHECK(s.left_x == -1.0f && s.left_y == -1.0f);
    CHECK(near(s.right_x, 0.5f) && near(s.right_y, 0.5f));

    /* Bluetooth HID range: 0..65535, up = 0 */
    fresh(&m, false);
    controller_map_set_axis(&m, ABS_X, HID_MIN, HID_MAX, 32768);
    controller_map_set_axis(&m, ABS_Y, HID_MIN, HID_MAX, 32768);
    s = state(&m);
    CHECK(s.left_x == 0.0f && s.left_y == 0.0f);
    apply(&m, EV_ABS, ABS_Y, HID_MIN);
    apply(&m, EV_ABS, ABS_X, HID_MIN);
    s = state(&m);
    CHECK(s.left_y == 1.0f && s.left_x == -1.0f);
    CHECK(s.right_x == 0.0f && s.right_y == 0.0f); /* no right stick */

    /* events for axes the device didn't report are ignored */
    apply(&m, EV_ABS, ABS_RX, 99999);
    apply(&m, EV_ABS, ABS_HAT0X, 1);
    s = state(&m);
    CHECK(s.right_x == 0.0f);
}

static void test_trigger_axes(void)
{
    controller_map_t m;
    setup_xpad(&m, false);

    apply(&m, EV_ABS, ABS_Z, 100);
    CHECK(state(&m).buttons == 0);
    apply(&m, EV_ABS, ABS_Z, 200);
    CHECK(state(&m).buttons == CTRL_BTN_L2);
    apply(&m, EV_ABS, ABS_RZ, 600);
    CHECK(state(&m).buttons == (CTRL_BTN_L2 | CTRL_BTN_R2));
    apply(&m, EV_ABS, ABS_Z, 0);
    apply(&m, EV_ABS, ABS_RZ, 0);
    CHECK(state(&m).buttons == 0);

    /* Bluetooth HID layout: right stick on Z/RZ, triggers on BRAKE (L2) / GAS (R2) */
    fresh(&m, false);
    controller_map_set_axis(&m, ABS_X, HID_MIN, HID_MAX, 32768);
    controller_map_set_axis(&m, ABS_Y, HID_MIN, HID_MAX, 32768);
    controller_map_set_axis(&m, ABS_Z, HID_MIN, HID_MAX, 32768);
    controller_map_set_axis(&m, ABS_RZ, HID_MIN, HID_MAX, 32768);
    controller_map_set_axis(&m, ABS_BRAKE, 0, 1023, 0);
    controller_map_set_axis(&m, ABS_GAS, 0, 1023, 0);
    controller_to_behaviour_t s = state(&m);
    CHECK(s.right_x == 0.0f && s.right_y == 0.0f && s.buttons == 0);

    apply(&m, EV_ABS, ABS_Z, HID_MAX);
    apply(&m, EV_ABS, ABS_RZ, HID_MIN);
    s = state(&m);
    CHECK(s.right_x == 1.0f && s.right_y == 1.0f);
    CHECK(s.buttons == 0); /* Z/RZ are a stick here, not triggers */

    apply(&m, EV_ABS, ABS_GAS, 1023);
    CHECK(state(&m).buttons == CTRL_BTN_R2);
    apply(&m, EV_ABS, ABS_BRAKE, 800);
    CHECK(state(&m).buttons == (CTRL_BTN_L2 | CTRL_BTN_R2));
    apply(&m, EV_ABS, ABS_GAS, 100);
    CHECK(state(&m).buttons == CTRL_BTN_L2);

    /* digital trigger keys */
    fresh(&m, false);
    apply(&m, EV_KEY, BTN_TL2, 1);
    apply(&m, EV_KEY, BTN_TR2, 1);
    CHECK(state(&m).buttons == (CTRL_BTN_L2 | CTRL_BTN_R2));
    apply(&m, EV_KEY, BTN_TL2, 0);
    CHECK(state(&m).buttons == CTRL_BTN_R2);
}

static void test_buttons(void)
{
    static const struct {
        unsigned int code;
        uint32_t bit;
        uint32_t swapped_bit;
    } CASES[] = {
        { BTN_SOUTH, CTRL_BTN_SOUTH, CTRL_BTN_SOUTH },  { BTN_EAST, CTRL_BTN_EAST, CTRL_BTN_EAST },
        { BTN_NORTH, CTRL_BTN_NORTH, CTRL_BTN_WEST },   { BTN_WEST, CTRL_BTN_WEST, CTRL_BTN_NORTH },
        { BTN_TL, CTRL_BTN_L1, CTRL_BTN_L1 },           { BTN_TR, CTRL_BTN_R1, CTRL_BTN_R1 },
        { BTN_TL2, CTRL_BTN_L2, CTRL_BTN_L2 },          { BTN_TR2, CTRL_BTN_R2, CTRL_BTN_R2 },
        { BTN_SELECT, CTRL_BTN_SELECT, CTRL_BTN_SELECT }, { BTN_START, CTRL_BTN_START, CTRL_BTN_START },
    };
    const size_t n = sizeof(CASES) / sizeof(CASES[0]);

    /* the aliases the task relies on */
    CHECK(BTN_A == BTN_SOUTH && BTN_GAMEPAD == BTN_SOUTH);
    CHECK(BTN_X == BTN_NORTH && BTN_Y == BTN_WEST);

    for (int swap = 0; swap <= 1; swap++) {
        controller_map_t m;
        fresh(&m, swap != 0);
        uint32_t all = 0;
        for (size_t i = 0; i < n; i++) {
            uint32_t want = swap ? CASES[i].swapped_bit : CASES[i].bit;
            CHECK(controller_map_button_bit(CASES[i].code, swap != 0) == want);

            /* alone: press sets exactly this bit, release clears it */
            apply(&m, EV_KEY, CASES[i].code, 1);
            CHECK(state(&m).buttons == want);
            apply(&m, EV_KEY, CASES[i].code, 2); /* auto-repeat still pressed */
            CHECK(state(&m).buttons == want);
            apply(&m, EV_KEY, CASES[i].code, 0);
            CHECK(state(&m).buttons == 0);
            all |= want;
        }
        /* all at once: every bit, distinct */
        for (size_t i = 0; i < n; i++) {
            apply(&m, EV_KEY, CASES[i].code, 1);
        }
        CHECK(all == 0x3FF && state(&m).buttons == 0x3FF);
    }

    /* unmapped keys do nothing */
    controller_map_t m;
    fresh(&m, false);
    apply(&m, EV_KEY, BTN_MODE, 1);
    apply(&m, EV_KEY, BTN_THUMBL, 1);
    apply(&m, EV_KEY, KEY_A, 1);
    CHECK(state(&m).buttons == 0);
    CHECK(controller_map_button_bit(BTN_MODE, false) == 0);
}

static void test_syn_dropped(void)
{
    controller_map_t m;
    setup_xpad(&m, false);
    apply(&m, EV_KEY, BTN_SOUTH, 1);
    apply(&m, EV_ABS, ABS_X, XPAD_MAX);

    /* after SYN_DROPPED everything up to the next SYN_REPORT is ignored */
    apply(&m, EV_SYN, SYN_DROPPED, 0);
    apply(&m, EV_KEY, BTN_EAST, 1);
    apply(&m, EV_ABS, ABS_X, XPAD_MIN);
    apply(&m, EV_SYN, SYN_DROPPED, 0);
    CHECK(state(&m).buttons == CTRL_BTN_SOUTH);
    CHECK(state(&m).left_x == 1.0f);

    struct input_event report = ev(EV_SYN, SYN_REPORT, 0);
    CHECK(controller_map_apply(&m, &report) == CONTROLLER_MAP_RESYNC);
    CHECK(!m.dropping);

    /* the caller reads the full state: EAST and NORTH held, stick down-left, L2 half pressed */
    unsigned long keys[CONTROLLER_BIT_LONGS(KEY_CNT)] = { 0 };
    int32_t abs_values[ABS_CNT] = { 0 };
    set_bit(keys, BTN_EAST);
    set_bit(keys, BTN_NORTH);
    set_bit(keys, BTN_MODE); /* unmapped */
    abs_values[ABS_X] = XPAD_MIN;
    abs_values[ABS_Y] = XPAD_MAX;
    abs_values[ABS_Z] = 200;
    abs_values[ABS_HAT0X] = 1; /* not present, ignored */
    controller_map_resync(&m, keys, abs_values);
    controller_to_behaviour_t s = state(&m);
    CHECK(s.buttons == (CTRL_BTN_EAST | CTRL_BTN_NORTH | CTRL_BTN_L2));
    CHECK(s.left_x == -1.0f && s.left_y == -1.0f);
    CHECK(s.right_x == 0.0f);

    /* back to normal: events apply again */
    apply(&m, EV_KEY, BTN_EAST, 0);
    CHECK(state(&m).buttons == (CTRL_BTN_NORTH | CTRL_BTN_L2));

    /* resync honours the swap */
    setup_xpad(&m, true);
    controller_map_resync(&m, keys, abs_values);
    CHECK((state(&m).buttons & (CTRL_BTN_NORTH | CTRL_BTN_WEST)) == CTRL_BTN_WEST);
}

static void test_is_gamepad(void)
{
    unsigned long ev_bits[CONTROLLER_BIT_LONGS(EV_CNT)] = { 0 };
    unsigned long abs_bits[CONTROLLER_BIT_LONGS(ABS_CNT)] = { 0 };
    unsigned long key_bits[CONTROLLER_BIT_LONGS(KEY_CNT)] = { 0 };

    CHECK(!controller_map_is_gamepad(ev_bits, abs_bits, key_bits));
    set_bit(ev_bits, EV_ABS);
    set_bit(ev_bits, EV_KEY);
    set_bit(abs_bits, ABS_X);
    set_bit(abs_bits, ABS_Y);
    CHECK(!controller_map_is_gamepad(ev_bits, abs_bits, key_bits)); /* e.g. a touchpad or motion sensor */
    set_bit(key_bits, BTN_SOUTH);
    CHECK(controller_map_is_gamepad(ev_bits, abs_bits, key_bits));
    CHECK(controller_map_test_bit(key_bits, BTN_SOUTH) && !controller_map_test_bit(key_bits, BTN_EAST));

    /* keyboard: keys but no axes */
    unsigned long kb_ev[CONTROLLER_BIT_LONGS(EV_CNT)] = { 0 };
    unsigned long kb_abs[CONTROLLER_BIT_LONGS(ABS_CNT)] = { 0 };
    unsigned long kb_keys[CONTROLLER_BIT_LONGS(KEY_CNT)] = { 0 };
    set_bit(kb_ev, EV_KEY);
    set_bit(kb_keys, KEY_A);
    CHECK(!controller_map_is_gamepad(kb_ev, kb_abs, kb_keys));
}

static void write_events(int fd, const struct input_event *events, size_t n)
{
    CHECK(write(fd, events, n * sizeof(events[0])) == (ssize_t)(n * sizeof(events[0])));
}

/* The real read loop, fed through a pipe instead of /dev/input. */
static void test_read_loop_pipe(void)
{
    int fds[2];
    CHECK(pipe(fds) == 0);
    CHECK(fcntl(fds[0], F_SETFL, O_NONBLOCK) == 0);

    controller_map_t m;
    setup_xpad(&m, false);
    controller_reader_t r;
    controller_reader_init(&r, fds[0], false);

    /* nothing written yet: still connected, nothing changes */
    CHECK(controller_evdev_read(&r, &m) == 0);
    CHECK(state(&m).buttons == 0);

    const struct input_event batch1[] = {
        ev(EV_ABS, ABS_X, XPAD_MAX),  ev(EV_ABS, ABS_Y, XPAD_MIN), ev(EV_KEY, BTN_SOUTH, 1),
        ev(EV_ABS, ABS_RZ, 1023),     ev(EV_SYN, SYN_REPORT, 0),
    };
    write_events(fds[1], batch1, sizeof(batch1) / sizeof(batch1[0]));
    CHECK(controller_evdev_read(&r, &m) == 0);
    controller_to_behaviour_t s = state(&m);
    CHECK(s.left_x == 1.0f && s.left_y == 1.0f);
    CHECK(s.buttons == (CTRL_BTN_SOUTH | CTRL_BTN_R2));

    /* more events than one read() batch */
    for (int i = 0; i < 3 * CONTROLLER_READ_BATCH; i++) {
        struct input_event e = ev(EV_ABS, ABS_RX, i % 2 ? XPAD_MAX : XPAD_MIN);
        write_events(fds[1], &e, 1);
    }
    struct input_event last = ev(EV_ABS, ABS_RX, -16384);
    write_events(fds[1], &last, 1);
    CHECK(controller_evdev_read(&r, &m) == 0);
    CHECK(near(state(&m).right_x, -0.5f));

    /* an event split across two reads */
    struct input_event split = ev(EV_KEY, BTN_START, 1);
    const unsigned char *bytes = (const unsigned char *)&split;
    size_t half = sizeof(split) / 2;
    CHECK(write(fds[1], bytes, half) == (ssize_t)half);
    CHECK(controller_evdev_read(&r, &m) == 0);
    CHECK((state(&m).buttons & CTRL_BTN_START) == 0);
    CHECK(write(fds[1], bytes + half, sizeof(split) - half) == (ssize_t)(sizeof(split) - half));
    CHECK(controller_evdev_read(&r, &m) == 0);
    CHECK((state(&m).buttons & CTRL_BTN_START) != 0);

    /* the writer going away (like the device being unplugged) reads as "gone" */
    close(fds[1]);
    CHECK(controller_evdev_read(&r, &m) == -1);
    close(fds[0]);

    /* SYN_DROPPED: events up to the next SYN_REPORT are thrown away, then the
     * state is re-read with ioctls. Those fail on a pipe, which must count as
     * "gone" rather than keeping the stale pre-drop state. */
    CHECK(pipe(fds) == 0);
    CHECK(fcntl(fds[0], F_SETFL, O_NONBLOCK) == 0);
    setup_xpad(&m, false);
    controller_reader_init(&r, fds[0], false);
    const struct input_event batch2[] = {
        ev(EV_KEY, BTN_TL, 1),      ev(EV_SYN, SYN_REPORT, 0), ev(EV_SYN, SYN_DROPPED, 0),
        ev(EV_KEY, BTN_EAST, 1),    ev(EV_ABS, ABS_X, XPAD_MIN), ev(EV_SYN, SYN_REPORT, 0),
        ev(EV_KEY, BTN_SOUTH, 1),   ev(EV_SYN, SYN_REPORT, 0),
    };
    write_events(fds[1], batch2, sizeof(batch2) / sizeof(batch2[0]));
    CHECK(controller_evdev_read(&r, &m) == -1);
    s = state(&m);
    CHECK(s.buttons == CTRL_BTN_L1); /* nothing from the dropped window or after it */
    CHECK(s.left_x == 0.0f);
    close(fds[1]);
    close(fds[0]);
}

/* HID pads can report every axis as 0 (= full left/forward) until their first
 * input report: publish nothing pressed until a SYN_REPORT has arrived. */
static void test_first_report(void)
{
    controller_map_t m;
    controller_map_init(&m, false);
    controller_map_set_axis(&m, ABS_X, HID_MIN, HID_MAX, 0); /* placeholder 0 = full left */
    controller_map_set_axis(&m, ABS_Y, HID_MIN, HID_MAX, 0); /* = full forward */
    controller_map_set_axis(&m, ABS_GAS, 0, 1023, 0);
    CHECK(!m.got_report);

    /* the resync at open time doesn't count as a report */
    unsigned long keys[CONTROLLER_BIT_LONGS(KEY_CNT)] = { 0 };
    int32_t abs_values[ABS_CNT] = { 0 };
    set_bit(keys, BTN_SOUTH);
    controller_map_resync(&m, keys, abs_values);
    CHECK(!m.got_report);
    controller_to_behaviour_t s = state(&m);
    CHECK(s.left_x == 0.0f && s.left_y == 0.0f && s.right_x == 0.0f && s.right_y == 0.0f);
    CHECK(s.buttons == 0);

    /* events before the first SYN_REPORT are stored but not shown */
    apply(&m, EV_ABS, ABS_X, 32768);
    apply(&m, EV_ABS, ABS_Y, 32768);
    apply(&m, EV_ABS, ABS_GAS, 1023);
    CHECK(state(&m).buttons == 0);

    apply(&m, EV_SYN, SYN_REPORT, 0);
    CHECK(m.got_report);
    s = state(&m);
    CHECK(s.left_x == 0.0f && s.left_y == 0.0f);
    CHECK(s.buttons == (CTRL_BTN_SOUTH | CTRL_BTN_R2));
    apply(&m, EV_ABS, ABS_Y, HID_MIN);
    CHECK(state(&m).left_y == 1.0f);

    /* a SYN_DROPPED + resync later doesn't clear it */
    apply(&m, EV_SYN, SYN_DROPPED, 0);
    struct input_event report = ev(EV_SYN, SYN_REPORT, 0);
    CHECK(controller_map_apply(&m, &report) == CONTROLLER_MAP_RESYNC);
    abs_values[ABS_X] = HID_MAX;
    controller_map_resync(&m, keys, abs_values);
    CHECK(m.got_report);
    CHECK(state(&m).left_x == 1.0f);

    /* a new connection (init) starts over */
    controller_map_init(&m, false);
    CHECK(!m.got_report);
}

static void test_swap_choice(void)
{
    /* unset: automatic, on for Microsoft (Xbox) pads only */
    CHECK(controller_map_parse_swap(NULL) == CONTROLLER_SWAP_AUTO);
    CHECK(controller_map_parse_swap("") == CONTROLLER_SWAP_AUTO);
    CHECK(controller_map_swap_for(CONTROLLER_VENDOR_MICROSOFT, CONTROLLER_SWAP_AUTO));
    CHECK(controller_map_swap_for(0x045e, CONTROLLER_SWAP_AUTO));
    CHECK(!controller_map_swap_for(0x054c, CONTROLLER_SWAP_AUTO)); /* Sony */
    CHECK(!controller_map_swap_for(0, CONTROLLER_SWAP_AUTO));      /* unknown */

    /* "0" forces it off, even for an Xbox pad */
    CHECK(controller_map_parse_swap("0") == CONTROLLER_SWAP_OFF);
    CHECK(!controller_map_swap_for(CONTROLLER_VENDOR_MICROSOFT, CONTROLLER_SWAP_OFF));
    CHECK(!controller_map_swap_for(0x054c, CONTROLLER_SWAP_OFF));

    /* "1" (or anything else) forces it on, even for a PlayStation pad */
    CHECK(controller_map_parse_swap("1") == CONTROLLER_SWAP_ON);
    CHECK(controller_map_parse_swap("yes") == CONTROLLER_SWAP_ON);
    CHECK(controller_map_swap_for(0x054c, CONTROLLER_SWAP_ON));
    CHECK(controller_map_swap_for(CONTROLLER_VENDOR_MICROSOFT, CONTROLLER_SWAP_ON));

    /* auto on an Xbox pad: physical X (left) sends BTN_X = BTN_NORTH -> WEST,
     * physical Y (top) sends BTN_Y = BTN_WEST -> NORTH */
    controller_map_t m;
    fresh(&m, controller_map_swap_for(CONTROLLER_VENDOR_MICROSOFT, CONTROLLER_SWAP_AUTO));
    apply(&m, EV_KEY, BTN_X, 1);
    CHECK(state(&m).buttons == CTRL_BTN_WEST);
    apply(&m, EV_KEY, BTN_X, 0);
    apply(&m, EV_KEY, BTN_Y, 1);
    CHECK(state(&m).buttons == CTRL_BTN_NORTH);

    /* auto on a PlayStation pad (hid-playstation is positional): no swap */
    fresh(&m, controller_map_swap_for(0x054c, CONTROLLER_SWAP_AUTO));
    apply(&m, EV_KEY, BTN_NORTH, 1); /* Triangle */
    CHECK(state(&m).buttons == CTRL_BTN_NORTH);
}

static void test_open_errors(void)
{
    controller_map_t m;
    char name[64];

    errno = 0;
    CHECK(controller_evdev_open("/nonexistent/event0", &m, CONTROLLER_SWAP_AUTO, false, name,
                                sizeof(name)) == -1);
    CHECK(errno == ENOENT);

    /* opens fine but isn't an input device */
    errno = 0;
    CHECK(controller_evdev_open("/dev/null", &m, CONTROLLER_SWAP_AUTO, false, name,
                                sizeof(name)) == -1);
    CHECK(errno == ENOTTY);
}

/* No controller: the module still publishes connected = false at ~50 Hz. */
static void test_module_heartbeat(const char *device)
{
    CHECK(setenv("CONTROLLER_DEVICE", device, 1) == 0);

    mailbox_t mb;
    CHECK(mailbox_init(&mb, sizeof(controller_to_behaviour_t)) == 0);
    const controller_io_t io = { .behaviour_out = &mb };
    CHECK(controller_init(&io) == 0);
    CHECK(controller_start() == 0);

    uint32_t seq = 0;
    for (int i = 0; i < 10; i++) {
        time_sleep_ms(50);
        controller_to_behaviour_t msg;
        memset(&msg, 0xAB, sizeof(msg));
        uint64_t ts = 0;
        CHECK(mailbox_read_latest(&mb, &msg, &seq, &ts));
        uint64_t now = time_now_ns();
        CHECK(!msg.connected);
        CHECK(msg.left_x == 0.0f && msg.left_y == 0.0f && msg.right_x == 0.0f &&
              msg.right_y == 0.0f && msg.buttons == 0);
        CHECK(now - ts < 100 * NS_PER_MS); /* well under Behaviour's 250 ms limit */
        CHECK(msg.timestamp_ns != 0 && now - msg.timestamp_ns < 100 * NS_PER_MS);
    }
    /* 500 ms at 50 Hz is 25 publishes */
    CHECK(seq >= 18 && seq <= 32);

    uint64_t t0 = time_now_ns();
    controller_stop();
    CHECK(time_now_ns() - t0 < 200 * NS_PER_MS); /* stops promptly */
    controller_cleanup();
    mailbox_destroy(&mb);
    CHECK(unsetenv("CONTROLLER_DEVICE") == 0);
}

int main(void)
{
    test_stick_ranges();
    test_triggers_pressed();
    test_sticks_and_y_flip();
    test_trigger_axes();
    test_buttons();
    test_syn_dropped();
    test_is_gamepad();
    test_first_report();
    test_swap_choice();
    test_read_loop_pipe();
    test_open_errors();
    test_module_heartbeat("/nonexistent/event0");
    test_module_heartbeat("/dev/null");
    printf("test_controller_map: all passed\n");
    return 0;
}

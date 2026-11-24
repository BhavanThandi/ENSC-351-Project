/*
 * test_behaviour_logic.c - every Behaviour rule, without threads or mailboxes.
 *
 * Each test builds the inputs Behaviour would read (with publish times), steps the
 * logic at 50 Hz on a made-up clock, and checks the command sent to Balance.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "behaviour/behaviour_config.h"
#include "behaviour/behaviour_logic.h"
#include "common/time_util.h"
#include "test_util.h"

#define DT (1.0f / BEHAVIOUR_RATE_HZ)
#define DT_NS ((uint64_t)(NS_PER_SEC / BEHAVIOUR_RATE_HZ))

typedef struct {
    behaviour_logic_t logic;
    behaviour_inputs_t in;
    behaviour_to_balance_t out;
    /* what the fake modules are currently "publishing" (0 = silent) */
    bool vision_on, balance_on, web_on, controller_on;
} rig_t;

/* Everything alive: Balance upright, webpage in STOP, no target, controller connected. */
static void rig_init(rig_t *r)
{
    memset(r, 0, sizeof(*r));
    behaviour_logic_init(&r->logic);
    r->in.now_ns = 1000 * NS_PER_SEC;
    r->vision_on = r->balance_on = r->web_on = r->controller_on = true;
    r->in.web.mode = WEB_MODE_STOP;
    r->in.web.set_distance_m = 1.5f;
    r->in.controller.connected = true;
}

/* Advance one tick: live modules republish (fresh timestamps), then Behaviour steps. */
static void tick(rig_t *r)
{
    r->in.now_ns += DT_NS;
    if (r->vision_on) {
        r->in.vision_ts = r->in.now_ns;
    }
    if (r->balance_on) {
        r->in.balance_ts = r->in.now_ns;
    }
    if (r->web_on) {
        r->in.web_ts = r->in.now_ns;
    }
    if (r->controller_on) {
        r->in.controller_ts = r->in.now_ns;
    }
    behaviour_logic_step(&r->logic, &r->in, DT, &r->out);
    r->in.voice_new = false; /* voice is an event: only seen once */
}

static void run_s(rig_t *r, float seconds)
{
    int n = (int)lroundf(seconds * BEHAVIOUR_RATE_HZ);
    for (int i = 0; i < n; i++) {
        tick(r);
    }
}

static void see_target(rig_t *r, float offset_x, float offset_y, float distance)
{
    r->in.vision.target_id = 1;
    r->in.vision.target_detected = true;
    r->in.vision.offset_x = offset_x;
    r->in.vision.offset_y = offset_y;
    r->in.vision.distance_m = distance;
}

static void lose_target(rig_t *r)
{
    r->in.vision.target_detected = false;
}

static void say(rig_t *r, voice_command_t cmd, float confidence)
{
    r->in.voice_new = true;
    r->in.voice.command = cmd;
    r->in.voice.confidence = confidence;
    r->in.voice.timestamp_ns = r->in.now_ns;
}

static bool stopped_balancing(const rig_t *r)
{
    return r->logic.mode == BMODE_STOP && r->out.enable && r->out.forward_speed_mps == 0.0f &&
           r->out.turn_rate_dps == 0.0f;
}

static void test_startup_balances_in_place(void)
{
    rig_t r;
    rig_init(&r);
    r.vision_on = r.web_on = r.controller_on = false; /* only Balance running */
    run_s(&r, 0.5f);
    CHECK(stopped_balancing(&r)); /* STOP keeps enable = true: never falls over */
    CHECK(r.out.timestamp_ns == r.in.now_ns);
    printf("startup: %s (%s), enable=%d\n", behaviour_mode_name(r.logic.mode), r.logic.reason,
           r.out.enable);
}

static void test_follow(void)
{
    rig_t r;
    rig_init(&r);
    r.in.web.mode = WEB_MODE_FOLLOW;

    see_target(&r, 0.0f, 0.0f, 3.0f); /* far, centred */
    run_s(&r, 1.0f);
    CHECK(r.logic.mode == BMODE_FOLLOW && r.out.enable);
    CHECK(r.out.forward_speed_mps > 0.3f && r.out.forward_speed_mps <= FOLLOW_MAX_FWD_MPS);
    CHECK(r.out.turn_rate_dps == 0.0f);
    printf("follow far: speed %+.2f turn %+.1f\n", r.out.forward_speed_mps, r.out.turn_rate_dps);

    see_target(&r, 0.5f, 0.0f, 1.5f); /* at the set distance, to the right */
    run_s(&r, 1.0f);
    CHECK(r.out.forward_speed_mps == 0.0f);
    CHECK(fabsf(r.out.turn_rate_dps - (-0.5f * FOLLOW_TURN_KP)) < 0.01f); /* right = negative */

    see_target(&r, -0.5f, 0.0f, 1.6f); /* left, inside the distance deadband */
    run_s(&r, 1.0f);
    CHECK(r.out.forward_speed_mps == 0.0f);
    CHECK(r.out.turn_rate_dps > 0.0f);

    see_target(&r, 0.0f, 0.0f, 0.8f); /* too close: back away, but slowly */
    run_s(&r, 0.5f);
    CHECK(r.out.forward_speed_mps < 0.0f && r.out.forward_speed_mps >= -FOLLOW_MAX_BACK_MPS);
    printf("follow too close: speed %+.2f\n", r.out.forward_speed_mps);

    /* target above centre: camera pitches up, and stays within its limits */
    float before = r.out.camera_pitch_deg;
    see_target(&r, 0.0f, 0.5f, 1.5f);
    run_s(&r, 1.0f);
    CHECK(r.out.camera_pitch_deg > before + 5.0f);
    run_s(&r, 10.0f);
    CHECK(r.out.camera_pitch_deg <= CAMERA_MAX_DEG);
}

static void test_follow_distance_setting(void)
{
    rig_t r;
    rig_init(&r);
    r.in.web.mode = WEB_MODE_FOLLOW;
    r.in.web.set_distance_m = 2.5f;
    see_target(&r, 0.0f, 0.0f, 2.5f);
    run_s(&r, 0.5f);
    CHECK(r.out.forward_speed_mps == 0.0f); /* at the chosen distance */
    r.in.web.set_distance_m = NAN;          /* nonsense from the page: default distance */
    run_s(&r, 0.5f);
    CHECK(r.out.forward_speed_mps > 0.0f);
}

static void test_turn_is_rate_limited(void)
{
    rig_t r;
    rig_init(&r);
    r.in.web.mode = WEB_MODE_FOLLOW;
    see_target(&r, 0.0f, 0.0f, 1.5f);
    run_s(&r, 0.5f);
    see_target(&r, 1.0f, 0.0f, 1.5f); /* target jumps to the edge */
    tick(&r);
    CHECK(fabsf(r.out.turn_rate_dps) <= TURN_ACCEL_DPS2 * DT + 1e-3f);
    run_s(&r, 1.0f);
    CHECK(fabsf(r.out.turn_rate_dps + FOLLOW_MAX_TURN_DPS) < 0.01f);
}

static void test_search_then_wait_then_resume(void)
{
    rig_t r;
    rig_init(&r);
    r.in.web.mode = WEB_MODE_FOLLOW;
    see_target(&r, 0.6f, 0.0f, 2.0f); /* last seen on the right */
    run_s(&r, 1.0f);
    lose_target(&r);
    run_s(&r, 1.0f);
    CHECK(r.logic.mode == BMODE_SEARCH);
    CHECK(fabsf(r.out.turn_rate_dps + SEARCH_TURN_DPS) < 0.01f); /* turning right, toward it */
    CHECK(r.out.forward_speed_mps == 0.0f && r.out.enable);
    printf("search: turn %+.1f (%s)\n", r.out.turn_rate_dps, r.logic.reason);

    run_s(&r, SEARCH_TIME_S);
    CHECK(r.logic.mode == BMODE_SEARCH);
    CHECK(r.out.turn_rate_dps == 0.0f && r.out.forward_speed_mps == 0.0f); /* waiting in place */

    see_target(&r, -0.2f, 0.0f, 2.0f); /* walks back into view */
    run_s(&r, 0.5f);
    CHECK(r.logic.mode == BMODE_FOLLOW);
}

static void test_stale_vision_counts_as_lost(void)
{
    rig_t r;
    rig_init(&r);
    r.in.web.mode = WEB_MODE_FOLLOW;
    see_target(&r, 0.0f, 0.0f, 3.0f);
    run_s(&r, 0.5f);
    r.vision_on = false; /* Vision hangs with a "detected" message as its last word */
    run_s(&r, VISION_STALE_S + 0.1f);
    CHECK(r.logic.mode == BMODE_SEARCH);
    CHECK(r.out.forward_speed_mps == 0.0f);
}

static void test_voice(void)
{
    rig_t r;
    rig_init(&r);
    r.in.web.mode = WEB_MODE_FOLLOW;
    see_target(&r, 0.0f, 0.0f, 3.0f);
    run_s(&r, 0.5f);

    say(&r, VOICE_CMD_STOP, 0.1f); /* stop is obeyed even when unsure */
    run_s(&r, 0.5f);
    CHECK(stopped_balancing(&r));
    run_s(&r, 2.0f);
    CHECK(stopped_balancing(&r)); /* latched, although the page still says Follow */

    say(&r, VOICE_CMD_FOLLOW, 0.2f); /* unsure "follow me" is ignored */
    run_s(&r, 0.2f);
    CHECK(stopped_balancing(&r));
    say(&r, VOICE_CMD_FOLLOW, 0.9f);
    run_s(&r, 0.2f);
    CHECK(r.logic.mode == BMODE_FOLLOW);

    say(&r, VOICE_CMD_STAY, 0.3f); /* unsure "stay" is ignored */
    run_s(&r, 0.2f);
    CHECK(r.logic.mode == BMODE_FOLLOW);
    say(&r, VOICE_CMD_STAY, 0.8f);
    run_s(&r, 0.2f);
    CHECK(stopped_balancing(&r));

    /* pressing Stop then Follow on the page also clears the latch */
    r.in.web.mode = WEB_MODE_STOP;
    run_s(&r, 0.2f);
    r.in.web.mode = WEB_MODE_FOLLOW;
    run_s(&r, 0.2f);
    CHECK(r.logic.mode == BMODE_FOLLOW);

    /* an old voice message (heard 5 s ago) is ignored */
    say(&r, VOICE_CMD_STAY, 0.9f);
    r.in.voice.timestamp_ns = r.in.now_ns - 5 * NS_PER_SEC;
    run_s(&r, 0.2f);
    CHECK(r.logic.mode == BMODE_FOLLOW);
}

static void test_controller_override(void)
{
    rig_t r;
    rig_init(&r);
    r.in.web.mode = WEB_MODE_FOLLOW;
    see_target(&r, 0.0f, 0.0f, 3.0f);
    run_s(&r, 0.5f);

    r.in.controller.left_y = 1.0f;  /* full forward */
    r.in.controller.left_x = 0.55f; /* half right */
    run_s(&r, 1.0f);
    CHECK(r.logic.mode == BMODE_MANUAL);
    CHECK(fabsf(r.out.forward_speed_mps - MANUAL_MAX_SPEED_MPS) < 1e-4f);
    CHECK(fabsf(r.out.turn_rate_dps + 0.5f * MANUAL_MAX_TURN_DPS) < 0.01f); /* right = negative */

    r.in.controller.left_y = 0.05f; /* let go (inside the deadzone) */
    r.in.controller.left_x = 0.0f;
    run_s(&r, MANUAL_HOLD_S * 0.5f);
    CHECK(r.logic.mode == BMODE_MANUAL); /* still holding */
    CHECK(r.out.forward_speed_mps == 0.0f);
    run_s(&r, MANUAL_HOLD_S);
    CHECK(r.logic.mode == BMODE_FOLLOW); /* back to following */

    /* the controller also drives with the page in Stop (no browser needed) */
    r.in.web.mode = WEB_MODE_STOP;
    r.in.controller.left_y = -1.0f;
    run_s(&r, 0.5f);
    CHECK(r.logic.mode == BMODE_MANUAL && r.out.forward_speed_mps < 0.0f);
}

/* Web keeps publishing Stop while nobody is on the page; that must not undo a
 * voice stop or a fall while someone drives with the controller. */
static void test_latches_hold_against_controller(void)
{
    rig_t r;
    rig_init(&r); /* page on Stop the whole time */
    r.in.controller.left_y = 1.0f;
    run_s(&r, 0.5f);
    CHECK(r.logic.mode == BMODE_MANUAL);

    say(&r, VOICE_CMD_STOP, 0.9f);
    run_s(&r, 2.0f);
    CHECK(stopped_balancing(&r)); /* stick still held, but stopped */

    r.in.controller.buttons = CTRL_BTN_START; /* re-arm */
    run_s(&r, 0.1f);
    r.in.controller.buttons = 0;
    run_s(&r, 0.2f);
    CHECK(r.logic.mode == BMODE_MANUAL && r.out.forward_speed_mps > 0.0f);

    r.in.balance.fallen = true; /* falls over while driving */
    run_s(&r, 0.3f);
    r.in.balance.fallen = false; /* stood back up, stick still held */
    run_s(&r, 2.0f);
    CHECK(stopped_balancing(&r));
    CHECK(strcmp(r.logic.reason, "fallen") == 0);

    say(&r, VOICE_CMD_FOLLOW, 0.9f); /* "follow me" also clears it */
    run_s(&r, 0.2f);
    CHECK(r.logic.mode == BMODE_MANUAL);
}

static void test_web_manual_needs_controller(void)
{
    rig_t r;
    rig_init(&r);
    r.in.web.mode = WEB_MODE_MANUAL;
    run_s(&r, 0.5f);
    CHECK(r.logic.mode == BMODE_MANUAL && r.out.forward_speed_mps == 0.0f); /* sticks centred */

    r.in.controller.left_y = 0.8f;
    r.controller_on = false; /* controller goes silent while a stick is held */
    run_s(&r, CONTROLLER_STALE_S + 0.1f);
    CHECK(stopped_balancing(&r));

    r.controller_on = true;
    r.in.controller.connected = false;
    run_s(&r, 0.2f);
    CHECK(stopped_balancing(&r));
}

static void test_kill_button(void)
{
    rig_t r;
    rig_init(&r);
    r.in.controller.buttons = CTRL_BTN_EAST;
    run_s(&r, 0.1f);
    r.in.controller.buttons = 0;
    run_s(&r, 1.0f);
    CHECK(r.logic.mode == BMODE_KILLED && !r.out.enable); /* stays killed after release */

    r.in.web.mode = WEB_MODE_FOLLOW;
    see_target(&r, 0.0f, 0.0f, 3.0f);
    r.in.controller.left_y = 1.0f;
    run_s(&r, 0.5f);
    CHECK(r.logic.mode == BMODE_KILLED && !r.out.enable); /* nothing overrides a kill */

    r.in.controller.left_y = 0.0f;
    r.in.controller.buttons = CTRL_BTN_START;
    run_s(&r, 0.1f);
    r.in.controller.buttons = 0;
    run_s(&r, 0.2f);
    CHECK(r.logic.mode == BMODE_MANUAL && r.out.enable); /* re-armed; stick just let go */
    run_s(&r, MANUAL_HOLD_S);
    CHECK(r.logic.mode == BMODE_FOLLOW && r.out.enable);
}

static void test_fall_latches_stop(void)
{
    rig_t r;
    rig_init(&r);
    r.in.web.mode = WEB_MODE_FOLLOW;
    see_target(&r, 0.0f, 0.0f, 3.0f);
    run_s(&r, 0.5f);
    r.in.balance.fallen = true;
    run_s(&r, 0.5f);
    CHECK(stopped_balancing(&r)); /* enable stays true so Balance can recover */
    r.in.balance.fallen = false;   /* stood back up */
    run_s(&r, 2.0f);
    CHECK(stopped_balancing(&r)); /* doesn't drive off on its own */
    CHECK(strcmp(r.logic.reason, "fallen") == 0);

    r.in.controller.buttons = CTRL_BTN_START; /* START re-arms */
    run_s(&r, 0.1f);
    r.in.controller.buttons = 0;
    run_s(&r, 0.2f);
    CHECK(r.logic.mode == BMODE_FOLLOW);
}

static void test_silent_inputs_stop(void)
{
    rig_t r;
    rig_init(&r);
    r.in.web.mode = WEB_MODE_FOLLOW;
    see_target(&r, 0.0f, 0.0f, 3.0f);
    run_s(&r, 0.5f);

    r.web_on = false; /* webpage dies while in Follow */
    run_s(&r, WEB_STALE_S + 0.1f);
    CHECK(stopped_balancing(&r));
    r.web_on = true;
    run_s(&r, 0.2f);
    CHECK(r.logic.mode == BMODE_FOLLOW); /* the page coming back resumes (Web itself resets
                                          * its mode to Stop if the browser really left) */

    r.balance_on = false; /* Balance dies */
    run_s(&r, BALANCE_STALE_S + 0.1f);
    CHECK(stopped_balancing(&r));
}

static void test_garbage_vision_is_ignored(void)
{
    rig_t r;
    rig_init(&r);
    r.in.web.mode = WEB_MODE_FOLLOW;
    see_target(&r, NAN, 0.0f, 2.0f);
    run_s(&r, 0.5f);
    CHECK(r.logic.mode == BMODE_SEARCH && r.out.forward_speed_mps == 0.0f);
    see_target(&r, 0.0f, 0.0f, INFINITY);
    run_s(&r, 0.5f);
    CHECK(r.logic.mode == BMODE_SEARCH && isfinite(r.out.turn_rate_dps));
}

int main(void)
{
    test_startup_balances_in_place();
    test_follow();
    test_follow_distance_setting();
    test_turn_is_rate_limited();
    test_search_then_wait_then_resume();
    test_stale_vision_counts_as_lost();
    test_voice();
    test_controller_override();
    test_latches_hold_against_controller();
    test_web_manual_needs_controller();
    test_kill_button();
    test_fall_latches_stop();
    test_silent_inputs_stop();
    test_garbage_vision_is_ignored();
    printf("test_behaviour_logic: all passed\n");
    return 0;
}

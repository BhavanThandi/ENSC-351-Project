#include "behaviour/behaviour_logic.h"

#include <math.h>
#include <string.h>

#include "behaviour/behaviour_config.h"
#include "common/time_util.h"

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/* Inside the deadzone -> 0; outside, rescaled so the output still starts at 0 and reaches 1. */
static float stick(float v)
{
    if (!isfinite(v) || fabsf(v) <= JOYSTICK_DEADZONE) {
        return 0.0f;
    }
    float mag = (fabsf(v) - JOYSTICK_DEADZONE) / (1.0f - JOYSTICK_DEADZONE);
    return copysignf(clampf(mag, 0.0f, 1.0f), v);
}

static float seconds_since(uint64_t then_ns, uint64_t now_ns)
{
    return now_ns > then_ns ? (float)(now_ns - then_ns) / (float)NS_PER_SEC : 0.0f;
}

/* Received, and not older than max_age_s. */
static bool fresh(uint64_t ts_ns, uint64_t now_ns, float max_age_s)
{
    return ts_ns != 0 && seconds_since(ts_ns, now_ns) <= max_age_s;
}

static float follow_distance(float set_m)
{
    if (!isfinite(set_m) || set_m <= 0.0f) {
        return FOLLOW_DEFAULT_DISTANCE_M;
    }
    return clampf(set_m, FOLLOW_MIN_DISTANCE_M, FOLLOW_MAX_DISTANCE_M);
}

void behaviour_logic_init(behaviour_logic_t *b)
{
    memset(b, 0, sizeof(*b));
    b->mode = BMODE_STOP;
    b->reason = "starting";
    b->latch_reason = "stop latched";
}

const char *behaviour_mode_name(behaviour_mode_t mode)
{
    switch (mode) {
    case BMODE_STOP:
        return "STOP";
    case BMODE_FOLLOW:
        return "FOLLOW";
    case BMODE_SEARCH:
        return "SEARCH";
    case BMODE_MANUAL:
        return "MANUAL";
    case BMODE_KILLED:
        return "KILLED";
    }
    return "?";
}

/* Latches: kill button, START, voice commands, falls, webpage Stop. Clearing
 * happens first, so a stop heard in the same tick wins. */
static void update_latches(behaviour_logic_t *b, const behaviour_inputs_t *in, bool ctrl_ok,
                           bool web_ok, bool balance_ok)
{
    uint32_t buttons = ctrl_ok ? in->controller.buttons : 0;
    uint32_t pressed = buttons & ~b->prev_buttons;
    b->prev_buttons = buttons;

    if (pressed & CTRL_BTN_EAST) {
        b->killed = true;
    }
    if (pressed & CTRL_BTN_START) {
        b->killed = false;
        b->stop_latched = false;
    }

    /* The webpage switching to Stop clears a latched stop (press Stop, then Follow
     * resumes). Only the change counts: Web keeps publishing Stop while nobody is
     * connected, and that must not undo a voice stop while someone drives with the
     * controller. */
    if (web_ok) {
        if (in->web.mode == WEB_MODE_STOP && b->prev_web_mode != WEB_MODE_STOP) {
            b->stop_latched = false;
        }
        b->prev_web_mode = in->web.mode;
    }

    if (in->voice_new && (in->voice.timestamp_ns == 0 ||
                          seconds_since(in->voice.timestamp_ns, in->now_ns) <= VOICE_MAX_AGE_S)) {
        bool confident = in->voice.confidence >= VOICE_MIN_CONFIDENCE;
        if (in->voice.command == VOICE_CMD_STOP) {
            b->stop_latched = true; /* "stop" is always obeyed */
            b->latch_reason = "voice stop";
        } else if (in->voice.command == VOICE_CMD_STAY && confident) {
            b->stop_latched = true;
            b->latch_reason = "voice stay";
        } else if (in->voice.command == VOICE_CMD_FOLLOW && confident) {
            b->stop_latched = false;
        }
    }

    /* A fall latches a stop, so a robot that is stood back up only balances in place. */
    if (balance_ok && in->balance.fallen) {
        b->stop_latched = true;
        b->latch_reason = "fallen";
    }
}

void behaviour_logic_step(behaviour_logic_t *b, const behaviour_inputs_t *in, float dt,
                          behaviour_to_balance_t *out)
{
    const uint64_t now = in->now_ns;
    const bool web_ok = fresh(in->web_ts, now, WEB_STALE_S);
    const web_mode_t web_mode = web_ok ? in->web.mode : WEB_MODE_STOP;
    const bool balance_ok = fresh(in->balance_ts, now, BALANCE_STALE_S);
    const bool ctrl_ok = in->controller.connected && fresh(in->controller_ts, now, CONTROLLER_STALE_S);
    const vision_to_behaviour_t *v = &in->vision;
    const bool target = fresh(in->vision_ts, now, VISION_STALE_S) && v->target_detected &&
                        isfinite(v->offset_x) && isfinite(v->offset_y) && isfinite(v->distance_m) &&
                        v->distance_m > 0.0f;

    update_latches(b, in, ctrl_ok, web_ok, balance_ok);

    /* Remember where the target was, for SEARCH. Forget it when not following. */
    if (web_mode != WEB_MODE_FOLLOW) {
        b->target_seen = false;
        b->lost_since_ns = 0;
    } else if (target) {
        b->last_seen_offset_x = v->offset_x;
        b->target_seen = true;
        b->lost_since_ns = 0;
    } else if (b->target_seen && b->lost_since_ns == 0) {
        b->lost_since_ns = now;
    }

    /* Controller override: any left-stick movement takes over until the sticks have
     * been let go for MANUAL_HOLD_S. */
    bool sticks = ctrl_ok && (stick(in->controller.left_x) != 0.0f || stick(in->controller.left_y) != 0.0f);
    if (sticks) {
        b->override_active = true;
        b->sticks_idle_since_ns = 0;
    } else if (b->override_active) {
        if (!ctrl_ok) {
            b->override_active = false;
        } else if (b->sticks_idle_since_ns == 0) {
            b->sticks_idle_since_ns = now;
        } else if (seconds_since(b->sticks_idle_since_ns, now) >= MANUAL_HOLD_S) {
            b->override_active = false;
        }
    }

    /* Pick the mode, most important rule first. */
    behaviour_mode_t mode;
    const char *reason;
    if (b->killed) {
        mode = BMODE_KILLED;
        reason = "kill button (START re-arms)";
    } else if (!balance_ok) {
        mode = BMODE_STOP;
        reason = "Balance silent";
    } else if (b->stop_latched) {
        mode = BMODE_STOP;
        reason = b->latch_reason;
    } else if (web_mode == WEB_MODE_MANUAL) {
        mode = ctrl_ok ? BMODE_MANUAL : BMODE_STOP;
        reason = ctrl_ok ? "webpage manual" : "manual but no controller";
    } else if (b->override_active) {
        mode = BMODE_MANUAL;
        reason = "controller override";
    } else if (web_mode == WEB_MODE_FOLLOW) {
        mode = target ? BMODE_FOLLOW : BMODE_SEARCH;
        reason = target ? "target visible" : "target lost";
    } else {
        mode = BMODE_STOP;
        reason = web_ok ? "webpage stop" : "no webpage";
    }

    float speed = 0.0f, want_turn = 0.0f;
    switch (mode) {
    case BMODE_FOLLOW: {
        float err = v->distance_m - follow_distance(in->web.set_distance_m);
        if (fabsf(err) > FOLLOW_DISTANCE_DEADBAND_M) {
            speed = FOLLOW_SPEED_KP * (err - copysignf(FOLLOW_DISTANCE_DEADBAND_M, err));
            speed = clampf(speed, -FOLLOW_MAX_BACK_MPS, FOLLOW_MAX_FWD_MPS);
        }
        if (fabsf(v->offset_x) > FOLLOW_TURN_DEADBAND) {
            /* target to the right (+x) -> turn right (- turn) */
            want_turn = clampf(-FOLLOW_TURN_KP * v->offset_x, -FOLLOW_MAX_TURN_DPS, FOLLOW_MAX_TURN_DPS);
        }
        /* target above centre (+y) -> pitch the camera up */
        b->camera_pitch_deg += CAMERA_TRACK_DPS * clampf(v->offset_y, -1.0f, 1.0f) * dt;
        break;
    }
    case BMODE_SEARCH:
        if (b->target_seen && seconds_since(b->lost_since_ns, now) < SEARCH_TIME_S) {
            want_turn = b->last_seen_offset_x >= 0.0f ? -SEARCH_TURN_DPS : SEARCH_TURN_DPS;
            reason = "searching where the target was last seen";
        } else {
            reason = "waiting for the target";
        }
        break;
    case BMODE_MANUAL:
        speed = stick(in->controller.left_y) * MANUAL_MAX_SPEED_MPS;
        want_turn = -stick(in->controller.left_x) * MANUAL_MAX_TURN_DPS; /* stick right -> turn right */
        b->camera_pitch_deg += stick(in->controller.right_y) * CAMERA_STICK_DPS * dt;
        break;
    case BMODE_STOP:
    case BMODE_KILLED:
        break;
    }

    if (mode == BMODE_STOP || mode == BMODE_KILLED) {
        b->turn_dps = 0.0f; /* stopping is immediate; Balance still ramps the speed */
    } else {
        float max_step = TURN_ACCEL_DPS2 * dt;
        b->turn_dps += clampf(want_turn - b->turn_dps, -max_step, max_step);
    }
    b->camera_pitch_deg = clampf(b->camera_pitch_deg, CAMERA_MIN_DEG, CAMERA_MAX_DEG);

    memset(out, 0, sizeof(*out));
    out->timestamp_ns = now;
    out->enable = (mode != BMODE_KILLED); /* STOP = balance in place, never motors off */
    out->forward_speed_mps = speed;
    out->turn_rate_dps = b->turn_dps;
    out->camera_pitch_deg = b->camera_pitch_deg;

    b->mode = mode;
    b->reason = reason;
}

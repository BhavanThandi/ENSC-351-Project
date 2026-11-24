/*
 * behaviour_logic.h - Behaviour's decisions, with no threads or mailboxes.
 *
 * behaviour.c reads every input mailbox, fills a behaviour_inputs_t and calls
 * behaviour_logic_step() 50 times a second; the result goes to Balance. Keeping
 * the logic pure means every rule below has a unit test (tests/test_behaviour_logic.c).
 *
 * Modes:
 *   STOP   - balance in place: enable = true, zero speed. The default, and what every
 *            stop rule falls back to, so stopping never makes the robot fall over.
 *   FOLLOW - webpage mode Follow and the target is visible: turn to keep it centred,
 *            drive to keep it at the set distance, pitch the camera to keep it in frame.
 *   SEARCH - webpage mode Follow but the target was lost: turn slowly toward the side
 *            it was last seen for SEARCH_TIME_S, then wait in place. Follows again as
 *            soon as it is seen.
 *   MANUAL - game controller: webpage mode Manual, or the left stick moved in any
 *            webpage mode, including Stop and no webpage at all (the controller always
 *            overrides). After an override, the previous mode returns MANUAL_HOLD_S
 *            after the stick is let go, or at once if the controller disconnects.
 *   KILLED - motors off (enable = false). Controller button EAST (B on Xbox, Circle on
 *            PlayStation); a balancing robot will fall. START re-arms.
 *
 * Stop rules (all go to STOP, i.e. balance in place):
 *   - webpage mode Stop, or the webpage gone silent for WEB_STALE_S (the controller
 *     override above still works in both cases)
 *   - voice "stop" (any confidence) or "stay" (confident): latched, beats the controller
 *   - Balance reports fallen: latched, so a robot that is stood back up balances in
 *     place instead of driving off
 *   - Balance gone silent for BALANCE_STALE_S
 *   - webpage mode Manual with no controller (disconnected or silent)
 * A latched stop clears when the webpage switches to Stop (press Stop, then Follow
 * again), on a confident voice "follow me", or on controller START.
 */
#ifndef BEHAVIOUR_BEHAVIOUR_LOGIC_H
#define BEHAVIOUR_BEHAVIOUR_LOGIC_H

#include <stdbool.h>
#include <stdint.h>

#include "interfaces/balance_to_behaviour.h"
#include "interfaces/behaviour_to_balance.h"
#include "interfaces/controller_to_behaviour.h"
#include "interfaces/vision_to_behaviour.h"
#include "interfaces/voice_to_behaviour.h"
#include "interfaces/web_to_behaviour.h"

typedef enum {
    BMODE_STOP = 0,
    BMODE_FOLLOW,
    BMODE_SEARCH,
    BMODE_MANUAL,
    BMODE_KILLED,
} behaviour_mode_t;

/* Everything Behaviour reads this tick. A *_ts of 0 means "never received".
 * Timestamps are the mailbox publish times (time_now_ns() clock). */
typedef struct {
    uint64_t now_ns;
    vision_to_behaviour_t vision;
    uint64_t vision_ts;
    balance_to_behaviour_t balance;
    uint64_t balance_ts;
    web_to_behaviour_t web;
    uint64_t web_ts;
    controller_to_behaviour_t controller;
    uint64_t controller_ts;
    bool voice_new;              /* true: `voice` is a command heard since the last tick */
    voice_to_behaviour_t voice;
} behaviour_inputs_t;

typedef struct {
    behaviour_mode_t mode;
    const char *reason;          /* why we're in this mode (for the log), never NULL */
    bool stop_latched;           /* voice stop/stay or a fall; see the rules above */
    const char *latch_reason;    /* what latched it */
    web_mode_t prev_web_mode;    /* last mode the webpage sent, to see it change to Stop */
    bool killed;
    float camera_pitch_deg;
    float turn_dps;              /* last turn command, for rate limiting */
    float last_seen_offset_x;    /* where the target was when last visible */
    bool target_seen;            /* seen at least once since following started */
    uint64_t lost_since_ns;      /* when the target was lost (0 = not lost) */
    uint64_t sticks_idle_since_ns; /* when the sticks were last let go during an override */
    bool override_active;
    uint32_t prev_buttons;
} behaviour_logic_t;

void behaviour_logic_init(behaviour_logic_t *b);

/* One decision. dt = seconds since the last call. Fills *out (timestamp included). */
void behaviour_logic_step(behaviour_logic_t *b, const behaviour_inputs_t *in, float dt,
                          behaviour_to_balance_t *out);

const char *behaviour_mode_name(behaviour_mode_t mode);

#endif /* BEHAVIOUR_BEHAVIOUR_LOGIC_H */

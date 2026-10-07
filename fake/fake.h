/*
 * fake.h - fake data for every interface, so each module can be tested
 * without the others.
 *
 * Two ways to use it:
 *
 * 1. Background publishers. Start a fake in place of a real module and it
 *    publishes believable, changing data into a mailbox at a realistic rate:
 *
 *        fake_start(FAKE_VISION_TO_BEHAVIOUR, &mb_vision_to_behaviour);
 *        ...
 *        fake_stop_all();
 *
 *    When your real module is ready, swap the fake_start() call for your
 *    module's init/start.
 *
 * 2. Generator functions. Each fake_<interface>() fills one message for a
 *    given tick, with no threads involved; handy in unit tests. Tick n is
 *    n / rate seconds after start, at the FAKE_RATE_* rate for that interface.
 *    They return true if there is something to publish on this tick (event
 *    interfaces such as clicks and voice commands only fire now and then).
 *
 * All the fake vision-related data comes from one shared fake scene (see
 * fake_scene.h), so boxes, distances, clicks and crops agree with each other.
 */
#ifndef FAKE_FAKE_H
#define FAKE_FAKE_H

#include <stdbool.h>
#include <stdint.h>

#include "common/mailbox.h"
#include "interfaces/balance_to_behaviour.h"
#include "interfaces/behaviour_to_balance.h"
#include "interfaces/controller_to_behaviour.h"
#include "interfaces/reid_to_vision.h"
#include "interfaces/vision_to_behaviour.h"
#include "interfaces/vision_to_reid.h"
#include "interfaces/vision_to_web.h"
#include "interfaces/voice_to_behaviour.h"
#include "interfaces/web_to_behaviour.h"
#include "interfaces/web_to_vision.h"

/* Publish rates (Hz) of the fake producers. */
#define FAKE_RATE_VISION_TO_BEHAVIOUR 30
#define FAKE_RATE_BEHAVIOUR_TO_BALANCE 50
#define FAKE_RATE_BALANCE_TO_BEHAVIOUR 100
#define FAKE_RATE_VISION_TO_WEB 30
#define FAKE_RATE_WEB_TO_VISION 10
#define FAKE_RATE_VISION_TO_REID 30
#define FAKE_RATE_REID_TO_VISION 5
#define FAKE_RATE_WEB_TO_BEHAVIOUR 2
#define FAKE_RATE_VOICE_TO_BEHAVIOUR 10
#define FAKE_RATE_CONTROLLER_TO_BEHAVIOUR 50

/* ---- Generators (no threads) --------------------------------------------- */

/* Target drifts left/right, walks closer/further, and is lost for 2 s every 15 s. */
bool fake_vision_to_behaviour(uint32_t tick, vision_to_behaviour_t *out);

/* Gentle forward/back and turning, camera pitch sweeping; motors enabled after 1 s. */
bool fake_behaviour_to_balance(uint32_t tick, behaviour_to_balance_t *out);

/* Tilt wobbling around 0, wheels speeding up and slowing down; "falls" for 2 s every 60 s. */
bool fake_balance_to_behaviour(uint32_t tick, balance_to_behaviour_t *out);

/* Boxes for all three fake people that are currently in view. */
bool fake_vision_to_web(uint32_t tick, vision_to_web_t *out);

/* Every 4 s, a click on one of the people (skipped if they're out of view),
 * on a frame ~200 ms old to mimic stream lag. */
bool fake_web_to_vision(uint32_t tick, web_to_vision_t *out);

/* Boxes plus small solid-colour crops (one colour per person). The fake owns the
 * pixel memory and it stays valid for the whole program. */
bool fake_vision_to_reid(uint32_t tick, vision_to_reid_t *out);

/* One comparison result per second: high confidence for the target, low for others. */
bool fake_reid_to_vision(uint32_t tick, reid_to_vision_t *out);

/* FOLLOW for 20 s, MANUAL for 5 s, STOP for 5 s, repeating. 1.5 m distance, 1.7 m person. */
bool fake_web_to_behaviour(uint32_t tick, web_to_behaviour_t *out);

/* A command every 5 s, cycling FOLLOW, STAY, FOLLOW, STOP. */
bool fake_voice_to_behaviour(uint32_t tick, voice_to_behaviour_t *out);

/* Sticks moving, a button press every 3 s. Every 20 s it goes silent for 2 s
 * (stale), then reports disconnected for 1 s. */
bool fake_controller_to_behaviour(uint32_t tick, controller_to_behaviour_t *out);

/* ---- Background publishers ----------------------------------------------- */

typedef enum {
    FAKE_VISION_TO_BEHAVIOUR,
    FAKE_BEHAVIOUR_TO_BALANCE,
    FAKE_BALANCE_TO_BEHAVIOUR,
    FAKE_VISION_TO_WEB,
    FAKE_WEB_TO_VISION,
    FAKE_VISION_TO_REID,
    FAKE_REID_TO_VISION,
    FAKE_WEB_TO_BEHAVIOUR,
    FAKE_VOICE_TO_BEHAVIOUR,
    FAKE_CONTROLLER_TO_BEHAVIOUR,
    FAKE_IFACE_COUNT
} fake_iface_t;

/* Start a thread publishing fake data for iface into mb (which must have been
 * initialised for that interface's struct). Returns 0 on success, -1 on failure. */
int fake_start(fake_iface_t iface, mailbox_t *mb);

/* Stop every fake started with fake_start(). */
void fake_stop_all(void);

/* e.g. "vision_to_behaviour" */
const char *fake_iface_name(fake_iface_t iface);

#endif /* FAKE_FAKE_H */

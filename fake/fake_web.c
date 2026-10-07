/*
 * fake_web.c - fake Web outputs: web_to_vision (clicks), web_to_behaviour.
 */
#include <math.h>
#include <string.h>

#include "common/time_util.h"
#include "fake.h"
#include "fake_scene.h"

#define CLICK_PERIOD_S 4
#define STREAM_LAG_S 0.2

/* ---- web_to_vision ------------------------------------------------------- */

bool fake_web_to_vision(uint32_t tick, web_to_vision_t *out)
{
    const uint32_t ticks_per_click = CLICK_PERIOD_S * FAKE_RATE_WEB_TO_VISION;
    if (tick == 0 || tick % ticks_per_click != 0) {
        return false;
    }

    /* The browser shows a frame from STREAM_LAG_S ago; click on whoever was there. */
    double t_shown = (double)tick / FAKE_RATE_WEB_TO_VISION - STREAM_LAG_S;
    int who = (int)((tick / ticks_per_click) % FAKE_SCENE_PEOPLE);
    fake_person_t p;
    fake_scene_person(who, t_shown, &p);
    if (!p.visible) {
        return false; /* clicked empty space: Web drops it */
    }

    memset(out, 0, sizeof(*out));
    out->frame = (uint32_t)lround(t_shown * FAKE_RATE_VISION_TO_WEB);
    out->person_id = p.box.id;
    return true;
}

/* ---- web_to_behaviour ---------------------------------------------------- */

bool fake_web_to_behaviour(uint32_t tick, web_to_behaviour_t *out)
{
    double t = fmod((double)tick / FAKE_RATE_WEB_TO_BEHAVIOUR, 30.0);

    memset(out, 0, sizeof(*out));
    out->timestamp_ns = time_now_ns();
    if (t < 20.0) {
        out->mode = WEB_MODE_FOLLOW;
    } else if (t < 25.0) {
        out->mode = WEB_MODE_MANUAL;
    } else {
        out->mode = WEB_MODE_STOP;
    }
    out->set_distance_m = 1.5f;
    out->person_height_m = 1.7f;
    return true;
}

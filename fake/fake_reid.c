/*
 * fake_reid.c - fake Re-ID output (reid_to_vision).
 */
#include <string.h>

#include "fake.h"
#include "fake_scene.h"

#define MATCH_THRESHOLD 0.6f

bool fake_reid_to_vision(uint32_t tick, reid_to_vision_t *out)
{
    /* one comparison per second, cycling through the people */
    if (tick % FAKE_RATE_REID_TO_VISION != 0) {
        return false;
    }
    double t = (double)tick / FAKE_RATE_REID_TO_VISION;
    int who = (int)((tick / FAKE_RATE_REID_TO_VISION) % FAKE_SCENE_PEOPLE);

    fake_person_t p;
    fake_scene_person(who, t, &p);
    if (!p.visible) {
        return false;
    }

    memset(out, 0, sizeof(*out));
    out->frame = (uint32_t)(t * FAKE_RATE_VISION_TO_REID);
    out->person_id = p.box.id;
    out->target_id = FAKE_TARGET_ID;
    if (p.box.id == FAKE_TARGET_ID) {
        out->confidence = 0.85f + 0.1f * (float)fake_wave(t, 7.0);
    } else {
        out->confidence = 0.25f + 0.1f * (float)fake_wave(t, 5.0);
    }
    out->is_match = out->confidence >= MATCH_THRESHOLD;
    return true;
}

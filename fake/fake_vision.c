/*
 * fake_vision.c - fake Vision outputs: vision_to_behaviour, vision_to_web,
 * vision_to_reid.
 */
#include <pthread.h>
#include <string.h>

#include "common/time_util.h"
#include "fake.h"
#include "fake_scene.h"

/* ---- vision_to_behaviour ------------------------------------------------- */

bool fake_vision_to_behaviour(uint32_t tick, vision_to_behaviour_t *out)
{
    double t = (double)tick / FAKE_RATE_VISION_TO_BEHAVIOUR;
    fake_person_t target;
    fake_scene_person(0, t, &target);

    memset(out, 0, sizeof(*out));
    out->frame = tick;
    out->target_id = FAKE_TARGET_ID;
    out->target_detected = target.visible;
    if (target.visible) {
        float cx = target.box.x + target.box.w / 2.0f;
        float cy = target.box.y + target.box.h / 2.0f;
        out->offset_x = (cx - 0.5f) * 2.0f;
        out->offset_y = (0.5f - cy) * 2.0f;
        /* a little jitter, like a real estimate */
        out->distance_m = target.distance_m + 0.05f * (float)fake_wave(t, 0.37);
    }
    return true;
}

/* ---- vision_to_web ------------------------------------------------------- */

bool fake_vision_to_web(uint32_t tick, vision_to_web_t *out)
{
    double t = (double)tick / FAKE_RATE_VISION_TO_WEB;

    memset(out, 0, sizeof(*out));
    out->frame = tick;
    out->target_id = FAKE_TARGET_ID;
    for (int i = 0; i < FAKE_SCENE_PEOPLE; i++) {
        fake_person_t p;
        fake_scene_person(i, t, &p);
        if (p.visible) {
            out->boxes[out->count++] = p.box;
        }
    }
    return true;
}

/* ---- vision_to_reid ------------------------------------------------------ */

#define CROP_W 32
#define CROP_H 64

/* One small RGB crop per fake person, filled once and never freed. */
static uint8_t s_crops[FAKE_SCENE_PEOPLE][CROP_H][CROP_W * 3];
static pthread_once_t s_crops_once = PTHREAD_ONCE_INIT;

static void fill_crops(void)
{
    /* Shirt colour (top half) and trouser colour (bottom half) per person. */
    static const uint8_t top[FAKE_SCENE_PEOPLE][3] = { { 200, 30, 30 }, { 30, 120, 200 }, { 240, 200, 40 } };
    static const uint8_t bottom[FAKE_SCENE_PEOPLE][3] = { { 30, 30, 60 }, { 90, 90, 90 }, { 20, 80, 30 } };

    for (int p = 0; p < FAKE_SCENE_PEOPLE; p++) {
        for (int y = 0; y < CROP_H; y++) {
            const uint8_t *rgb = (y < CROP_H / 2) ? top[p] : bottom[p];
            for (int x = 0; x < CROP_W; x++) {
                s_crops[p][y][x * 3 + 0] = rgb[0];
                s_crops[p][y][x * 3 + 1] = rgb[1];
                s_crops[p][y][x * 3 + 2] = rgb[2];
            }
        }
    }
}

bool fake_vision_to_reid(uint32_t tick, vision_to_reid_t *out)
{
    pthread_once(&s_crops_once, fill_crops);
    double t = (double)tick / FAKE_RATE_VISION_TO_REID;

    memset(out, 0, sizeof(*out));
    out->frame = tick;
    out->target_id = FAKE_TARGET_ID;
    for (int i = 0; i < FAKE_SCENE_PEOPLE; i++) {
        fake_person_t p;
        fake_scene_person(i, t, &p);
        if (!p.visible) {
            continue;
        }
        reid_person_t *person = &out->people[out->count++];
        person->box = p.box;
        person->crop.pixels = &s_crops[i][0][0];
        person->crop.width = CROP_W;
        person->crop.height = CROP_H;
        person->crop.stride = CROP_W * 3;
    }
    return true;
}

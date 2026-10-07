/*
 * test_fake_data.c - checks every fake generator stays inside its interface's
 * documented ranges for a few simulated minutes, and that the background
 * publishers actually publish.
 */
#include <math.h>
#include <stdio.h>

#include "common/time_util.h"
#include "fake.h"
#include "test_util.h"

#define SIM_SECONDS 120

static bool in_range(float v, float lo, float hi)
{
    return isfinite(v) && v >= lo && v <= hi;
}

static void check_box(const person_box_t *b)
{
    CHECK(b->id >= 1);
    CHECK(in_range(b->x, 0.0f, 1.0f) && in_range(b->y, 0.0f, 1.0f));
    CHECK(in_range(b->w, 0.0f, 1.0f) && in_range(b->h, 0.0f, 1.0f));
    CHECK(b->x + b->w <= 1.0001f && b->y + b->h <= 1.0001f);
}

static void test_generators(void)
{
    int lost = 0, clicks = 0, voice_cmds = 0, reid_results = 0, controller_silent = 0, fallen = 0;

    for (uint32_t n = 0; n < SIM_SECONDS * FAKE_RATE_VISION_TO_BEHAVIOUR; n++) {
        vision_to_behaviour_t m;
        CHECK(fake_vision_to_behaviour(n, &m));
        CHECK(m.frame == n);
        if (m.target_detected) {
            CHECK(in_range(m.offset_x, -1.0f, 1.0f) && in_range(m.offset_y, -1.0f, 1.0f));
            CHECK(in_range(m.distance_m, 0.5f, 10.0f));
        } else {
            lost++;
        }
    }
    for (uint32_t n = 0; n < SIM_SECONDS * FAKE_RATE_VISION_TO_WEB; n++) {
        vision_to_web_t m;
        CHECK(fake_vision_to_web(n, &m));
        CHECK(m.count <= MAX_PEOPLE);
        for (uint32_t i = 0; i < m.count; i++) {
            check_box(&m.boxes[i]);
        }
    }
    for (uint32_t n = 0; n < SIM_SECONDS * FAKE_RATE_VISION_TO_REID; n++) {
        vision_to_reid_t m;
        CHECK(fake_vision_to_reid(n, &m));
        CHECK(m.count <= MAX_PEOPLE);
        for (uint32_t i = 0; i < m.count; i++) {
            check_box(&m.people[i].box);
            CHECK(m.people[i].crop.pixels != NULL);
            CHECK(m.people[i].crop.stride >= m.people[i].crop.width * 3u);
        }
    }
    for (uint32_t n = 0; n < SIM_SECONDS * FAKE_RATE_WEB_TO_VISION; n++) {
        web_to_vision_t m;
        if (fake_web_to_vision(n, &m)) {
            clicks++;
            CHECK(m.person_id >= 1);
        }
    }
    for (uint32_t n = 0; n < SIM_SECONDS * FAKE_RATE_REID_TO_VISION; n++) {
        reid_to_vision_t m;
        if (fake_reid_to_vision(n, &m)) {
            reid_results++;
            CHECK(in_range(m.confidence, 0.0f, 1.0f));
        }
    }
    for (uint32_t n = 0; n < SIM_SECONDS * FAKE_RATE_BEHAVIOUR_TO_BALANCE; n++) {
        behaviour_to_balance_t m;
        CHECK(fake_behaviour_to_balance(n, &m));
        CHECK(in_range(m.forward_speed_mps, -1.0f, 1.0f));
        CHECK(in_range(m.turn_rate_dps, -90.0f, 90.0f));
        CHECK(in_range(m.camera_pitch_deg, -45.0f, 45.0f));
    }
    for (uint32_t n = 0; n < SIM_SECONDS * FAKE_RATE_BALANCE_TO_BEHAVIOUR; n++) {
        balance_to_behaviour_t m;
        CHECK(fake_balance_to_behaviour(n, &m));
        CHECK(in_range(m.tilt_deg, -90.0f, 90.0f));
        CHECK(in_range(m.left_wheel_mps, -2.0f, 2.0f) && in_range(m.right_wheel_mps, -2.0f, 2.0f));
        fallen += m.fallen;
    }
    for (uint32_t n = 0; n < SIM_SECONDS * FAKE_RATE_WEB_TO_BEHAVIOUR; n++) {
        web_to_behaviour_t m;
        CHECK(fake_web_to_behaviour(n, &m));
        CHECK(m.mode == WEB_MODE_STOP || m.mode == WEB_MODE_FOLLOW || m.mode == WEB_MODE_MANUAL);
        CHECK(m.set_distance_m > 0.0f && m.person_height_m > 0.0f);
    }
    for (uint32_t n = 0; n < SIM_SECONDS * FAKE_RATE_VOICE_TO_BEHAVIOUR; n++) {
        voice_to_behaviour_t m;
        if (fake_voice_to_behaviour(n, &m)) {
            voice_cmds++;
            CHECK(m.command != VOICE_CMD_NONE);
            CHECK(in_range(m.confidence, 0.0f, 1.0f));
        }
    }
    for (uint32_t n = 0; n < SIM_SECONDS * FAKE_RATE_CONTROLLER_TO_BEHAVIOUR; n++) {
        controller_to_behaviour_t m;
        if (!fake_controller_to_behaviour(n, &m)) {
            controller_silent++;
            continue;
        }
        CHECK(in_range(m.left_x, -1.0f, 1.0f) && in_range(m.left_y, -1.0f, 1.0f));
        CHECK(in_range(m.right_x, -1.0f, 1.0f) && in_range(m.right_y, -1.0f, 1.0f));
    }

    /* the interesting cases actually happen */
    CHECK(lost > 0);
    CHECK(clicks > 0);
    CHECK(voice_cmds > 0);
    CHECK(reid_results > 0);
    CHECK(controller_silent > 0);
    CHECK(fallen > 0);
}

static void test_publishers(void)
{
    mailbox_t mb;
    CHECK(mailbox_init(&mb, sizeof(vision_to_behaviour_t)) == 0);

    /* A mailbox for a different-sized struct is rejected. (The check only
     * compares sizes, so pick a struct that's clearly bigger.) */
    CHECK(sizeof(vision_to_web_t) != sizeof(vision_to_behaviour_t));
    CHECK(fake_start(FAKE_VISION_TO_WEB, &mb) != 0);

    CHECK(fake_start(FAKE_VISION_TO_BEHAVIOUR, &mb) == 0);
    time_sleep_ms(200);
    fake_stop_all();

    uint32_t seq = 0;
    vision_to_behaviour_t m;
    CHECK(mailbox_read_latest(&mb, &m, &seq, NULL));
    CHECK(m.frame > 0);

    mailbox_destroy(&mb);
}

int main(void)
{
    test_generators();
    test_publishers();
    printf("test_fake_data: all passed\n");
    return 0;
}

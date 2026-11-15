/* Prepare detected crops for Re-ID and apply matches to Vision's selection. */
#include "vision/vision.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "common/module_thread.h"
#include "common/time_util.h"
#include "interfaces/reid_to_vision.h"
#include "interfaces/vision_to_behaviour.h"
#include "interfaces/vision_to_reid.h"
#include "interfaces/vision_to_web.h"
#include "interfaces/web_to_vision.h"

#define VISION_RATE_HZ 30
#define CROP_WIDTH 32
#define CROP_HEIGHT 64
#define MAX_MATCH_AGE 4u

static vision_io_t s_io;
static module_thread_t s_thread;
static uint8_t s_crops[VISION_REID_CROP_LIFETIME_FRAMES][MAX_PEOPLE]
                      [CROP_HEIGHT][CROP_WIDTH * 3];
static unsigned s_slot;
static int32_t s_target;
static uint32_t s_selection_frame;
static uint32_t s_last_seen;
static uint32_t s_click_seq;
static uint32_t s_reid_seq;

static int find_person(const vision_detection_t *people, uint32_t count, int32_t id)
{
    for (uint32_t i = 0; i < count; ++i) {
        if (people[i].box.id == id) {
            return (int)i;
        }
    }
    return -1;
}

static bool usable_box(person_box_t box)
{
    return box.id > 0 && box.x >= 0 && box.y >= 0 &&
           box.w > 0 && box.h > 0 &&
           box.x + box.w <= 1.00001f && box.y + box.h <= 1.00001f;
}

static void copy_crop(uint8_t dest[CROP_HEIGHT][CROP_WIDTH * 3], const uint8_t *rgb,
                      unsigned width, unsigned height, size_t stride, person_box_t box)
{
    for (unsigned y = 0; y < CROP_HEIGHT; ++y) {
        float ny = box.y + box.h * ((float)y + 0.5f) / CROP_HEIGHT;
        size_t sy = (size_t)fminf(ny * height, (float)(height - 1u));
        for (unsigned x = 0; x < CROP_WIDTH; ++x) {
            float nx = box.x + box.w * ((float)x + 0.5f) / CROP_WIDTH;
            size_t sx = (size_t)fminf(nx * width, (float)(width - 1u));
            memcpy(&dest[y][x * 3u], rgb + sy * stride + sx * 3u, 3);
        }
    }
}

int vision_process_frame(uint32_t frame, const uint8_t *rgb, uint16_t width, uint16_t height,
                         size_t stride, const vision_detection_t *detections, uint32_t count)
{
    size_t row_bytes = (size_t)width * 3u;
    if (s_io.reid_out == NULL || count > MAX_PEOPLE ||
        (count != 0 && (detections == NULL || rgb == NULL || width == 0 || height == 0 ||
                        stride < row_bytes ||
                        (size_t)(height - 1u) > (SIZE_MAX - row_bytes) / stride))) {
        return -1;
    }

    vision_detection_t people[MAX_PEOPLE];
    uint32_t valid_count = 0;
    for (uint32_t i = 0; i < count; ++i) {
        person_box_t box = detections[i].box;
        if (usable_box(box) && find_person(people, valid_count, box.id) < 0) {
            people[valid_count++] = detections[i];
        }
    }

    web_to_vision_t click;
    if (mailbox_read_latest(s_io.click_in, &click, &s_click_seq, NULL) &&
        find_person(people, valid_count, click.person_id) >= 0) {
        s_target = click.person_id;
        s_selection_frame = frame;
        s_last_seen = frame;
    }
    int target_index = find_person(people, valid_count, s_target);

    reid_to_vision_t match;
    if (mailbox_read_latest(s_io.reid_in, &match, &s_reid_seq, NULL) &&
        target_index < 0 && s_target != PERSON_ID_NONE && match.is_match &&
        match.target_id == s_target && (uint32_t)(frame - match.frame) <= MAX_MATCH_AGE &&
        (uint32_t)(frame - match.frame) < (uint32_t)(frame - s_last_seen) &&
        (uint32_t)(frame - match.frame) < (uint32_t)(frame - s_selection_frame)) {
        int candidate = find_person(people, valid_count, match.person_id);
        if (candidate >= 0) {
            s_target = match.person_id;
            s_selection_frame = frame;
            target_index = candidate;
        }
    }
    if (target_index >= 0) {
        s_last_seen = frame;
    }

    vision_to_behaviour_t status = {
        .frame = frame,
        .target_id = s_target,
        .target_detected = target_index >= 0,
    };
    if (target_index >= 0) {
        const vision_detection_t *person = &people[target_index];
        status.offset_x = 2.0f * (person->box.x + person->box.w / 2.0f) - 1.0f;
        status.offset_y = 1.0f - 2.0f * (person->box.y + person->box.h / 2.0f);
        status.distance_m = person->distance_m;
    }

    vision_to_web_t web = { .frame = frame, .target_id = s_target, .count = valid_count };
    vision_to_reid_t crops = { .frame = frame, .target_id = s_target, .count = valid_count };

    /* Re-ID holds this same lock while reading the published crop pixels. */
    pthread_mutex_lock(&s_io.reid_out->lock);
    for (uint32_t i = 0; i < valid_count; ++i) {
        person_box_t box = people[i].box;
        web.boxes[i] = box;
        copy_crop(s_crops[s_slot][i], rgb, width, height, stride, box);
        crops.people[i] = (reid_person_t){
            .box = box,
            .crop = {
                .pixels = &s_crops[s_slot][i][0][0],
                .width = CROP_WIDTH,
                .height = CROP_HEIGHT,
                .stride = CROP_WIDTH * 3,
            },
        };
    }
    s_slot = (s_slot + 1u) % VISION_REID_CROP_LIFETIME_FRAMES;
    pthread_mutex_unlock(&s_io.reid_out->lock);

    mailbox_publish(s_io.reid_out, &crops);
    mailbox_publish(s_io.web_out, &web);
    mailbox_publish(s_io.behaviour_out, &status);
    return 0;
}

static void *vision_loop(void *arg)
{
    (void)arg;
    periodic_timer_t timer;
    periodic_timer_init(&timer, VISION_RATE_HZ);
    uint32_t frame = 0;

    while (module_thread_should_run(&s_thread)) {
        /* The camera detector supplies RGB frames and boxes here when available. */
        vision_process_frame(++frame, NULL, 0, 0, 0, NULL, 0);
        periodic_timer_wait(&timer);
    }
    return NULL;
}

int vision_init(const vision_io_t *io)
{
    if (io == NULL || io->click_in == NULL || io->reid_in == NULL || io->behaviour_out == NULL ||
        io->web_out == NULL || io->reid_out == NULL ||
        io->click_in->msg_size != sizeof(web_to_vision_t) ||
        io->reid_in->msg_size != sizeof(reid_to_vision_t) ||
        io->behaviour_out->msg_size != sizeof(vision_to_behaviour_t) ||
        io->web_out->msg_size != sizeof(vision_to_web_t) ||
        io->reid_out->msg_size != sizeof(vision_to_reid_t)) {
        fprintf(stderr, "[vision] init: invalid mailbox\n");
        return -1;
    }

    s_io = *io;
    s_slot = 0;
    s_target = PERSON_ID_NONE;
    s_selection_frame = 0;
    s_last_seen = 0;
    s_click_seq = 0;
    s_reid_seq = 0;
    return 0;
}

int vision_start(void)
{
    return module_thread_start(&s_thread, "vision", vision_loop, NULL, 0);
}

void vision_stop(void)
{
    module_thread_stop(&s_thread);
}

void vision_cleanup(void)
{
    s_io = (vision_io_t){ 0 };
}

/*
 * vision.c - Vision stub (owner: Ishaan)
 *
 * Placeholder loop: reads clicks and re-ID results, publishes "nobody detected".
 */
#include "vision/vision.h"

#include <stdio.h>

#include "common/module_thread.h"
#include "common/time_util.h"
#include "interfaces/reid_to_vision.h"
#include "interfaces/vision_to_behaviour.h"
#include "interfaces/vision_to_reid.h"
#include "interfaces/vision_to_web.h"
#include "interfaces/web_to_vision.h"

#define VISION_RATE_HZ 30 /* placeholder; really driven by the camera frame rate */

static vision_io_t s_io;
static module_thread_t s_thread;

static void *vision_loop(void *arg)
{
    (void)arg;

    periodic_timer_t timer;
    periodic_timer_init(&timer, VISION_RATE_HZ);

    uint32_t frame = 0;
    uint32_t click_seq = 0;
    uint32_t reid_seq = 0;

    while (module_thread_should_run(&s_thread)) {
        frame++;
        // TODO(Ishaan): grab a frame from the camera (start with an ArUco/AprilTag marker,
        //               then switch to TI Edge AI person detection).
        // TODO(Ishaan): track people frame to frame and give each an ID.
        // TODO(Ishaan): distance ~= focal_length_px * person_height / box_height_px, smoothed.

        web_to_vision_t click;
        if (mailbox_read_latest(s_io.click_in, &click, &click_seq, NULL)) {
            // TODO(Ishaan): make click.person_id the target (ignore it if that person is gone).
        }

        reid_to_vision_t match;
        if (mailbox_read_latest(s_io.reid_in, &match, &reid_seq, NULL)) {
            // TODO(Ishaan): if match.is_match, give match.person_id the target's ID.
        }

        vision_to_behaviour_t to_behaviour = { 0 };
        to_behaviour.frame = frame;
        to_behaviour.target_id = PERSON_ID_NONE;
        to_behaviour.target_detected = false;
        mailbox_publish(s_io.behaviour_out, &to_behaviour);

        vision_to_web_t to_web = { 0 };
        to_web.frame = frame;
        to_web.target_id = PERSON_ID_NONE;
        to_web.count = 0;
        mailbox_publish(s_io.web_out, &to_web);

        // TODO(Ishaan): fill crops from a ring of VISION_REID_CROP_LIFETIME_FRAMES buffers
        //               (see the ownership rules in vision_to_reid.h).
        vision_to_reid_t to_reid = { 0 };
        to_reid.frame = frame;
        to_reid.target_id = PERSON_ID_NONE;
        to_reid.count = 0;
        mailbox_publish(s_io.reid_out, &to_reid);

        periodic_timer_wait(&timer);
    }
    return NULL;
}

int vision_init(const vision_io_t *io)
{
    if (io == NULL || io->click_in == NULL || io->reid_in == NULL || io->behaviour_out == NULL ||
        io->web_out == NULL || io->reid_out == NULL) {
        fprintf(stderr, "[vision] init: missing mailbox\n");
        return -1;
    }
    s_io = *io;

    // TODO(Ishaan): open the camera and load the detection model on the accelerator.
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
    // TODO(Ishaan): close the camera, unload the model, free crop buffers.
    s_io = (vision_io_t){ 0 };
}

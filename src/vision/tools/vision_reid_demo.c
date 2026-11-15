/* Exercise the Vision/Re-ID round trip using RGB frames and two fixed boxes. */
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>

#include "common/time_util.h"
#include "interfaces/reid_to_vision.h"
#include "interfaces/vision_to_behaviour.h"
#include "interfaces/vision_to_reid.h"
#include "interfaces/vision_to_web.h"
#include "interfaces/web_to_vision.h"
#include "reid/reid.h"
#include "vision/vision.h"

#define WIDTH 320
#define HEIGHT 240
#define FPS 10
#define TARGET_ID 1
#define OTHER_ID 2
#define RETURNED_ID 42

static uint8_t rgb[HEIGHT][WIDTH * 3];

static int run_demo(mailbox_t *clicks, mailbox_t *matches, mailbox_t *status, unsigned duration)
{
    const vision_detection_t left = { .box = { TARGET_ID, 0.10f, 0.20f, 0.30f, 0.60f } };
    const vision_detection_t right = { .box = { OTHER_ID, 0.60f, 0.20f, 0.30f, 0.60f } };
    const char *instructions[] = {
        "LEARN: Target in left box. Distractor in right box.",
        "LOST: Target leaves left box. Distractor stays still in right box.",
        "RETURN: Target returns to left box with its new ID (42).",
    };
    uint32_t status_sequence = 0;
    uint32_t result_sequence = 0;
    uint32_t frame = 0;
    unsigned phase_frames = duration * FPS;
    bool learned = false;
    bool rejected = false;
    bool reacquired = false;

    for (unsigned phase = 0; phase < 3; ++phase) {
        puts(instructions[phase]);
        fflush(stdout);

        periodic_timer_t timer;
        periodic_timer_init(&timer, FPS);
        for (unsigned i = 0; i < phase_frames; ++i) {
            if (fread(rgb, 1, sizeof(rgb), stdin) != sizeof(rgb)) {
                fputs("Camera stream ended before the test completed.\n", stderr);
                return 1;
            }
            ++frame;
            vision_detection_t people[] = { right, left };
            uint32_t count = phase == 1 ? 1u : 2u;
            if (phase == 2) {
                people[1].box.id = RETURNED_ID;
            }
            if (frame == 1) {
                const web_to_vision_t click = { .frame = 1, .person_id = TARGET_ID };
                mailbox_publish(clicks, &click);
            }
            if (vision_process_frame(frame, &rgb[0][0], WIDTH, HEIGHT,
                                     WIDTH * 3, people, count) != 0) {
                return 1;
            }
            reid_to_vision_t match;
            if (phase == 1 && mailbox_read_latest(matches, &match, &result_sequence, NULL) &&
                match.person_id == OTHER_ID && !match.is_match && !rejected) {
                rejected = true;
                printf("Re-ID rejected distractor ID %d (score %.3f)\n",
                       OTHER_ID, (double)match.confidence);
            }
            vision_to_behaviour_t current;
            if (mailbox_read_latest(status, &current, &status_sequence, NULL)) {
                if (phase == 0 && current.target_detected && current.target_id == TARGET_ID) {
                    learned = true;
                }
                if (phase != 0 && current.target_detected && current.target_id == OTHER_ID) {
                    fputs("FAIL: Vision selected the distractor.\n", stderr);
                    return 1;
                }
                if (phase == 2 && current.target_detected &&
                    current.target_id == RETURNED_ID && !reacquired) {
                    printf("Vision reacquired target ID %d as ID %" PRId32 "\n",
                           TARGET_ID, current.target_id);
                    fflush(stdout);
                    reacquired = true;
                }
            }
            periodic_timer_wait(&timer);
        }
    }
    if (!learned || !rejected || !reacquired) {
        fprintf(stderr, "FAIL: learned=%d, distractor rejected=%d, reacquired=%d\n",
                learned, rejected, reacquired);
        return 1;
    }
    puts("PASS: Vision/Re-ID round trip");
    return 0;
}

int main(int argc, char **argv)
{
    unsigned duration = 8;
    if (argc == 2) {
        char *end;
        errno = 0;
        unsigned long value = strtoul(argv[1], &end, 10);
        if (errno == 0 && end != argv[1] && *end == '\0' && value >= 1 && value <= 60) {
            duration = (unsigned)value;
        } else {
            argc = 3;
        }
    }
    if (argc > 2) {
        fprintf(stderr, "Usage: %s [seconds-per-stage] < 320x240-rgb24-at-10fps\n", argv[0]);
        return 2;
    }

    mailbox_t clicks = { 0 }, matches = { 0 }, status = { 0 }, web = { 0 }, crops = { 0 };
    int result = 1;
    if (mailbox_init(&clicks, sizeof(web_to_vision_t)) != 0 ||
        mailbox_init(&matches, sizeof(reid_to_vision_t)) != 0 ||
        mailbox_init(&status, sizeof(vision_to_behaviour_t)) != 0 ||
        mailbox_init(&web, sizeof(vision_to_web_t)) != 0 ||
        mailbox_init(&crops, sizeof(vision_to_reid_t)) != 0) {
        fputs("Could not initialize the Vision/Re-ID mailboxes.\n", stderr);
        goto cleanup;
    }
    const vision_io_t vision = {
        .click_in = &clicks, .reid_in = &matches, .behaviour_out = &status,
        .web_out = &web, .reid_out = &crops,
    };
    const reid_io_t reid = { .vision_in = &crops, .vision_out = &matches };
    if (vision_init(&vision) == 0 && reid_init(&reid) == 0 && reid_start() == 0) {
        result = run_demo(&clicks, &matches, &status, duration);
    }
    reid_stop();
    reid_cleanup();
    vision_cleanup();

cleanup:
    mailbox_destroy(&crops);
    mailbox_destroy(&web);
    mailbox_destroy(&status);
    mailbox_destroy(&matches);
    mailbox_destroy(&clicks);
    return result;
}

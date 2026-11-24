/*
 * Vision keeps publishing when the camera goes away, and picks up again when
 * it comes back. The "camera" is a recording (VISION_RAW_FILE): cutting the
 * file to 0 bytes mid-run makes the next read fail like a broken camera, and
 * writing the frames back is the camera coming back.
 * Also: with no camera at all, Vision still publishes "no target".
 */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "common/mailbox.h"
#include "common/time_util.h"
#include "interfaces/reid_to_vision.h"
#include "interfaces/vision_to_behaviour.h"
#include "interfaces/vision_to_reid.h"
#include "interfaces/vision_to_web.h"
#include "interfaces/web_to_vision.h"
#include "vision/frame_source.h"
#include "vision/tools/test_clip.h"
#include "vision/vision.h"

static int failures;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static mailbox_t s_click, s_reid_in, s_beh, s_web, s_reid_out;
static uint32_t s_beh_seq;
static uint32_t s_last_frame; /* newest frame number seen */
static bool s_went_back;      /* a frame number lower than one before */
static uint8_t s_stream[VISION_STREAM_BYTES];

static void sleep_ms(int ms)
{
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

static void start_vision(void)
{
    mailbox_init(&s_click, sizeof(web_to_vision_t));
    mailbox_init(&s_reid_in, sizeof(reid_to_vision_t));
    mailbox_init(&s_beh, sizeof(vision_to_behaviour_t));
    mailbox_init(&s_web, sizeof(vision_to_web_t));
    mailbox_init(&s_reid_out, sizeof(vision_to_reid_t));
    vision_io_t io = {
        .click_in = &s_click, .reid_in = &s_reid_in, .behaviour_out = &s_beh,
        .web_out = &s_web, .reid_out = &s_reid_out,
    };
    s_beh_seq = 0;
    s_last_frame = 0;
    s_went_back = false;
    CHECK(vision_init(&io) == 0);
    CHECK(vision_start() == 0);
}

static void stop_vision(void)
{
    vision_stop();
    vision_cleanup();
    mailbox_destroy(&s_click);
    mailbox_destroy(&s_reid_in);
    mailbox_destroy(&s_beh);
    mailbox_destroy(&s_web);
    mailbox_destroy(&s_reid_out);
}

/* Read one new Behaviour message if there is one (no waiting). */
static bool poll_beh(vision_to_behaviour_t *b)
{
    if (!mailbox_read_latest(&s_beh, b, &s_beh_seq, NULL)) {
        return false;
    }
    if (b->frame < s_last_frame) {
        s_went_back = true;
    }
    s_last_frame = b->frame;
    return true;
}

/* Read Behaviour for up to timeout_ms until want_detected matches. */
static bool wait_detected(bool want_detected, int timeout_ms, vision_to_behaviour_t *b)
{
    uint64_t end = time_now_ms() + (uint64_t)timeout_ms;
    while (time_now_ms() < end) {
        if (poll_beh(b) && b->target_detected == want_detected) {
            return true;
        }
        sleep_ms(1);
    }
    return false;
}

/* Count new Behaviour messages in ms milliseconds (by the clock); all must say
 * "nobody". */
static int count_empty(int ms, bool *all_empty)
{
    int n = 0;
    *all_empty = true;
    uint64_t end = time_now_ms() + (uint64_t)ms;
    while (time_now_ms() < end) {
        vision_to_behaviour_t b;
        if (poll_beh(&b)) {
            n++;
            if (b.target_detected || b.target_id != PERSON_ID_NONE) {
                *all_empty = false;
            }
        }
        sleep_ms(1);
    }
    return n;
}

static int write_clip(const char *path)
{
    clip_scene_t scenes[3];
    memset(scenes, 0, sizeof scenes);
    for (int i = 0; i < 3; i++) {
        scenes[i].count = 1;
        scenes[i].tag[0] = (clip_tag_t){ .tag_id = 0, .distance_m = 2.0f, .x = 0.2f, .y = 0.0f,
                                         .shirt = { 70, 90, 110 } };
    }
    return clip_write(path, scenes, 3);
}

int main(void)
{
    char dir[] = "/tmp/vision_recover_XXXXXX";
    if (mkdtemp(dir) == NULL) {
        printf("FAIL: cannot make a temp folder\n");
        return 1;
    }
    char path[64];
    snprintf(path, sizeof path, "%s/clip.raw", dir);
    CHECK(write_clip(path) == 0);
    setenv("VISION_RAW_FILE", path, 1);
    setenv("VISION_RAW_FPS", "0", 1);

    /* 1. Running normally: the tag is seen, the stream has a picture. */
    start_vision();
    vision_to_behaviour_t b;
    CHECK(wait_detected(true, 5000, &b));
    CHECK(b.target_id == 1);
    CHECK(vision_copy_latest_frame(s_stream) != 0);

    /* 2. The camera breaks: Vision keeps publishing "no target" (about 15 a
     *    second), and the stream says "no signal". */
    CHECK(truncate(path, 0) == 0);
    bool gone = false;
    uint64_t end = time_now_ms() + 3000;
    while (!gone && time_now_ms() < end) {
        gone = poll_beh(&b) && b.target_id == PERSON_ID_NONE && !b.target_detected;
        sleep_ms(1);
    }
    CHECK(gone);
    bool all_empty = false;
    int n = count_empty(500, &all_empty);
    printf("camera broken: %d messages in 0.5 s, all \"no target\": %s\n", n,
           all_empty ? "yes" : "no");
    CHECK(n >= 4 && n <= 12);
    CHECK(all_empty);
    CHECK(vision_copy_latest_frame(s_stream) == 0);
    uint32_t frame_while_down = s_last_frame;

    /* 3. The camera comes back: Vision reopens it (within 2 s) and finds the
     *    tag again, under a new ID (old IDs are never reused), with frame
     *    numbers that carried on counting up. */
    CHECK(write_clip(path) == 0);
    CHECK(wait_detected(true, 5000, &b));
    CHECK(b.target_id == 2);
    CHECK(b.frame > frame_while_down);
    CHECK(vision_copy_latest_frame(s_stream) > frame_while_down);
    CHECK(!s_went_back);
    printf("camera back: target %d seen at frame %u\n", (int)b.target_id, (unsigned)b.frame);
    stop_vision();

    /* 4. No camera at all (no recording, no camera device on this PC): Vision
     *    starts anyway and publishes "no target" about 15 times a second. */
    unsetenv("VISION_RAW_FILE");
    start_vision();
    n = count_empty(500, &all_empty);
    printf("no camera: %d messages in 0.5 s\n", n);
    CHECK(n >= 4 && n <= 12);
    CHECK(all_empty);
    CHECK(!s_went_back);
    CHECK(vision_copy_latest_frame(s_stream) == 0);
    stop_vision();

    unlink(path);
    rmdir(dir);
    if (failures == 0) printf("vision recover: all tests passed\n");
    return failures ? 1 : 0;
}

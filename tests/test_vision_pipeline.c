/*
 * End-to-end check of the Vision module: play a recording that holds an
 * AprilTag, and check Behaviour, Web and Re-ID get sensible messages.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "apriltag.h"
#include "common/mailbox.h"
#include "common/module_thread.h"
#include "common/image_u8.h"
#include "interfaces/reid_to_vision.h"
#include "interfaces/vision_to_behaviour.h"
#include "interfaces/vision_to_reid.h"
#include "interfaces/vision_to_web.h"
#include "interfaces/web_to_vision.h"
#include "tag36h11.h"
#include "vision/frame_source.h"
#include "vision/vision.h"

static int failures;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

#define SCALE 12
#define TAG_LEFT 1200
#define TAG_TOP 400
#define NUM_FRAMES 3

/* A white frame with tag `id` (SCALE x bigger) at (TAG_LEFT, TAG_TOP). The
 * same value in every pixel stands in for a Bayer frame of a grey scene. */
static void make_frame(uint8_t *img, int id)
{
    memset(img, 255, FRAME_BYTES);
    apriltag_family_t *fam = tag36h11_create();
    image_u8_t *tag = apriltag_to_image(fam, (uint32_t)id);
    for (int ty = 0; ty < tag->height; ty++) {
        for (int tx = 0; tx < tag->width; tx++) {
            uint8_t v = tag->buf[ty * tag->stride + tx];
            uint8_t px = (v < 64) ? 0 : 255;
            for (int dy = 0; dy < SCALE; dy++) {
                for (int dx = 0; dx < SCALE; dx++) {
                    img[(size_t)(TAG_TOP + ty * SCALE + dy) * FRAME_W + TAG_LEFT + tx * SCALE + dx] = px;
                }
            }
        }
    }
    image_u8_destroy(tag);
    tag36h11_destroy(fam);
}

/* Poll a mailbox for up to timeout_s seconds until pred() is satisfied. */
static bool wait_behaviour(mailbox_t *mb, vision_to_behaviour_t *out, double timeout_s)
{
    uint32_t seq = 0;
    for (int i = 0; i < (int)(timeout_s * 100); i++) {
        if (mailbox_read_latest(mb, out, &seq, NULL) && out->target_detected) {
            return true;
        }
        struct timespec ts = { 0, 10 * 1000000L };
        nanosleep(&ts, NULL);
    }
    return false;
}

int main(void)
{
    /* Recording: NUM_FRAMES identical frames. */
    char path[] = "/tmp/vision_test_XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    uint8_t *img = malloc(FRAME_BYTES);
    make_frame(img, 3);
    for (int i = 0; i < NUM_FRAMES; i++) {
        CHECK(write(fd, img, FRAME_BYTES) == (ssize_t)FRAME_BYTES);
    }
    close(fd);
    free(img);
    setenv("VISION_RAW_FILE", path, 1);

    mailbox_t click, reid, to_behaviour, to_web, to_reid;
    mailbox_init(&click, sizeof(web_to_vision_t));
    mailbox_init(&reid, sizeof(reid_to_vision_t));
    mailbox_init(&to_behaviour, sizeof(vision_to_behaviour_t));
    mailbox_init(&to_web, sizeof(vision_to_web_t));
    mailbox_init(&to_reid, sizeof(vision_to_reid_t));

    vision_io_t io = {
        .click_in = &click, .reid_in = &reid, .behaviour_out = &to_behaviour,
        .web_out = &to_web, .reid_out = &to_reid,
    };
    CHECK(vision_init(&io) == 0);
    CHECK(vision_start() == 0);

    vision_to_behaviour_t b;
    CHECK(wait_behaviour(&to_behaviour, &b, 15.0));
    CHECK(b.target_detected);
    CHECK(b.target_id == 1);
    /* Tag centre is right of the image centre: about +0.3. */
    CHECK(b.offset_x > 0.2f && b.offset_x < 0.4f);
    CHECK(b.distance_m > 0.0f && b.distance_m < 50.0f);

    /* The video stream gets the picture: a white scene is white, and the frame
     * number is one Behaviour has already seen or is about to. */
    uint8_t *stream = malloc(VISION_STREAM_BYTES);
    uint32_t stream_frame = vision_copy_latest_frame(stream);
    CHECK(stream_frame >= b.frame);
    CHECK(stream[0] == 255 && stream[1] == 255 && stream[2] == 255);
    free(stream);

    vision_to_web_t w;
    uint32_t seq = 0;
    CHECK(mailbox_read_latest(&to_web, &w, &seq, NULL));
    CHECK(w.count == 1 && w.boxes[0].id == 1 && w.target_id == 1);

    vision_to_reid_t r;
    seq = 0;
    CHECK(mailbox_read_latest(&to_reid, &r, &seq, NULL));
    CHECK(r.count == 1 && r.people[0].box.id == 1 && r.target_id == 1);
    /* Re-ID also gets a picture of the person. */
    CHECK(r.people[0].crop.pixels != NULL);
    CHECK(r.people[0].crop.width > 0 && r.people[0].crop.height > 0);
    CHECK(r.people[0].crop.stride == (uint32_t)r.people[0].crop.width * 3);

    /* A click on a person that does not exist is ignored. */
    web_to_vision_t c = { .frame = b.frame, .person_id = 99 };
    mailbox_publish(&click, &c);
    uint32_t last = b.frame;
    vision_to_behaviour_t b2 = b;
    seq = 0;
    for (int i = 0; i < 500 && b2.frame < last + 2; i++) {
        mailbox_read_latest(&to_behaviour, &b2, &seq, NULL);
        struct timespec ts = { 0, 10 * 1000000L };
        nanosleep(&ts, NULL);
    }
    CHECK(b2.frame >= last + 2);
    CHECK(b2.target_id == 1);

    vision_stop();
    vision_cleanup();
    vision_cleanup(); /* safe to call twice */

    mailbox_destroy(&click);
    mailbox_destroy(&reid);
    mailbox_destroy(&to_behaviour);
    mailbox_destroy(&to_web);
    mailbox_destroy(&to_reid);
    unlink(path);

    if (failures == 0) printf("vision pipeline: all tests passed\n");
    return failures ? 1 : 0;
}

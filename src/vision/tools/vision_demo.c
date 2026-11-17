/*
 * vision_demo - run the Vision module on its own and print what it publishes.
 *
 *   vision_demo [seconds]               real camera (on the board)
 *   VISION_RAW_FILE=clip.raw vision_demo   play a recording instead
 *
 * Prints what Behaviour would receive: is the target seen, where, how far.
 */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "common/mailbox.h"
#include "interfaces/reid_to_vision.h"
#include "interfaces/vision_to_behaviour.h"
#include "interfaces/vision_to_reid.h"
#include "interfaces/vision_to_web.h"
#include "interfaces/web_to_vision.h"
#include "vision/vision.h"

int main(int argc, char **argv)
{
    int seconds = (argc > 1) ? atoi(argv[1]) : 20;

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
    if (vision_init(&io) != 0 || vision_start() != 0) {
        fprintf(stderr, "vision failed to start\n");
        return 1;
    }

    uint32_t seq = 0;
    for (int i = 0; i < seconds * 2; i++) {
        struct timespec ts = { 0, 500 * 1000000L };
        nanosleep(&ts, NULL);

        vision_to_behaviour_t b;
        if (!mailbox_read_latest(&to_behaviour, &b, &seq, NULL)) {
            printf("no new frame yet\n");
            continue;
        }
        if (b.target_detected) {
            printf("frame %5u  target %d  offset_x %+.2f  offset_y %+.2f  distance %.2f m\n",
                   b.frame, (int)b.target_id, b.offset_x, b.offset_y, b.distance_m);
        } else {
            printf("frame %5u  target %d  NOT SEEN\n", b.frame, (int)b.target_id);
        }
    }

    vision_stop();
    vision_cleanup();
    mailbox_destroy(&click);
    mailbox_destroy(&reid);
    mailbox_destroy(&to_behaviour);
    mailbox_destroy(&to_web);
    mailbox_destroy(&to_reid);
    return 0;
}

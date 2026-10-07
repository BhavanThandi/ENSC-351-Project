/*
 * vision_to_web.h - Vision -> Web
 *
 * Every detected person's box, for the overlay on the video stream.
 * State interface: Vision publishes this once per processed frame.
 */
#ifndef INTERFACES_VISION_TO_WEB_H
#define INTERFACES_VISION_TO_WEB_H

#include <stdint.h>

#include "interfaces/interfaces_common.h"

typedef struct {
    uint32_t frame;                  /* camera frame number the boxes belong to */
    int32_t target_id;               /* current target, PERSON_ID_NONE if none */
    uint32_t count;                  /* number of valid entries in boxes[] (0..MAX_PEOPLE) */
    person_box_t boxes[MAX_PEOPLE];
} vision_to_web_t;

#endif /* INTERFACES_VISION_TO_WEB_H */

/*
 * vision_to_behaviour.h - Vision -> Behaviour
 *
 * Where the locked target is in the image and how far away it is.
 * State interface: Vision publishes this once per processed frame.
 */
#ifndef INTERFACES_VISION_TO_BEHAVIOUR_H
#define INTERFACES_VISION_TO_BEHAVIOUR_H

#include <stdbool.h>
#include <stdint.h>

#include "interfaces/interfaces_common.h"

typedef struct {
    uint32_t frame;       /* camera frame number this result came from */
    int32_t target_id;    /* ID of the locked target, PERSON_ID_NONE if nobody is locked */
    bool target_detected; /* true: target visible in this frame; false: lost */

    /* The fields below are only meaningful when target_detected is true.
     * They describe the centre of the target's bounding box. */
    float offset_x;   /* -1 = left edge, 0 = image centre, +1 = right edge */
    float offset_y;   /* -1 = bottom edge, 0 = image centre, +1 = top edge
                       * (positive = target above centre -> pitch the camera up) */
    float distance_m; /* estimated distance to the target (m) */
} vision_to_behaviour_t;

#endif /* INTERFACES_VISION_TO_BEHAVIOUR_H */

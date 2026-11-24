/*
 * vision_to_reid.h - Vision -> Re-identification
 *
 * Every detected person's box plus an image crop of them, so Re-ID can build
 * and compare appearance signatures.
 * State interface: Vision publishes this once per processed frame.
 *
 * WHAT THE CROP SHOWS
 * While people are found by the AprilTag worn on their chest, `box` is the
 * tag's box (the same box Web and Behaviour get), but the crop is the person's
 * torso around and below it: 2.5 tag widths wide, centred on the tag, from the
 * tag's top edge down to 3 tag heights below its bottom edge, cut off at the
 * image edges. The tag itself is in the top part of the crop. So the crop is
 * bigger than `box` and usually taller than wide.
 *
 * MEMORY OWNERSHIP OF CROPS
 * The mailbox copies this struct, but only copies the crop *pointers*, not the
 * pixels. So:
 *   - Vision owns the pixel memory. Re-ID must never free or write to it.
 *   - Vision keeps crop buffers in a ring of VISION_REID_CROP_LIFETIME_FRAMES
 *     frames. The pixels for frame N stay valid until Vision publishes frame
 *     N + VISION_REID_CROP_LIFETIME_FRAMES, then get overwritten.
 *   - Re-ID must copy the pixels it needs (or finish computing its signature)
 *     before then. Crops are small, so copying right after reading is easiest.
 *   - Re-ID can compare msg.frame with a newer vision_to_reid_t frame number to
 *     check it hasn't fallen too far behind.
 * The pointers only work inside this one process.
 */
#ifndef INTERFACES_VISION_TO_REID_H
#define INTERFACES_VISION_TO_REID_H

#include <stdint.h>

#include "interfaces/interfaces_common.h"

/* How many frames a crop pointer stays valid after it's published (see above). */
#define VISION_REID_CROP_LIFETIME_FRAMES 8

typedef struct {
    const uint8_t *pixels; /* RGB888 (3 bytes per pixel, R first), row by row. NULL = no crop */
    uint16_t width;        /* pixels */
    uint16_t height;       /* pixels */
    uint32_t stride;       /* bytes from one row to the next (>= width * 3) */
} image_crop_t;

typedef struct {
    person_box_t box;  /* box.id is the tracking ID; the tag's box (see above) */
    image_crop_t crop; /* the person's torso below the tag (see above), longest side <= 128 px */
} reid_person_t;

typedef struct {
    uint32_t frame;                   /* camera frame number */
    int32_t target_id;                /* current target, PERSON_ID_NONE if none */
    uint32_t count;                   /* number of valid entries in people[] (0..MAX_PEOPLE) */
    reid_person_t people[MAX_PEOPLE];
} vision_to_reid_t;

#endif /* INTERFACES_VISION_TO_REID_H */

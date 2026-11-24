/*
 * marker.h - find AprilTag markers (tag36h11) in a grey image.
 *
 * Used instead of person detection until the TI detector is available: the
 * person to follow wears a printed tag, and the tag's box goes through the
 * same tracker and distance code a person's box would.
 *
 * Uses the AprilTag C library in third_party/apriltag (BSD 2-Clause,
 * University of Michigan / AprilRobotics).
 */
#ifndef VISION_MARKER_H
#define VISION_MARKER_H

#include <stdint.h>

#include "interfaces/interfaces_common.h"

/* Side length of the printed tag's black square, in metres (5 in). */
#define MARKER_TAG_SIZE_M 0.127f

/* Ignore detections the library is less sure of than this (0 = no filter). */
#define MARKER_MIN_MARGIN 20.0f

typedef struct {
    int32_t tag_id;   /* number encoded in the tag */
    float margin;     /* library's confidence; higher is better */
    person_box_t box; /* upright box around the tag, normalised 0..1; box.id is PERSON_ID_NONE */
    float side_px;    /* side of the tag's black square in pixels, from its corners
                       * (right for a tag turned in the image too; use it for distance) */
} marker_hit_t;

typedef struct marker_detector marker_detector_t;

/* quad_decimate: 1.0 = full resolution (slow, finds small tags), 2.0 = half
 * resolution (faster). Returns NULL on failure. */
marker_detector_t *marker_create(float quad_decimate);
void marker_destroy(marker_detector_t *d);

/* Find tags in a width x height 8-bit grey image (no row padding). Writes up
 * to max_hits results and returns how many were written. */
int marker_detect(marker_detector_t *d, const uint8_t *gray, int width, int height,
                  marker_hit_t *hits, int max_hits);

#endif /* VISION_MARKER_H */

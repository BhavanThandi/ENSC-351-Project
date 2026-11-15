/*
 * geometry.h - what a box tells us about the person: where they are in the
 * image (steering offsets) and how far away they are.
 *
 * Distance uses the pinhole-camera relation:
 *   distance = focal_px * real_height_m / box_height_px
 * focal_px is found once by calibration: stand at a known distance, measure
 * the box height, and solve the same equation for focal_px.
 */
#ifndef VISION_GEOMETRY_H
#define VISION_GEOMETRY_H

#include <stdbool.h>

#include "interfaces/interfaces_common.h"

/* Horizontal offset of the box centre: -1 = far left, 0 = centred, +1 = far right. */
float geom_offset_x(const person_box_t *b);

/* Vertical offset of the box centre: -1 = bottom, 0 = centred, +1 = top. */
float geom_offset_y(const person_box_t *b);

/* Focal length in pixels from one calibration shot. Returns 0 on bad input. */
float geom_focal_px(float box_h_norm, float image_h_px, float known_dist_m,
                    float person_h_m);

/* Distance in metres to a person of person_h_m whose box is box_h_norm tall.
 * Returns 0 if the inputs are not usable. */
float geom_distance_m(float focal_px, float person_h_m, float box_h_norm,
                      float image_h_px);

/* Exponential smoothing so the distance does not jitter frame to frame. */
typedef struct {
    float value;
    bool primed; /* false until the first sample */
} dist_filter_t;

void dist_filter_init(dist_filter_t *f);
/* alpha 0..1: bigger follows new samples faster. Returns the smoothed value. */
float dist_filter_update(dist_filter_t *f, float sample, float alpha);
/* Forget the history (call when the target changes or is lost). */
void dist_filter_reset(dist_filter_t *f);

#endif /* VISION_GEOMETRY_H */

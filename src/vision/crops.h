/*
 * crops.h - small RGB pictures of each detected person, for Re-ID.
 *
 * Re-ID (vision_to_reid.h) wants an RGB888 crop for every box. We make them
 * from the raw Bayer frame and keep the pixels in a ring of buffers, so a
 * crop stays valid for VISION_REID_CROP_LIFETIME_FRAMES frames after the frame
 * it came from is published (Re-ID only receives pointers, not copies).
 *
 * Crops are shrunk so their longest side is at most CROP_MAX_SIDE pixels.
 * Colours are not white-balanced: with the sensor's raw output they lean
 * green, the same for every person.
 */
#ifndef VISION_CROPS_H
#define VISION_CROPS_H

#include <stdint.h>

#include "interfaces/interfaces_common.h"
#include "interfaces/vision_to_reid.h"

#define CROP_MAX_SIDE 128

typedef struct crops crops_t;

/* Allocate the ring. Returns NULL if out of memory. */
crops_t *crops_create(void);
void crops_destroy(crops_t *c);

/*
 * Make a crop for each of the n boxes (n <= MAX_PEOPLE) of camera frame
 * `frame`, from the raw 8-bit RGGB image raw (width x height, no row padding).
 * out[i] describes box i's crop; out[i].pixels is NULL if the box is too small
 * or off the image. Pixels stay valid until frame + VISION_REID_CROP_LIFETIME_FRAMES
 * has been published.
 */
void crops_fill(crops_t *c, uint32_t frame, const uint8_t *raw, int width, int height,
                const person_box_t *boxes, int n, image_crop_t *out);

#endif /* VISION_CROPS_H */

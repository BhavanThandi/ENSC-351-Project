/*
 * crops.h - small RGB pictures of each detected person, for Re-ID.
 *
 * Re-ID (vision_to_reid.h) wants an RGB888 crop for every box. We make them
 * from the raw Bayer frame and keep the pixels in a ring of buffers, so a
 * crop stays valid for VISION_REID_CROP_LIFETIME_FRAMES frames after the frame
 * it came from is published (Re-ID only receives pointers, not copies).
 *
 * While people are found by the tag on their chest, the crop is of their
 * torso, not the tag (every tag looks alike to a colour histogram):
 * crops_torso_box() turns a tag box into the region to crop.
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

/* Torso region around a tag worn on the chest, in tag sizes: CROP_TORSO_WIDTH
 * tag widths wide (centred on the tag), from the tag's top edge down to
 * CROP_TORSO_BELOW tag heights below its bottom edge. */
#define CROP_TORSO_WIDTH 2.5f
#define CROP_TORSO_BELOW 3.0f

typedef struct crops crops_t;

/* The torso region for a tag box (both normalised 0..1), clamped to the image.
 * Keeps the tag's id. */
person_box_t crops_torso_box(const person_box_t *tag);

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

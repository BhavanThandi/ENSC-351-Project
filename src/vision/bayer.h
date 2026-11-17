/*
 * bayer.h - turn the camera's raw frame into a grey image.
 *
 * The IMX219 gives raw "Bayer" data: every pixel holds only one colour, in a
 * repeating 2x2 pattern (RGGB: red, green / green, blue). Without the TI ISP
 * we have no colour processing, but for finding black-and-white markers a
 * plain grey image is enough.
 */
#ifndef VISION_BAYER_H
#define VISION_BAYER_H

#include <stdint.h>

/*
 * Grey = average of the 2x2 block starting at each pixel. Any 2x2 block of an
 * RGGB image holds one red, two green and one blue sample, so the result does
 * not depend on which colour the pixel itself is. Full resolution: gray has
 * the same width and height as raw (both 8-bit, no row padding).
 */
void bayer_rggb8_to_gray(const uint8_t *raw, int width, int height, uint8_t *gray);

/*
 * Shrink the raw frame to an RGB888 picture of out_w x out_h pixels (3 bytes
 * per pixel, R first, row by row, no padding). Each output pixel takes the
 * colour of one 2x2 Bayer block, so the picture is not white-balanced (it
 * leans green).
 */
void bayer_rggb8_to_rgb_scaled(const uint8_t *raw, int width, int height,
                               uint8_t *rgb, int out_w, int out_h);

#endif /* VISION_BAYER_H */

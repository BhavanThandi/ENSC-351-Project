/*
 * jpeg_encode.h - turns an RGB picture into a JPEG in memory.
 *
 * Uses the JPEG writer from stb_image_write (third_party/stb), so nothing has to be installed
 * on the board. Baseline JPEG, with 4:2:0 colour at quality 90 and below; any browser can show it.
 */
#ifndef WEB_JPEG_ENCODE_H
#define WEB_JPEG_ENCODE_H

#include <stddef.h>
#include <stdint.h>

#define JPEG_ENCODE_QUALITY 70 /* what the video uses: ~25-60 KB for a 640x360 camera picture */

/*
 * Encode a width x height RGB888 picture (3 bytes per pixel, R first, row by row, no padding)
 * at quality 1..100 into out. Returns the JPEG's size, or 0 if the arguments are bad or the
 * JPEG would not fit in cap bytes. Safe to call from several threads at once.
 */
size_t jpeg_encode_rgb(const uint8_t *rgb, int width, int height, int quality, uint8_t *out,
                       size_t cap);

#endif /* WEB_JPEG_ENCODE_H */

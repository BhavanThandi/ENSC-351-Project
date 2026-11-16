#include "vision/bayer.h"

void bayer_rggb8_to_gray(const uint8_t *raw, int width, int height, uint8_t *gray)
{
    for (int y = 0; y < height; y++) {
        /* At the bottom/right edge, reuse the last row/column. */
        int y2 = (y + 1 < height) ? y + 1 : y;
        for (int x = 0; x < width; x++) {
            int x2 = (x + 1 < width) ? x + 1 : x;
            int sum = raw[y * width + x] + raw[y * width + x2] +
                      raw[y2 * width + x] + raw[y2 * width + x2];
            gray[y * width + x] = (uint8_t)(sum / 4);
        }
    }
}

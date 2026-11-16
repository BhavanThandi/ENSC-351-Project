#include "vision/bayer.h"

#include <stddef.h>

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

void bayer_rggb8_to_rgb_scaled(const uint8_t *raw, int width, int height,
                               uint8_t *rgb, int out_w, int out_h)
{
    for (int oy = 0; oy < out_h; oy++) {
        /* Source block: rounded down to an even row/column, so it starts on a red pixel. */
        int by = (oy * height / out_h) & ~1;
        if (by + 1 >= height) by = height - 2;
        for (int ox = 0; ox < out_w; ox++) {
            int bx = (ox * width / out_w) & ~1;
            if (bx + 1 >= width) bx = width - 2;
            uint8_t *px = rgb + ((size_t)oy * out_w + ox) * 3;
            px[0] = raw[by * width + bx];
            px[1] = (uint8_t)((raw[by * width + bx + 1] + raw[(by + 1) * width + bx]) / 2);
            px[2] = raw[(by + 1) * width + bx + 1];
        }
    }
}

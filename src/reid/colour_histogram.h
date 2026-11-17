#ifndef REID_COLOUR_HISTOGRAM_H
#define REID_COLOUR_HISTOGRAM_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#define HUE_BINS 16
#define SATURATION_BINS 4
#define GRAY_BINS 4
#define HISTOGRAM_BINS (HUE_BINS * SATURATION_BINS + GRAY_BINS)

typedef struct {
    float bins[HISTOGRAM_BINS];
} colour_histogram_t;

/* Same fixed-point HSV bins as the standalone tracker. */
static inline int colour_bin(const uint8_t *rgb)
{
    int r = rgb[0];
    int g = rgb[1];
    int b = rgb[2];
    int high = r > g ? r : g;
    int low = r < g ? r : g;
    high = high > b ? high : b;
    low = low < b ? low : b;
    int delta = high - low;
    int saturation = high ? 255 * delta / high : 0;

    if (saturation < 30 || high < 32) {
        return HUE_BINS * SATURATION_BINS + high / 64;
    }

    int hue;
    if (high == r) {
        hue = 256 * (g - b) / delta;
    } else if (high == g) {
        hue = 512 + 256 * (b - r) / delta;
    } else {
        hue = 1024 + 256 * (r - g) / delta;
    }
    if (hue < 0) {
        hue += 1536;
    }
    return hue * HUE_BINS / 1536 * SATURATION_BINS + saturation / 64;
}

static inline colour_histogram_t colour_histogram(const uint8_t *pixels, size_t stride,
                                                   unsigned width, unsigned height)
{
    colour_histogram_t histogram = { 0 };
    unsigned longest_side = width > height ? width : height;
    unsigned step = (longest_side + 31u) / 32u;
    unsigned samples = 0;

    for (unsigned y = 0; y < height; y += step) {
        const uint8_t *row = pixels + (size_t)y * stride;
        for (unsigned x = 0; x < width; x += step) {
            ++histogram.bins[colour_bin(row + (size_t)x * 3u)];
            ++samples;
        }
    }
    for (size_t bin = 0; bin < HISTOGRAM_BINS; ++bin) {
        histogram.bins[bin] /= (float)samples;
    }
    return histogram;
}

static inline double histogram_similarity(const colour_histogram_t *a,
                                          const colour_histogram_t *b)
{
    double score = 0.0;
    for (size_t bin = 0; bin < HISTOGRAM_BINS; ++bin) {
        score += sqrt((double)a->bins[bin] * b->bins[bin]);
    }
    return score;
}

#endif

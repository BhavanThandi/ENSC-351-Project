/*
 * test_jpeg_encode.c - the JPEG encoder wrapper: a 640x360 picture comes out as a well-formed
 * baseline JPEG (FFD8 ... FFD9, SOF0 with the right size, tables and scan present, correct byte
 * stuffing) of a sensible size; bad arguments and a too-small buffer give 0. Also prints how
 * long one frame takes to encode (the video thread does up to 15 a second).
 */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common/time_util.h"
#include "web/jpeg_encode.h"
#include "web/web.h"
#include "test_util.h"

#define W WEB_VIDEO_W
#define H WEB_VIDEO_H
#define CAP (512 * 1024)

/* Something camera-like: a gradient background, a few solid "people", and some sensor noise. */
static void make_picture(uint8_t *rgb, int noise)
{
    uint32_t lcg = 12345;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            uint8_t *p = rgb + ((size_t)y * W + x) * 3;
            int r = 60 + x * 100 / W, g = 90 + y * 80 / H, b = 120;
            if (x > 100 && x < 180 && y > 80 && y < 330) {
                r = 200, g = 40, b = 40;
            }
            if (x > 400 && x < 460 && y > 120 && y < 300) {
                r = 30, g = 120, b = 200;
            }
            lcg = lcg * 1103515245u + 12345u;
            int n = noise ? (int)((lcg >> 16) % (2 * noise + 1)) - noise : 0;
            p[0] = (uint8_t)(r + n < 0 ? 0 : r + n > 255 ? 255 : r + n);
            p[1] = (uint8_t)(g + n < 0 ? 0 : g + n > 255 ? 255 : g + n);
            p[2] = (uint8_t)(b + n < 0 ? 0 : b + n > 255 ? 255 : b + n);
        }
    }
}

/* Walk the marker segments up to the scan; check the frame header and the entropy-coded data. */
static void check_jpeg(const uint8_t *j, size_t len, int want_w, int want_h)
{
    CHECK(len > 4);
    CHECK(j[0] == 0xFF && j[1] == 0xD8);             /* SOI */
    CHECK(j[len - 2] == 0xFF && j[len - 1] == 0xD9); /* EOI */

    bool sof0 = false, dqt = false, dht = false;
    size_t i = 2;
    for (;;) {
        CHECK(i + 4 <= len && j[i] == 0xFF);
        uint8_t marker = j[i + 1];
        size_t seg = (size_t)j[i + 2] << 8 | j[i + 3];
        CHECK(seg >= 2 && i + 2 + seg <= len);
        if (marker == 0xC0) { /* SOF0: baseline */
            CHECK(seg == 17);  /* 8 + 3 components x 3 */
            CHECK(j[i + 4] == 8);
            int h = j[i + 5] << 8 | j[i + 6];
            int w = j[i + 7] << 8 | j[i + 8];
            CHECK(w == want_w && h == want_h);
            CHECK(j[i + 9] == 3); /* colour */
            sof0 = true;
        }
        CHECK(marker != 0xC1 && marker != 0xC2); /* not extended or progressive */
        dqt |= marker == 0xDB;
        dht |= marker == 0xC4;
        i += 2 + seg;
        if (marker == 0xDA) { /* SOS: entropy-coded data follows */
            break;
        }
    }
    CHECK(sof0 && dqt && dht);

    /* In the scan, every 0xFF must be stuffed (FF00) or a restart marker, until the final EOI. */
    for (; i < len - 2; i++) {
        if (j[i] == 0xFF) {
            CHECK(j[i + 1] == 0x00 || (j[i + 1] >= 0xD0 && j[i + 1] <= 0xD7));
            i++;
        }
    }
}

int main(void)
{
    uint8_t *rgb = malloc((size_t)W * H * 3);
    uint8_t *out = malloc(CAP);
    CHECK(rgb != NULL && out != NULL);

    /* clean picture */
    make_picture(rgb, 0);
    size_t clean = jpeg_encode_rgb(rgb, W, H, JPEG_ENCODE_QUALITY, out, CAP);
    check_jpeg(out, clean, W, H);
    CHECK(clean > 2000 && clean < 60000);

    /* with sensor noise: bigger, still well under Web's 512 KB limit */
    make_picture(rgb, 12);
    size_t noisy = jpeg_encode_rgb(rgb, W, H, JPEG_ENCODE_QUALITY, out, CAP);
    check_jpeg(out, noisy, W, H);
    CHECK(noisy > clean && noisy < 200000);

    /* lower quality = smaller */
    size_t low = jpeg_encode_rgb(rgb, W, H, 30, out, CAP);
    check_jpeg(out, low, W, H);
    CHECK(low < noisy);

    /* other sizes, including ones that are not a multiple of the 16x16 block */
    size_t small = jpeg_encode_rgb(rgb, 33, 17, 70, out, CAP);
    check_jpeg(out, small, 33, 17);

    /* bad arguments */
    CHECK(jpeg_encode_rgb(NULL, W, H, 70, out, CAP) == 0);
    CHECK(jpeg_encode_rgb(rgb, W, H, 70, NULL, CAP) == 0);
    CHECK(jpeg_encode_rgb(rgb, 0, H, 70, out, CAP) == 0);
    CHECK(jpeg_encode_rgb(rgb, W, -1, 70, out, CAP) == 0);
    CHECK(jpeg_encode_rgb(rgb, W, H, 0, out, CAP) == 0);
    CHECK(jpeg_encode_rgb(rgb, W, H, 101, out, CAP) == 0);
    CHECK(jpeg_encode_rgb(rgb, W, H, 70, out, 0) == 0);

    /* too small a buffer: refused, and nothing written past its end */
    memset(out, 0xEE, CAP);
    CHECK(jpeg_encode_rgb(rgb, W, H, 70, out, 1000) == 0);
    for (size_t k = 1000; k < 2000; k++) {
        CHECK(out[k] == 0xEE);
    }

    /* speed */
    const int runs = 20;
    uint64_t t0 = time_now_ns();
    for (int r = 0; r < runs; r++) {
        CHECK(jpeg_encode_rgb(rgb, W, H, JPEG_ENCODE_QUALITY, out, CAP) == noisy);
    }
    double ms = (double)(time_now_ns() - t0) / runs / 1e6;
    printf("jpeg_encode: %dx%d at quality %d: clean %zu bytes, noisy %zu bytes, %.2f ms per frame\n",
           W, H, JPEG_ENCODE_QUALITY, clean, noisy, ms);

    free(rgb);
    free(out);
    printf("test_jpeg_encode: all passed\n");
    return 0;
}

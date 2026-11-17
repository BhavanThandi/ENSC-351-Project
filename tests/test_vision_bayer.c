#include <stdio.h>
#include <string.h>

#include "vision/bayer.h"

static int failures;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

int main(void)
{
    enum { W = 8, H = 6 };
    uint8_t raw[W * H];
    uint8_t gray[W * H];

    /* Flat image stays flat, including at the edges. */
    memset(raw, 100, sizeof raw);
    bayer_rggb8_to_gray(raw, W, H, gray);
    for (int i = 0; i < W * H; i++) CHECK(gray[i] == 100);

    /* R=40, G=100, B=60: every pixel away from the edge averages the same,
     * whichever colour that pixel is. (40 + 100 + 100 + 60) / 4 = 75 */
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            int even_x = (x % 2 == 0), even_y = (y % 2 == 0);
            raw[y * W + x] = even_y ? (even_x ? 40 : 100) : (even_x ? 100 : 60);
        }
    }
    bayer_rggb8_to_gray(raw, W, H, gray);
    for (int y = 0; y < H - 1; y++)
        for (int x = 0; x < W - 1; x++) CHECK(gray[y * W + x] == 75);

    /* A bright left half and dark right half keeps its edge. */
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) raw[y * W + x] = (x < 4) ? 200 : 20;
    bayer_rggb8_to_gray(raw, W, H, gray);
    CHECK(gray[2 * W + 1] == 200);
    CHECK(gray[2 * W + 6] == 20);

    /* Scaled RGB: R=40, G=100, B=60 everywhere comes out as (40, 100, 60). */
    enum { BW = 16, BH = 12, OW = 8, OH = 6 };
    uint8_t braw[BW * BH];
    uint8_t rgb[OW * OH * 3];
    for (int y = 0; y < BH; y++)
        for (int x = 0; x < BW; x++) {
            int even_x = (x % 2 == 0), even_y = (y % 2 == 0);
            braw[y * BW + x] = even_y ? (even_x ? 40 : 100) : (even_x ? 100 : 60);
        }
    bayer_rggb8_to_rgb_scaled(braw, BW, BH, rgb, OW, OH);
    for (int i = 0; i < OW * OH; i++) {
        CHECK(rgb[i * 3] == 40 && rgb[i * 3 + 1] == 100 && rgb[i * 3 + 2] == 60);
    }

    if (failures == 0) printf("vision bayer: all tests passed\n");
    return failures ? 1 : 0;
}

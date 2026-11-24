#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vision/crops.h"

static int failures;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

enum { W = 640, H = 480 };

/* RGGB image of one flat colour. */
static void fill_raw(uint8_t *raw, uint8_t r, uint8_t g, uint8_t b)
{
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            int ex = (x % 2 == 0), ey = (y % 2 == 0);
            raw[y * W + x] = ey ? (ex ? r : g) : (ex ? g : b);
        }
    }
}

static int crop_is_colour(const image_crop_t *c, uint8_t r, uint8_t g, uint8_t b)
{
    for (int y = 0; y < c->height; y++) {
        for (int x = 0; x < c->width; x++) {
            const uint8_t *px = c->pixels + (size_t)y * c->stride + (size_t)x * 3;
            if (px[0] != r || px[1] != g || px[2] != b) {
                return 0;
            }
        }
    }
    return 1;
}

int main(void)
{
    uint8_t *raw = malloc((size_t)W * H);
    crops_t *c = crops_create();
    CHECK(c != NULL);
    image_crop_t out[MAX_PEOPLE];

    /* A small box keeps its size and gets the right colours. */
    person_box_t small = { 1, 0.25f, 0.25f, 0.125f, 0.25f }; /* 80 x 120 px */
    fill_raw(raw, 200, 100, 50);
    crops_fill(c, 1, raw, W, H, &small, 1, out);
    CHECK(out[0].pixels != NULL);
    CHECK(out[0].width == 80 && out[0].height == 120);
    CHECK(out[0].stride == 80 * 3);
    CHECK(crop_is_colour(&out[0], 200, 100, 50));

    /* A big box is shrunk to CROP_MAX_SIDE on its longest side, same shape. */
    person_box_t big = { 2, 0.0f, 0.0f, 0.5f, 1.0f }; /* 320 x 480 px */
    crops_fill(c, 2, raw, W, H, &big, 1, out);
    CHECK(out[0].pixels != NULL);
    CHECK(out[0].height == CROP_MAX_SIDE);
    CHECK(out[0].width == 320 * CROP_MAX_SIDE / 480);
    CHECK(crop_is_colour(&out[0], 200, 100, 50));

    /* Tiny or empty boxes give no crop; boxes hanging off the edge are clamped. */
    person_box_t tiny = { 3, 0.5f, 0.5f, 0.001f, 0.001f };
    crops_fill(c, 3, raw, W, H, &tiny, 1, out);
    CHECK(out[0].pixels == NULL);
    person_box_t edge = { 4, 0.9f, 0.9f, 0.5f, 0.5f };
    crops_fill(c, 4, raw, W, H, &edge, 1, out);
    CHECK(out[0].pixels != NULL && out[0].width <= 64 && out[0].height <= 48);

    /* Several people in one frame get separate buffers. */
    person_box_t two[2] = { small, small };
    two[1].x = 0.6f;
    crops_fill(c, 5, raw, W, H, two, 2, out);
    CHECK(out[0].pixels != NULL && out[1].pixels != NULL && out[0].pixels != out[1].pixels);

    /* Lifetime: a crop made for frame F is untouched while frames up to
     * F + VISION_REID_CROP_LIFETIME_FRAMES are made after it. */
    fill_raw(raw, 200, 100, 50);
    crops_fill(c, 100, raw, W, H, &small, 1, out);
    image_crop_t first = out[0];
    fill_raw(raw, 10, 20, 30);
    for (uint32_t f = 101; f <= 100 + VISION_REID_CROP_LIFETIME_FRAMES; f++) {
        crops_fill(c, f, raw, W, H, &small, 1, out);
        CHECK(crop_is_colour(&first, 200, 100, 50));
    }
    /* ...and is reused after that. */
    crops_fill(c, 100 + VISION_REID_CROP_LIFETIME_FRAMES + 1, raw, W, H, &small, 1, out);
    CHECK(out[0].pixels == first.pixels);

    /* Torso region: 2.5 tag widths wide, centred on the tag; from the tag's top
     * to 3 tag heights below its bottom. Keeps the ID. */
    person_box_t tag = { 7, 0.45f, 0.2f, 0.1f, 0.1f };
    person_box_t torso = crops_torso_box(&tag);
    CHECK(torso.id == 7);
    CHECK(fabsf(torso.x - 0.375f) < 1e-5f && fabsf(torso.w - 0.25f) < 1e-5f);
    CHECK(fabsf(torso.y - 0.2f) < 1e-5f && fabsf(torso.h - 0.4f) < 1e-5f);
    /* Near the edges it is clamped to the image. */
    person_box_t corner = { 8, 0.92f, 0.8f, 0.06f, 0.1f };
    torso = crops_torso_box(&corner);
    CHECK(torso.x >= 0.0f && torso.y >= 0.0f);
    CHECK(fabsf(torso.x + torso.w - 1.0f) < 1e-5f && fabsf(torso.y + torso.h - 1.0f) < 1e-5f);
    CHECK(fabsf(torso.x - (0.95f - 0.075f)) < 1e-5f && fabsf(torso.y - 0.8f) < 1e-5f);

    crops_destroy(c);
    crops_destroy(NULL);
    free(raw);
    if (failures == 0) printf("vision crops: all tests passed\n");
    return failures ? 1 : 0;
}

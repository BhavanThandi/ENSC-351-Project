#include "vision/crops.h"

#include <stdlib.h>

/* One more slot than the lifetime, so the slot being written is never one
 * that Re-ID may still be reading. */
#define RING_SLOTS (VISION_REID_CROP_LIFETIME_FRAMES + 1)
#define SLOT_BYTES ((size_t)CROP_MAX_SIDE * CROP_MAX_SIDE * 3)

struct crops {
    uint8_t *pixels; /* RING_SLOTS * MAX_PEOPLE * SLOT_BYTES */
};

crops_t *crops_create(void)
{
    crops_t *c = calloc(1, sizeof(*c));
    if (c == NULL) {
        return NULL;
    }
    c->pixels = calloc((size_t)RING_SLOTS * MAX_PEOPLE, SLOT_BYTES);
    if (c->pixels == NULL) {
        free(c);
        return NULL;
    }
    return c;
}

void crops_destroy(crops_t *c)
{
    if (c == NULL) {
        return;
    }
    free(c->pixels);
    free(c);
}

static float clamp_f(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

person_box_t crops_torso_box(const person_box_t *tag)
{
    float cx = tag->x + 0.5f * tag->w;
    float x0 = clamp_f(cx - 0.5f * CROP_TORSO_WIDTH * tag->w, 0.0f, 1.0f);
    float x1 = clamp_f(cx + 0.5f * CROP_TORSO_WIDTH * tag->w, 0.0f, 1.0f);
    float y0 = clamp_f(tag->y, 0.0f, 1.0f);
    float y1 = clamp_f(tag->y + (1.0f + CROP_TORSO_BELOW) * tag->h, 0.0f, 1.0f);
    person_box_t torso = { tag->id, x0, y0, x1 - x0, y1 - y0 };
    return torso;
}

static int clamp_int(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

void crops_fill(crops_t *c, uint32_t frame, const uint8_t *raw, int width, int height,
                const person_box_t *boxes, int n, image_crop_t *out)
{
    uint8_t *slot = c->pixels + (size_t)(frame % RING_SLOTS) * MAX_PEOPLE * SLOT_BYTES;

    for (int i = 0; i < n; i++) {
        out[i] = (image_crop_t){ 0 };

        /* Box in image pixels, clamped to the image. */
        int x0 = clamp_int((int)(boxes[i].x * (float)width), 0, width);
        int y0 = clamp_int((int)(boxes[i].y * (float)height), 0, height);
        int x1 = clamp_int((int)((boxes[i].x + boxes[i].w) * (float)width), 0, width);
        int y1 = clamp_int((int)((boxes[i].y + boxes[i].h) * (float)height), 0, height);
        int sw = x1 - x0;
        int sh = y1 - y0;
        if (sw < 4 || sh < 4) {
            continue; /* too small to be a crop */
        }

        /* Output size: shrink so the longest side is CROP_MAX_SIDE at most. */
        int ow = sw, oh = sh;
        int longest = sw > sh ? sw : sh;
        if (longest > CROP_MAX_SIDE) {
            ow = sw * CROP_MAX_SIDE / longest;
            oh = sh * CROP_MAX_SIDE / longest;
            if (ow < 1) ow = 1;
            if (oh < 1) oh = 1;
        }

        uint8_t *dst = slot + (size_t)i * SLOT_BYTES;
        for (int oy = 0; oy < oh; oy++) {
            for (int ox = 0; ox < ow; ox++) {
                /* Source position, rounded down to the start of a 2x2 Bayer block
                 * (R G / G B), which holds one full colour. */
                int bx = (x0 + ox * sw / ow) & ~1;
                int by = (y0 + oy * sh / oh) & ~1;
                if (bx + 1 >= width) bx = width - 2;
                if (by + 1 >= height) by = height - 2;
                uint8_t *px = dst + ((size_t)oy * ow + ox) * 3;
                px[0] = raw[by * width + bx];                                   /* R */
                px[1] = (uint8_t)((raw[by * width + bx + 1] +
                                   raw[(by + 1) * width + bx]) / 2);            /* G */
                px[2] = raw[(by + 1) * width + bx + 1];                         /* B */
            }
        }

        out[i].pixels = dst;
        out[i].width = (uint16_t)ow;
        out[i].height = (uint16_t)oh;
        out[i].stride = (uint32_t)ow * 3;
    }
}

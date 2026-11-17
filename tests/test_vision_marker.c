#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "apriltag.h"
#include "common/image_u8.h"
#include "tag36h11.h"
#include "vision/marker.h"

static int failures;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

enum { W = 640, H = 480, SCALE = 12 };

/* Draw tag `id` (SCALE x bigger) onto a white image with its top-left at
 * (left, top). Reports the pixel extent of the black square drawn. */
static void draw_tag(uint8_t *img, int id, int left, int top, int *x0, int *y0,
                     int *x1, int *y1)
{
    apriltag_family_t *fam = tag36h11_create();
    image_u8_t *tag = apriltag_to_image(fam, (uint32_t)id);
    *x0 = W; *y0 = H; *x1 = -1; *y1 = -1;
    for (int ty = 0; ty < tag->height; ty++) {
        for (int tx = 0; tx < tag->width; tx++) {
            uint8_t v = tag->buf[ty * tag->stride + tx];
            uint8_t px = (v < 64) ? 0 : 255; /* grey "outside" cells become white */
            for (int dy = 0; dy < SCALE; dy++) {
                for (int dx = 0; dx < SCALE; dx++) {
                    int x = left + tx * SCALE + dx, y = top + ty * SCALE + dy;
                    img[y * W + x] = px;
                    if (px == 0) {
                        if (x < *x0) *x0 = x;
                        if (x > *x1) *x1 = x;
                        if (y < *y0) *y0 = y;
                        if (y > *y1) *y1 = y;
                    }
                }
            }
        }
    }
    image_u8_destroy(tag);
    tag36h11_destroy(fam);
}

int main(void)
{
    uint8_t *img = malloc((size_t)W * H);
    marker_hit_t hits[4];
    marker_detector_t *d = marker_create(1.0f);
    CHECK(d != NULL);

    /* Blank image: nothing found. */
    memset(img, 255, (size_t)W * H);
    CHECK(marker_detect(d, img, W, H, hits, 4) == 0);

    /* One tag (id 7) placed at a known spot: found, right id, right box. */
    memset(img, 255, (size_t)W * H);
    int x0, y0, x1, y1;
    draw_tag(img, 7, 200, 120, &x0, &y0, &x1, &y1);
    int n = marker_detect(d, img, W, H, hits, 4);
    CHECK(n == 1);
    if (n == 1) {
        CHECK(hits[0].tag_id == 7);
        CHECK(hits[0].box.id == PERSON_ID_NONE);
        float tol = 3.0f; /* pixels */
        CHECK(fabsf(hits[0].box.x * W - (float)x0) < tol);
        CHECK(fabsf(hits[0].box.y * H - (float)y0) < tol);
        CHECK(fabsf((hits[0].box.x + hits[0].box.w) * W - (float)(x1 + 1)) < tol);
        CHECK(fabsf((hits[0].box.y + hits[0].box.h) * H - (float)(y1 + 1)) < tol);
    }

    /* max_hits is respected. */
    CHECK(marker_detect(d, img, W, H, hits, 0) == 0);

    marker_destroy(d);
    free(img);
    if (failures == 0) printf("vision marker: all tests passed\n");
    return failures ? 1 : 0;
}

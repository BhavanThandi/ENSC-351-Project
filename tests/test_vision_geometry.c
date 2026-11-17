#include <math.h>
#include <stdio.h>

#include "vision/geometry.h"

static int failures;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)
#define NEAR(a, b) (fabsf((a) - (b)) < 1e-3f)

int main(void)
{
    /* Offsets */
    person_box_t centred = {1, 0.4f, 0.25f, 0.2f, 0.5f};
    CHECK(NEAR(geom_offset_x(&centred), 0.0f));
    CHECK(NEAR(geom_offset_y(&centred), 0.0f));
    person_box_t left = {1, 0.0f, 0.25f, 0.2f, 0.5f};
    CHECK(NEAR(geom_offset_x(&left), -0.8f));
    person_box_t right = {1, 0.8f, 0.25f, 0.2f, 0.5f};
    CHECK(NEAR(geom_offset_x(&right), 0.8f));
    person_box_t high = {1, 0.4f, 0.0f, 0.2f, 0.2f};
    CHECK(geom_offset_y(&high) > 0.0f);

    /* Calibration: 1.75 m person fills 57% of a 1080 px tall image at 4 m. */
    float f = geom_focal_px(0.57f, 1080.0f, 4.0f, 1.75f);
    CHECK(f > 0.0f);
    CHECK(NEAR(geom_distance_m(f, 1.75f, 0.57f, 1080.0f), 4.0f));
    /* Half the box height means twice as far. */
    CHECK(NEAR(geom_distance_m(f, 1.75f, 0.285f, 1080.0f), 8.0f));

    /* Bad inputs give 0, not a crash or infinity. */
    CHECK(geom_focal_px(0.0f, 1080.0f, 4.0f, 1.75f) == 0.0f);
    CHECK(geom_distance_m(f, 1.75f, 0.0f, 1080.0f) == 0.0f);
    CHECK(geom_distance_m(0.0f, 1.75f, 0.5f, 1080.0f) == 0.0f);

    /* Smoothing */
    dist_filter_t d;
    dist_filter_init(&d);
    CHECK(NEAR(dist_filter_update(&d, 4.0f, 0.3f), 4.0f)); /* first sample */
    CHECK(NEAR(dist_filter_update(&d, 5.0f, 0.3f), 4.3f));
    dist_filter_reset(&d);
    CHECK(NEAR(dist_filter_update(&d, 2.0f, 0.3f), 2.0f));

    if (failures == 0) printf("vision geometry: all tests passed\n");
    return failures ? 1 : 0;
}

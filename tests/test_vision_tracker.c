#include <math.h>
#include <stdio.h>

#include "vision/tracker.h"

static int failures;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static person_box_t mk(float x, float y, float w, float h)
{
    person_box_t b = {PERSON_ID_NONE, x, y, w, h};
    return b;
}

int main(void)
{
    person_box_t a = mk(0.1f, 0.1f, 0.2f, 0.4f);
    person_box_t b = mk(0.2f, 0.1f, 0.2f, 0.4f);
    CHECK(fabsf(box_iou(&a, &a) - 1.0f) < 1e-5f);
    CHECK(fabsf(box_iou(&a, &b) - (1.0f / 3.0f)) < 1e-4f); /* half overlap */
    person_box_t far = mk(0.7f, 0.5f, 0.1f, 0.1f);
    CHECK(box_iou(&a, &far) == 0.0f);

    tracker_t t;
    person_box_t out[MAX_PEOPLE];
    tracker_init(&t);

    /* Two people appear: IDs 1 and 2. */
    person_box_t d1[2] = {mk(0.1f, 0.2f, 0.2f, 0.5f), mk(0.6f, 0.2f, 0.2f, 0.5f)};
    CHECK(tracker_update(&t, d1, 2, out) == 2);
    int32_t left_id = -1, right_id = -1;
    for (int i = 0; i < 2; i++) {
        if (out[i].x < 0.5f) left_id = out[i].id; else right_id = out[i].id;
    }
    CHECK(left_id == 1 && right_id == 2);

    /* Both move a little, listed in the opposite order: IDs must stay. */
    person_box_t d2[2] = {mk(0.62f, 0.2f, 0.2f, 0.5f), mk(0.12f, 0.2f, 0.2f, 0.5f)};
    CHECK(tracker_update(&t, d2, 2, out) == 2);
    for (int i = 0; i < 2; i++) {
        if (out[i].x < 0.5f) CHECK(out[i].id == left_id);
        else CHECK(out[i].id == right_id);
    }

    /* Left person disappears for a few frames, then returns: same ID. */
    person_box_t only_right[1] = {mk(0.62f, 0.2f, 0.2f, 0.5f)};
    for (int i = 0; i < 5; i++) {
        CHECK(tracker_update(&t, only_right, 1, out) == 1);
        CHECK(out[0].id == right_id);
    }
    person_box_t back[2] = {mk(0.13f, 0.2f, 0.2f, 0.5f), mk(0.62f, 0.2f, 0.2f, 0.5f)};
    CHECK(tracker_update(&t, back, 2, out) == 2);
    for (int i = 0; i < 2; i++) {
        if (out[i].x < 0.5f) CHECK(out[i].id == left_id);
    }

    /* Gone for too long: forgotten, so a new person gets a new ID. */
    for (int i = 0; i < TRACKER_MAX_MISSED + 2; i++) {
        tracker_update(&t, only_right, 1, out);
    }
    person_box_t again[1] = {mk(0.13f, 0.2f, 0.2f, 0.5f)};
    CHECK(tracker_update(&t, again, 1, out) == 1);
    CHECK(out[0].id != left_id && out[0].id >= 1);

    /* No detections is fine. */
    CHECK(tracker_update(&t, NULL, 0, out) == 0);

    /* More people than MAX_PEOPLE: capped, no crash. */
    tracker_init(&t);
    person_box_t many[MAX_PEOPLE + 3];
    for (int i = 0; i < MAX_PEOPLE + 3; i++) {
        many[i] = mk(0.0f + 0.001f * (float)i, 0.0f, 0.05f, 0.05f);
        many[i].x = 0.07f * (float)i; /* spread out: no overlap */
        if (many[i].x > 0.9f) many[i].x = 0.9f;
    }
    CHECK(tracker_update(&t, many, MAX_PEOPLE + 3, out) <= MAX_PEOPLE);

    if (failures == 0) printf("vision tracker: all tests passed\n");
    return failures ? 1 : 0;
}

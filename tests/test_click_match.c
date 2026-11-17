/*
 * test_click_match.c - click -> person matching against the box history, and
 * the JSON the browser receives.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <json-c/json.h>

#include "web/click_match.h"
#include "web/web_messages.h"
#include "test_util.h"

static vision_to_web_t make_frame(uint32_t frame, float x1)
{
    vision_to_web_t v = { 0 };
    v.frame = frame;
    v.target_id = 1;
    v.count = 2;
    v.boxes[0] = (person_box_t){ .id = 1, .x = x1, .y = 0.2f, .w = 0.2f, .h = 0.6f };
    v.boxes[1] = (person_box_t){ .id = 2, .x = 0.7f, .y = 0.3f, .w = 0.1f, .h = 0.3f };
    return v;
}

static void test_match(void)
{
    box_history_t h;
    box_history_init(&h);
    CHECK(box_history_person_at(&h, 5, 0.5f, 0.5f) == PERSON_ID_NONE); /* empty history */

    /* person 1 walks right: x = 0.1 at frame 1, 0.4 at frame 2 */
    vision_to_web_t f1 = make_frame(1, 0.1f), f2 = make_frame(2, 0.4f);
    box_history_push(&h, &f1);
    box_history_push(&h, &f2);

    /* the click is checked against the frame that was on screen, not the newest */
    CHECK(box_history_person_at(&h, 1, 0.15f, 0.5f) == 1);
    CHECK(box_history_person_at(&h, 2, 0.15f, 0.5f) == PERSON_ID_NONE);
    CHECK(box_history_person_at(&h, 2, 0.45f, 0.5f) == 1);
    CHECK(box_history_person_at(&h, 2, 0.75f, 0.4f) == 2);

    /* empty space and the box edges */
    CHECK(box_history_person_at(&h, 2, 0.65f, 0.5f) == PERSON_ID_NONE);
    CHECK(box_history_person_at(&h, 2, 0.4f, 0.2f) == 1); /* top-left corner is inside */
    CHECK(box_history_person_at(&h, 2, 0.8f, 0.6f) == 2); /* bottom-right corner is inside */
    CHECK(box_history_person_at(&h, 2, 0.45f, 0.85f) == PERSON_ID_NONE);
}

static void test_frame_lookup(void)
{
    box_history_t h;
    box_history_init(&h);
    vision_to_web_t f10 = make_frame(10, 0.1f), f12 = make_frame(12, 0.3f);
    box_history_push(&h, &f10);
    box_history_push(&h, &f12);

    vision_to_web_t out;
    CHECK(box_history_find_frame(&h, 12, &out) && out.frame == 12);
    CHECK(box_history_find_frame(&h, 11, &out)); /* skipped frame: a close one is used */
    CHECK(box_history_find_frame(&h, 14, &out) && out.frame == 12);
    CHECK(!box_history_find_frame(&h, 40, &out)); /* far from anything stored */
    CHECK(!box_history_find_frame(&h, 3, &out));
}

static void test_ring_wraps(void)
{
    box_history_t h;
    box_history_init(&h);
    for (uint32_t i = 1; i <= BOX_HISTORY_FRAMES * 2 + 5; i++) {
        vision_to_web_t v = make_frame(i, 0.1f);
        box_history_push(&h, &v);
    }
    vision_to_web_t out;
    CHECK(h.count == BOX_HISTORY_FRAMES);
    CHECK(box_history_find_frame(&h, BOX_HISTORY_FRAMES * 2 + 5, &out));
    CHECK(!box_history_find_frame(&h, 10, &out)); /* old frames fell out */

    /* a bad count from the sender is clamped, never read past the array */
    vision_to_web_t bad = make_frame(999, 0.1f);
    bad.count = 5000;
    box_history_push(&h, &bad);
    CHECK(box_history_find_frame(&h, 999, &out) && out.count == MAX_PEOPLE);
}

static void test_boxes_json(void)
{
    vision_to_web_t v = make_frame(42, 0.25f);
    char json[1536];
    size_t n = web_build_boxes_json(&v, json, sizeof(json));
    CHECK(n > 0 && n == strlen(json));

    struct json_object *m = json_tokener_parse(json);
    CHECK(m != NULL);
    struct json_object *o;
    CHECK(json_object_object_get_ex(m, "type", &o) && strcmp(json_object_get_string(o), "boxes") == 0);
    CHECK(json_object_object_get_ex(m, "frame", &o) && json_object_get_int(o) == 42);
    CHECK(json_object_object_get_ex(m, "target_id", &o) && json_object_get_int(o) == 1);
    CHECK(json_object_object_get_ex(m, "boxes", &o) && json_object_array_length(o) == 2);
    struct json_object *b0 = json_object_array_get_idx(o, 0), *f;
    CHECK(json_object_object_get_ex(b0, "id", &f) && json_object_get_int(f) == 1);
    CHECK(json_object_object_get_ex(b0, "x", &f) && json_object_get_double(f) > 0.249 &&
          json_object_get_double(f) < 0.251);
    json_object_put(m);

    /* no people, and the largest message, both fit and parse */
    vision_to_web_t none = { .frame = 7, .target_id = PERSON_ID_NONE };
    n = web_build_boxes_json(&none, json, sizeof(json));
    CHECK(n > 0);
    m = json_tokener_parse(json);
    CHECK(m != NULL);
    CHECK(json_object_object_get_ex(m, "target_id", &o) && json_object_get_int(o) == -1);
    json_object_put(m);

    vision_to_web_t full = { .frame = 4000000000u, .target_id = 9, .count = MAX_PEOPLE };
    for (int i = 0; i < MAX_PEOPLE; i++) {
        full.boxes[i] = (person_box_t){ .id = 1000000 + i, .x = 0.123456f, .y = 0.5f, .w = 0.5f, .h = 0.5f };
    }
    n = web_build_boxes_json(&full, json, sizeof(json));
    CHECK(n > 0 && n < sizeof(json));
    m = json_tokener_parse(json);
    CHECK(m != NULL);
    json_object_put(m);

    /* a too-small buffer is reported, not overrun */
    char tiny[20];
    CHECK(web_build_boxes_json(&v, tiny, sizeof(tiny)) == 0);
}

static void test_status_json(void)
{
    web_status_t s = { .mode = WEB_MODE_FOLLOW, .set_distance_m = 1.5f, .person_height_m = 1.7f,
                       .target_id = 3, .have_vision = true, .video_ok = false, .clients = 2 };
    char json[512];
    size_t n = web_build_status_json(&s, json, sizeof(json));
    CHECK(n > 0 && n == strlen(json));

    struct json_object *m = json_tokener_parse(json), *o;
    CHECK(m != NULL);
    CHECK(json_object_object_get_ex(m, "type", &o) && strcmp(json_object_get_string(o), "status") == 0);
    CHECK(json_object_object_get_ex(m, "mode", &o) && strcmp(json_object_get_string(o), "FOLLOW") == 0);
    CHECK(json_object_object_get_ex(m, "target_id", &o) && json_object_get_int(o) == 3);
    CHECK(json_object_object_get_ex(m, "video", &o) && !json_object_get_boolean(o));
    CHECK(json_object_object_get_ex(m, "vision", &o) && json_object_get_boolean(o));
    CHECK(json_object_object_get_ex(m, "clients", &o) && json_object_get_int(o) == 2);
    /* values the Web module doesn't have must not be invented */
    CHECK(!json_object_object_get_ex(m, "battery_v", &o));
    CHECK(!json_object_object_get_ex(m, "tilt_deg", &o));
    CHECK(!json_object_object_get_ex(m, "distance_m", &o));
    json_object_put(m);

    char tiny[20];
    CHECK(web_build_status_json(&s, tiny, sizeof(tiny)) == 0);
}

/* One frame holding exactly the boxes given. */
static vision_to_web_t frame_with(uint32_t frame, const person_box_t *boxes, uint32_t n)
{
    vision_to_web_t v = { .frame = frame, .target_id = PERSON_ID_NONE, .count = n };
    for (uint32_t i = 0; i < n; i++) {
        v.boxes[i] = boxes[i];
    }
    return v;
}

static int32_t pick(const person_box_t *boxes, uint32_t n, float x, float y)
{
    box_history_t h;
    box_history_init(&h);
    vision_to_web_t v = frame_with(5, boxes, n);
    box_history_push(&h, &v);
    return box_history_person_at(&h, 5, x, y);
}

static void test_overlapping_boxes(void)
{
    /* person 2 stands in front of / inside the box of person 1 */
    person_box_t big = { .id = 1, .x = 0.1f, .y = 0.1f, .w = 0.8f, .h = 0.8f };
    person_box_t small = { .id = 2, .x = 0.4f, .y = 0.4f, .w = 0.1f, .h = 0.2f };
    person_box_t ab[2] = { big, small }, ba[2] = { small, big };

    /* the smallest containing box wins, whichever order Vision lists them in */
    CHECK(pick(ab, 2, 0.45f, 0.45f) == 2);
    CHECK(pick(ba, 2, 0.45f, 0.45f) == 2);
    /* inside only the big one */
    CHECK(pick(ab, 2, 0.2f, 0.2f) == 1);
    CHECK(pick(ba, 2, 0.2f, 0.2f) == 1);
    /* inside neither */
    CHECK(pick(ab, 2, 0.95f, 0.95f) == PERSON_ID_NONE);

    /* partial overlap: the click is only in the smaller of the two overlapping boxes */
    person_box_t left = { .id = 3, .x = 0.0f, .y = 0.0f, .w = 0.5f, .h = 0.5f };
    person_box_t right = { .id = 4, .x = 0.4f, .y = 0.0f, .w = 0.3f, .h = 0.3f };
    person_box_t lr[2] = { left, right };
    CHECK(pick(lr, 2, 0.45f, 0.1f) == 4);  /* in both: right is smaller */
    CHECK(pick(lr, 2, 0.1f, 0.1f) == 3);   /* left only */
    CHECK(pick(lr, 2, 0.65f, 0.1f) == 4);  /* right only */

    /* equal area: the lower ID, in either listing order */
    person_box_t e5 = { .id = 5, .x = 0.2f, .y = 0.2f, .w = 0.4f, .h = 0.4f };
    person_box_t e3 = { .id = 3, .x = 0.3f, .y = 0.3f, .w = 0.4f, .h = 0.4f };
    person_box_t e53[2] = { e5, e3 }, e35[2] = { e3, e5 };
    CHECK(pick(e53, 2, 0.4f, 0.4f) == 3);
    CHECK(pick(e35, 2, 0.4f, 0.4f) == 3);
    person_box_t same[2] = { e5, e5 };  /* identical boxes and IDs: still stable */
    CHECK(pick(same, 2, 0.4f, 0.4f) == 5);

    /* ordinary non-overlapping boxes behave as before */
    person_box_t apart[2] = { { .id = 1, .x = 0.1f, .y = 0.1f, .w = 0.2f, .h = 0.5f },
                              { .id = 2, .x = 0.6f, .y = 0.1f, .w = 0.2f, .h = 0.5f } };
    CHECK(pick(apart, 2, 0.2f, 0.3f) == 1);
    CHECK(pick(apart, 2, 0.7f, 0.3f) == 2);
    CHECK(pick(apart, 2, 0.45f, 0.3f) == PERSON_ID_NONE);
}

static void test_invalid_boxes_and_clicks(void)
{
    person_box_t good = { .id = 7, .x = 0.1f, .y = 0.1f, .w = 0.8f, .h = 0.8f };

    /* invalid boxes are never selected, even when they contain the click and are smaller */
    person_box_t nan_box = { .id = 2, .x = NAN, .y = 0.4f, .w = 0.1f, .h = 0.1f };
    person_box_t inf_box = { .id = 3, .x = 0.4f, .y = 0.4f, .w = INFINITY, .h = 0.1f };
    person_box_t no_area = { .id = 4, .x = 0.45f, .y = 0.45f, .w = 0.0f, .h = 0.0f };
    person_box_t negative = { .id = 5, .x = 0.5f, .y = 0.5f, .w = -0.2f, .h = -0.2f };
    person_box_t no_id = { .id = PERSON_ID_NONE, .x = 0.4f, .y = 0.4f, .w = 0.1f, .h = 0.1f };
    person_box_t zero_id = { .id = 0, .x = 0.4f, .y = 0.4f, .w = 0.1f, .h = 0.1f };
    person_box_t bad[7] = { nan_box, inf_box, no_area, negative, no_id, zero_id, good };
    CHECK(pick(bad, 7, 0.45f, 0.45f) == 7);
    CHECK(pick(bad, 6, 0.45f, 0.45f) == PERSON_ID_NONE); /* only invalid boxes */

    /* an invalid click point selects nobody */
    CHECK(pick(&good, 1, NAN, 0.5f) == PERSON_ID_NONE);
    CHECK(pick(&good, 1, 0.5f, INFINITY) == PERSON_ID_NONE);
    CHECK(pick(&good, 1, -INFINITY, 0.5f) == PERSON_ID_NONE);
    CHECK(pick(&good, 1, 0.5f, 0.5f) == 7);

    /* a frame with no people selects nobody */
    CHECK(pick(&good, 0, 0.5f, 0.5f) == PERSON_ID_NONE);
}

static void test_frame_tolerance_boundary(void)
{
    box_history_t h;
    box_history_init(&h);
    person_box_t b = { .id = 1, .x = 0.0f, .y = 0.0f, .w = 1.0f, .h = 1.0f };
    vision_to_web_t v = frame_with(100, &b, 1);
    box_history_push(&h, &v);

    /* up to BOX_HISTORY_FRAME_SLACK frames away is accepted, one more is stale */
    CHECK(BOX_HISTORY_FRAME_SLACK == 3);
    CHECK(box_history_person_at(&h, 100, 0.5f, 0.5f) == 1);
    CHECK(box_history_person_at(&h, 103, 0.5f, 0.5f) == 1);
    CHECK(box_history_person_at(&h, 97, 0.5f, 0.5f) == 1);
    CHECK(box_history_person_at(&h, 104, 0.5f, 0.5f) == PERSON_ID_NONE);
    CHECK(box_history_person_at(&h, 96, 0.5f, 0.5f) == PERSON_ID_NONE);
    CHECK(box_history_person_at(&h, 0, 0.5f, 0.5f) == PERSON_ID_NONE);
}

/* Parse a message; the whole point is that it always parses. Returns the "boxes" array. */
static struct json_object *parse_boxes(const char *json, struct json_object **root)
{
    *root = json_tokener_parse(json);
    struct json_object *arr = NULL;
    if (*root == NULL || !json_object_object_get_ex(*root, "boxes", &arr)) {
        return NULL;
    }
    return arr;
}

static void test_non_finite_boxes_json(void)
{
    const float bad_values[] = { NAN, INFINITY, -INFINITY };
    char json[1536];

    for (unsigned k = 0; k < sizeof(bad_values) / sizeof(bad_values[0]); k++) {
        for (int field = 0; field < 4; field++) {
            person_box_t boxes[3] = {
                { .id = 1, .x = 0.1f, .y = 0.2f, .w = 0.3f, .h = 0.4f },
                { .id = 2, .x = 0.5f, .y = 0.5f, .w = 0.2f, .h = 0.2f },
                { .id = 3, .x = 0.7f, .y = 0.1f, .w = 0.1f, .h = 0.5f },
            };
            float *f[4] = { &boxes[1].x, &boxes[1].y, &boxes[1].w, &boxes[1].h };
            *f[field] = bad_values[k];

            vision_to_web_t v = frame_with(11, boxes, 3);
            v.target_id = 1;
            size_t n = web_build_boxes_json(&v, json, sizeof(json));
            CHECK(n > 0 && n == strlen(json));
            CHECK(strstr(json, "nan") == NULL && strstr(json, "inf") == NULL);

            struct json_object *root, *o;
            struct json_object *arr = parse_boxes(json, &root);
            CHECK(arr != NULL);                           /* still valid JSON */
            CHECK(json_object_array_length(arr) == 2);    /* only the bad box is dropped */
            CHECK(json_object_object_get_ex(json_object_array_get_idx(arr, 0), "id", &o) &&
                  json_object_get_int(o) == 1);
            CHECK(json_object_object_get_ex(json_object_array_get_idx(arr, 1), "id", &o) &&
                  json_object_get_int(o) == 3);
            CHECK(json_object_object_get_ex(root, "frame", &o) && json_object_get_int(o) == 11);
            CHECK(json_object_object_get_ex(root, "target_id", &o) && json_object_get_int(o) == 1);
            json_object_put(root);
        }
    }

    /* the bad box first, last, and every box bad: commas stay right, message stays valid */
    person_box_t first_bad[2] = { { .id = 1, .x = NAN, .y = 0, .w = 0.1f, .h = 0.1f },
                                  { .id = 2, .x = 0.2f, .y = 0.2f, .w = 0.1f, .h = 0.1f } };
    person_box_t last_bad[2] = { { .id = 1, .x = 0.2f, .y = 0.2f, .w = 0.1f, .h = 0.1f },
                                 { .id = 2, .x = 0.1f, .y = INFINITY, .w = 0.1f, .h = 0.1f } };
    person_box_t all_bad[2] = { { .id = 1, .x = -INFINITY, .y = 0, .w = 0.1f, .h = 0.1f },
                                { .id = 2, .x = 0, .y = 0, .w = NAN, .h = NAN } };
    const person_box_t *sets[3] = { first_bad, last_bad, all_bad };
    const unsigned expect[3] = { 1, 1, 0 };
    for (int s = 0; s < 3; s++) {
        vision_to_web_t v = frame_with(3, sets[s], 2);
        CHECK(web_build_boxes_json(&v, json, sizeof(json)) > 0);
        struct json_object *root;
        struct json_object *arr = parse_boxes(json, &root);
        CHECK(arr != NULL && json_object_array_length(arr) == expect[s]);
        json_object_put(root);
    }

    /* normal finite boxes, including 0 and 1, are unchanged and nothing is dropped */
    person_box_t ok[2] = { { .id = 1, .x = 0.0f, .y = 0.0f, .w = 1.0f, .h = 1.0f },
                           { .id = 2, .x = 0.25f, .y = 0.5f, .w = 0.125f, .h = 0.75f } };
    vision_to_web_t v = frame_with(8, ok, 2);
    CHECK(web_build_boxes_json(&v, json, sizeof(json)) > 0);
    struct json_object *root, *o;
    struct json_object *arr = parse_boxes(json, &root);
    CHECK(arr != NULL && json_object_array_length(arr) == 2);
    struct json_object *b1 = json_object_array_get_idx(arr, 1);
    CHECK(json_object_object_get_ex(b1, "x", &o) && json_object_get_double(o) == 0.25);
    CHECK(json_object_object_get_ex(b1, "h", &o) && json_object_get_double(o) == 0.75);
    json_object_put(root);

    /* a too-small buffer is still reported, not overrun */
    char tiny[24];
    CHECK(web_build_boxes_json(&v, tiny, sizeof(tiny)) == 0);
}

int main(void)
{
    test_match();
    test_frame_lookup();
    test_ring_wraps();
    test_boxes_json();
    test_status_json();
    test_overlapping_boxes();
    test_invalid_boxes_and_clicks();
    test_frame_tolerance_boundary();
    test_non_finite_boxes_json();
    printf("test_click_match: all checks passed\n");
    return 0;
}

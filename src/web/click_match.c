/*
 * click_match.c - see click_match.h.
 */
#include "web/click_match.h"

#include <math.h>
#include <string.h>

void box_history_init(box_history_t *h)
{
    memset(h, 0, sizeof(*h));
}

void box_history_push(box_history_t *h, const vision_to_web_t *v)
{
    h->frames[h->next] = *v;
    if (h->frames[h->next].count > MAX_PEOPLE) {
        h->frames[h->next].count = MAX_PEOPLE; /* don't trust the sender's count */
    }
    h->next = (h->next + 1) % BOX_HISTORY_FRAMES;
    if (h->count < BOX_HISTORY_FRAMES) {
        h->count++;
    }
}

bool box_history_find_frame(const box_history_t *h, uint32_t frame, vision_to_web_t *out)
{
    const vision_to_web_t *best = NULL;
    uint32_t best_diff = BOX_HISTORY_FRAME_SLACK + 1;

    for (unsigned i = 0; i < h->count; i++) {
        const vision_to_web_t *f = &h->frames[i];
        uint32_t diff = f->frame > frame ? f->frame - frame : frame - f->frame;
        if (diff < best_diff) {
            best_diff = diff;
            best = f;
        }
    }
    if (best == NULL) {
        return false;
    }
    *out = *best;
    return true;
}

/* A box that can be selected: real ID, finite coordinates, and some area. */
static bool box_is_valid(const person_box_t *b)
{
    return b->id >= 1 && isfinite(b->x) && isfinite(b->y) && isfinite(b->w) &&
           isfinite(b->h) && b->w > 0.0f && b->h > 0.0f;
}

int32_t box_history_person_at(const box_history_t *h, uint32_t frame, float x, float y)
{
    if (!isfinite(x) || !isfinite(y)) {
        return PERSON_ID_NONE;
    }
    vision_to_web_t v;
    if (!box_history_find_frame(h, frame, &v)) {
        return PERSON_ID_NONE;
    }

    /* Of all boxes containing the click, pick the smallest (the person in front of or
     * inside a bigger box); on equal area, the lower ID, so the result never depends on
     * the order Vision lists the boxes in. */
    int32_t best_id = PERSON_ID_NONE;
    float best_area = 0.0f;
    for (uint32_t i = 0; i < v.count; i++) {
        const person_box_t *b = &v.boxes[i];
        if (!box_is_valid(b)) {
            continue;
        }
        if (x < b->x || x > b->x + b->w || y < b->y || y > b->y + b->h) {
            continue;
        }
        float area = b->w * b->h;
        if (best_id == PERSON_ID_NONE || area < best_area ||
            (area == best_area && b->id < best_id)) {
            best_id = b->id;
            best_area = area;
        }
    }
    return best_id;
}

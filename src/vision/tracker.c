#include "vision/tracker.h"

#include <stdbool.h>

void tracker_init(tracker_t *t)
{
    t->count = 0;
    t->next_id = 1; /* real IDs start at 1 */
}

static float min_f(float a, float b) { return a < b ? a : b; }
static float max_f(float a, float b) { return a > b ? a : b; }

float box_iou(const person_box_t *a, const person_box_t *b)
{
    float left = max_f(a->x, b->x);
    float top = max_f(a->y, b->y);
    float right = min_f(a->x + a->w, b->x + b->w);
    float bottom = min_f(a->y + a->h, b->y + b->h);

    float iw = right - left;
    float ih = bottom - top;
    if (iw <= 0.0f || ih <= 0.0f) {
        return 0.0f; /* boxes do not overlap */
    }
    float inter = iw * ih;
    float uni = a->w * a->h + b->w * b->h - inter;
    return uni > 0.0f ? inter / uni : 0.0f;
}

/* Remove track i by moving the last track into its slot. */
static void remove_track(tracker_t *t, int i)
{
    t->count--;
    t->box[i] = t->box[t->count];
    t->missed[i] = t->missed[t->count];
}

int tracker_update(tracker_t *t, const person_box_t *dets, int n_dets,
                   person_box_t *out)
{
    if (n_dets > MAX_PEOPLE) {
        n_dets = MAX_PEOPLE;
    }

    bool det_used[MAX_PEOPLE] = {false};
    bool track_used[MAX_PEOPLE] = {false};
    int n_out = 0;

    /* Greedy matching: repeatedly take the best-overlapping unused pair. */
    for (;;) {
        float best = TRACKER_IOU_MIN;
        int best_t = -1;
        int best_d = -1;
        for (int ti = 0; ti < t->count; ti++) {
            if (track_used[ti]) {
                continue;
            }
            for (int di = 0; di < n_dets; di++) {
                if (det_used[di]) {
                    continue;
                }
                float iou = box_iou(&t->box[ti], &dets[di]);
                if (iou >= best) {
                    best = iou;
                    best_t = ti;
                    best_d = di;
                }
            }
        }
        if (best_t < 0) {
            break; /* nothing left that overlaps enough */
        }
        track_used[best_t] = true;
        det_used[best_d] = true;

        int32_t id = t->box[best_t].id;
        t->box[best_t] = dets[best_d];
        t->box[best_t].id = id;
        t->missed[best_t] = 0;
        out[n_out++] = t->box[best_t];
    }

    /* Tracks nobody matched: count a miss; drop after too many. */
    for (int ti = t->count - 1; ti >= 0; ti--) {
        if (track_used[ti]) {
            continue;
        }
        t->missed[ti]++;
        if (t->missed[ti] > TRACKER_MAX_MISSED) {
            remove_track(t, ti);
        }
    }

    /* Detections nobody claimed are new people: give them new IDs. If every
     * slot is taken, a person in view beats a track not seen this frame: reuse
     * the slot of the track missed longest. */
    for (int di = 0; di < n_dets; di++) {
        if (det_used[di]) {
            continue;
        }
        int ti;
        if (t->count < MAX_PEOPLE) {
            ti = t->count++;
        } else {
            ti = -1;
            for (int k = 0; k < t->count; k++) {
                if (t->missed[k] > 0 && (ti < 0 || t->missed[k] > t->missed[ti])) {
                    ti = k;
                }
            }
            if (ti < 0) {
                break; /* all MAX_PEOPLE tracks are in view */
            }
        }
        t->box[ti] = dets[di];
        t->box[ti].id = t->next_id++;
        t->missed[ti] = 0;
        out[n_out++] = t->box[ti];
    }

    return n_out;
}

static int find_track(const tracker_t *t, int32_t id)
{
    for (int i = 0; i < t->count; i++) {
        if (t->box[i].id == id) {
            return i;
        }
    }
    return -1;
}

bool tracker_has_id(const tracker_t *t, int32_t id)
{
    return find_track(t, id) >= 0;
}

void tracker_rename(tracker_t *t, int32_t from_id, int32_t to_id)
{
    int from = find_track(t, from_id);
    if (from < 0 || from_id == to_id || to_id < 1) {
        return; /* real IDs are >= 1; never hand out PERSON_ID_NONE */
    }
    int to = find_track(t, to_id);
    if (to >= 0) {
        t->box[to].id = from_id; /* swap */
    }
    t->box[from].id = to_id;
    if (to_id >= t->next_id) {
        t->next_id = to_id + 1; /* so a later new track can't reuse to_id */
    }
}

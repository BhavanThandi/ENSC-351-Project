/*
 * tracker.h - gives each detected person a stable ID from frame to frame.
 *
 * Each frame the detector gives boxes with no IDs. We match every new box to
 * the existing track whose box overlaps it most (IoU). A matched box keeps
 * that track's ID; an unmatched box starts a new track with a new ID. A track
 * that goes unmatched for TRACKER_MAX_MISSED frames in a row is forgotten.
 *
 * Pure logic: no camera, threads or mailboxes, so it is easy to test.
 */
#ifndef VISION_TRACKER_H
#define VISION_TRACKER_H

#include <stdbool.h>

#include "interfaces/interfaces_common.h"

/* Two boxes are "the same person" only if they overlap at least this much. */
#define TRACKER_IOU_MIN 0.3f
/* Frames a track may go unseen before it is dropped. */
#define TRACKER_MAX_MISSED 10

typedef struct {
    person_box_t box[MAX_PEOPLE]; /* last known box of each track */
    int missed[MAX_PEOPLE];       /* frames since each track was last matched */
    int count;                    /* tracks in use */
    int32_t next_id;              /* ID the next new track gets */
} tracker_t;

void tracker_init(tracker_t *t);

/* Intersection-over-union of two boxes: 0 = no overlap, 1 = identical. */
float box_iou(const person_box_t *a, const person_box_t *b);

/*
 * Feed one frame of detections (their .id field is ignored).
 * Writes the boxes seen this frame, with IDs filled in, to out[] (room for
 * MAX_PEOPLE) and returns how many. Detections beyond MAX_PEOPLE are ignored.
 */
int tracker_update(tracker_t *t, const person_box_t *dets, int n_dets,
                   person_box_t *out);

/* True if a track with this ID exists (seen recently enough not to be forgotten). */
bool tracker_has_id(const tracker_t *t, int32_t id);

/*
 * Give the track `from_id` the ID `to_id`. If another track already has
 * `to_id`, the two swap IDs. Does nothing if `from_id` does not exist.
 * (Used when Re-ID says "this person is really that earlier target".)
 */
void tracker_rename(tracker_t *t, int32_t from_id, int32_t to_id);

#endif /* VISION_TRACKER_H */

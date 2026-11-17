#include "vision/marker.h"

#include <stdlib.h>

#include "apriltag.h"
#include "common/image_u8.h"
#include "common/zarray.h"
#include "tag36h11.h"

struct marker_detector {
    apriltag_family_t *family;
    apriltag_detector_t *detector;
};

marker_detector_t *marker_create(float quad_decimate)
{
    marker_detector_t *d = calloc(1, sizeof(*d));
    if (d == NULL) {
        return NULL;
    }
    d->family = tag36h11_create();
    d->detector = apriltag_detector_create();
    if (d->family == NULL || d->detector == NULL) {
        marker_destroy(d);
        return NULL;
    }
    apriltag_detector_add_family(d->detector, d->family);
    d->detector->quad_decimate = quad_decimate;
    d->detector->nthreads = 2;
    return d;
}

void marker_destroy(marker_detector_t *d)
{
    if (d == NULL) {
        return;
    }
    if (d->detector != NULL) {
        apriltag_detector_destroy(d->detector);
    }
    if (d->family != NULL) {
        tag36h11_destroy(d->family);
    }
    free(d);
}

int marker_detect(marker_detector_t *d, const uint8_t *gray, int width, int height,
                  marker_hit_t *hits, int max_hits)
{
    /* Wrap our buffer in the library's image type (the library only reads it). */
    image_u8_t im = {
        .width = width,
        .height = height,
        .stride = width,
        .buf = (uint8_t *)gray,
    };

    zarray_t *found = apriltag_detector_detect(d->detector, &im);
    int n = 0;
    for (int i = 0; i < zarray_size(found) && n < max_hits; i++) {
        apriltag_detection_t *det;
        zarray_get(found, i, &det);
        if (det->decision_margin < MARKER_MIN_MARGIN) {
            continue;
        }

        /* Box = smallest upright rectangle that holds the tag's 4 corners. */
        double x0 = det->p[0][0], x1 = x0, y0 = det->p[0][1], y1 = y0;
        for (int c = 1; c < 4; c++) {
            double cx = det->p[c][0], cy = det->p[c][1];
            if (cx < x0) x0 = cx;
            if (cx > x1) x1 = cx;
            if (cy < y0) y0 = cy;
            if (cy > y1) y1 = cy;
        }

        hits[n].tag_id = det->id;
        hits[n].margin = det->decision_margin;
        hits[n].box.id = PERSON_ID_NONE;
        hits[n].box.x = (float)(x0 / width);
        hits[n].box.y = (float)(y0 / height);
        hits[n].box.w = (float)((x1 - x0) / width);
        hits[n].box.h = (float)((y1 - y0) / height);
        n++;
    }
    apriltag_detections_destroy(found);
    return n;
}

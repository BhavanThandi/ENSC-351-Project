/*
 * web_messages.c - see web_messages.h.
 */
#include "web/web_messages.h"

#include <math.h>
#include <stdio.h>

size_t web_build_boxes_json(const vision_to_web_t *v, char *out, size_t cap)
{
    size_t n = 0;
    int w = snprintf(out, cap, "{\"type\":\"boxes\",\"frame\":%u,\"target_id\":%d,\"boxes\":[",
                     (unsigned)v->frame, (int)v->target_id);
    if (w < 0 || (size_t)w >= cap) {
        return 0;
    }
    n = (size_t)w;

    uint32_t count = v->count > MAX_PEOPLE ? MAX_PEOPLE : v->count;
    uint32_t written = 0;
    for (uint32_t i = 0; i < count; i++) {
        const person_box_t *b = &v->boxes[i];
        /* NaN and infinity have no JSON form ("nan"/"inf" would make the whole message
         * unparsable), so a box with one is left out and the rest are still sent. */
        if (!isfinite(b->x) || !isfinite(b->y) || !isfinite(b->w) || !isfinite(b->h)) {
            continue;
        }
        w = snprintf(out + n, cap - n, "%s{\"id\":%d,\"x\":%.4f,\"y\":%.4f,\"w\":%.4f,\"h\":%.4f}",
                     written ? "," : "", (int)b->id, (double)b->x, (double)b->y, (double)b->w,
                     (double)b->h);
        if (w < 0 || (size_t)w >= cap - n) {
            return 0;
        }
        n += (size_t)w;
        written++;
    }
    w = snprintf(out + n, cap - n, "]}");
    if (w < 0 || (size_t)w >= cap - n) {
        return 0;
    }
    return n + (size_t)w;
}

size_t web_build_status_json(const web_status_t *s, char *out, size_t cap)
{
    int w = snprintf(out, cap,
                     "{\"type\":\"status\",\"mode\":\"%s\",\"set_distance_m\":%.2f,"
                     "\"person_height_m\":%.2f,\"target_id\":%d,\"vision\":%s,\"video\":%s,"
                     "\"clients\":%d}",
                     web_mode_name(s->mode), (double)s->set_distance_m, (double)s->person_height_m,
                     s->target_id, s->have_vision ? "true" : "false",
                     s->video_ok ? "true" : "false", s->clients);
    if (w < 0 || (size_t)w >= cap) {
        return 0;
    }
    return (size_t)w;
}

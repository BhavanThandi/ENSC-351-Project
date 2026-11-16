/*
 * web_messages.h - builds the JSON the robot sends to the browser
 * (formats: docs/interfaces.md, "Browser <-> robot messages").
 */
#ifndef WEB_WEB_MESSAGES_H
#define WEB_WEB_MESSAGES_H

#include <stdbool.h>
#include <stddef.h>

#include "interfaces/vision_to_web.h"
#include "interfaces/web_to_behaviour.h"

/* What the status message reports. Only values Web really has are included. */
typedef struct {
    web_mode_t mode;
    float set_distance_m;
    float person_height_m;
    int target_id;      /* from Vision, PERSON_ID_NONE if none or if Vision is silent */
    bool have_vision;   /* Vision published boxes within the last second */
    bool video_ok;      /* the camera stream is connected and delivering frames */
    int clients;        /* open browser connections */
} web_status_t;

/*
 * Both return the length written (without the NUL), or 0 if `cap` is too small.
 * web_build_boxes_json() leaves out any box with a NaN or infinite coordinate so the
 * message is always valid JSON; the message layout is otherwise unchanged.
 */
size_t web_build_boxes_json(const vision_to_web_t *v, char *out, size_t cap);
size_t web_build_status_json(const web_status_t *s, char *out, size_t cap);

#endif /* WEB_WEB_MESSAGES_H */

/*
 * web_to_vision.h - Web -> Vision
 *
 * The user clicked a person in the video to make them the new target.
 * Event interface: Web publishes only when a click lands on a person.
 *
 * The stream lags behind the camera, so Web works out who was clicked: it
 * keeps a short history of the vision_to_web_t boxes it received, and checks
 * the click against the boxes of the frame the user was looking at, not the
 * newest frame. Clicks on empty space are dropped and never published.
 */
#ifndef INTERFACES_WEB_TO_VISION_H
#define INTERFACES_WEB_TO_VISION_H

#include <stdint.h>

typedef struct {
    uint32_t frame;     /* frame number shown in the browser when the user clicked */
    int32_t person_id;  /* ID of the person clicked (from that frame's boxes), >= 1 */
} web_to_vision_t;

#endif /* INTERFACES_WEB_TO_VISION_H */

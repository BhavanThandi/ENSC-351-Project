/*
 * web_to_behaviour.h - Web -> Behaviour
 *
 * Mode and settings chosen on the webpage.
 * State interface: Web publishes the current settings regularly (doubles as a
 * "webpage still connected" heartbeat).
 */
#ifndef INTERFACES_WEB_TO_BEHAVIOUR_H
#define INTERFACES_WEB_TO_BEHAVIOUR_H

#include <stdint.h>

typedef enum {
    WEB_MODE_STOP = 0, /* zero value, so a zeroed struct is the safe default */
    WEB_MODE_FOLLOW,
    WEB_MODE_MANUAL,
} web_mode_t;

typedef struct {
    uint64_t timestamp_ns;  /* time_now_ns() when published */
    web_mode_t mode;
    float set_distance_m;   /* how far behind the target to follow (m) */
    float person_height_m;  /* target's real height, for the distance estimate (m) */
} web_to_behaviour_t;

static inline const char *web_mode_name(web_mode_t mode)
{
    switch (mode) {
    case WEB_MODE_STOP:
        return "STOP";
    case WEB_MODE_FOLLOW:
        return "FOLLOW";
    case WEB_MODE_MANUAL:
        return "MANUAL";
    }
    return "?";
}

#endif /* INTERFACES_WEB_TO_BEHAVIOUR_H */

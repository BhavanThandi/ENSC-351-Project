/*
 * interfaces_common.h - types shared by several interfaces.
 *
 * Don't change files in include/interfaces/ without telling the team.
 * See docs/interfaces.md for units and conventions.
 */
#ifndef INTERFACES_COMMON_H
#define INTERFACES_COMMON_H

#include <stdint.h>

/* Most people Vision reports in one frame. */
#define MAX_PEOPLE 10

/* Person/target ID meaning "nobody". Real IDs are >= 1. */
#define PERSON_ID_NONE (-1)

/*
 * One detected person's bounding box, in normalised image coordinates:
 * (0, 0) is the top-left corner of the image, (1, 1) the bottom-right.
 */
typedef struct {
    int32_t id; /* tracking ID Vision gave this person (>= 1) */
    float x;    /* left edge, 0..1 */
    float y;    /* top edge, 0..1 */
    float w;    /* width, 0..1 */
    float h;    /* height, 0..1 */
} person_box_t;

#endif /* INTERFACES_COMMON_H */

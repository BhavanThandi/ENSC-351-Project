/*
 * reid_to_vision.h - Re-identification -> Vision
 *
 * Result of comparing one detected person against the target's appearance
 * signature. Used to restore the target's ID after it was lost, and to catch
 * wrong matches when people cross paths.
 * Event interface: Re-ID publishes one message per comparison it makes.
 */
#ifndef INTERFACES_REID_TO_VISION_H
#define INTERFACES_REID_TO_VISION_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t frame;     /* frame the compared detection came from */
    int32_t person_id;  /* the detection that was compared (ID Vision gave it) */
    int32_t target_id;  /* the target whose signature it was compared against */
    float confidence;   /* 0..1: how sure Re-ID is that person_id is target_id */
    bool is_match;      /* confidence passed Re-ID's threshold: treat person_id as target_id */
} reid_to_vision_t;

#endif /* INTERFACES_REID_TO_VISION_H */

/*
 * fake_scene.h - the imaginary scene all fake vision data is drawn from.
 *
 * Three people:
 *   index 0, ID 1: the target. Drifts left/right, walks closer/further,
 *                  and steps out of view for 2 s every 15 s.
 *   index 1, ID 2: walks across the image left to right every 10 s, ~4 m away.
 *   index 2, ID 3: stands on the left ~3 m away; in view for 10 s, gone for 10 s.
 */
#ifndef FAKE_FAKE_SCENE_H
#define FAKE_FAKE_SCENE_H

#include <stdbool.h>

#include "interfaces/interfaces_common.h"

#define FAKE_SCENE_PEOPLE 3
#define FAKE_TARGET_ID 1
#define FAKE_PI 3.14159265358979323846

typedef struct {
    person_box_t box; /* normalised, top-left origin */
    float distance_m;
    bool visible;
} fake_person_t;

/* Where person `index` (0..FAKE_SCENE_PEOPLE-1) is at time t_s seconds. */
void fake_scene_person(int index, double t_s, fake_person_t *out);

/* sin() of a wave with the given period, at time t_s. */
double fake_wave(double t_s, double period_s);

#endif /* FAKE_FAKE_SCENE_H */

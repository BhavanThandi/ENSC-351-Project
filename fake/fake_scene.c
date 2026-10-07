#include "fake_scene.h"

#include <math.h>

/* Box height at 1 m away, as a fraction of image height. Roughly matches a
 * 1.7 m person seen by a wide-ish lens; just has to look plausible. */
#define BOX_HEIGHT_AT_1M 1.2f
#define BOX_ASPECT 0.35f /* width / height */

double fake_wave(double t_s, double period_s)
{
    return sin(2.0 * FAKE_PI * t_s / period_s);
}

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/* Fill a box centred at (cx, cy) sized for a person distance_m away. */
static void make_box(int32_t id, float cx, float cy, float distance_m, person_box_t *box)
{
    float h = clampf(BOX_HEIGHT_AT_1M / distance_m, 0.05f, 0.95f);
    float w = h * BOX_ASPECT;
    box->id = id;
    box->w = w;
    box->h = h;
    box->x = clampf(cx - w / 2.0f, 0.0f, 1.0f - w);
    box->y = clampf(cy - h / 2.0f, 0.0f, 1.0f - h);
}

void fake_scene_person(int index, double t_s, fake_person_t *out)
{
    float cx, cy;

    switch (index) {
    case 0: /* the target */
        cx = 0.5f + 0.3f * (float)fake_wave(t_s, 8.0);
        cy = 0.5f + 0.05f * (float)fake_wave(t_s, 5.0);
        out->distance_m = 2.5f + 1.0f * (float)fake_wave(t_s, 12.0);
        out->visible = fmod(t_s, 15.0) < 13.0;
        make_box(FAKE_TARGET_ID, cx, cy, out->distance_m, &out->box);
        break;

    case 1: /* walks across */
        cx = (float)(fmod(t_s, 10.0) / 10.0);
        cy = 0.5f;
        out->distance_m = 4.0f;
        out->visible = cx > 0.05f && cx < 0.95f;
        make_box(2, cx, cy, out->distance_m, &out->box);
        break;

    default: /* stands on the left, comes and goes */
        cx = 0.2f;
        cy = 0.52f;
        out->distance_m = 3.0f;
        out->visible = fake_wave(t_s, 20.0) > 0.0;
        make_box(3, cx, cy, out->distance_m, &out->box);
        break;
    }
}

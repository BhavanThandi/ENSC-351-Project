#include "vision/geometry.h"

float geom_offset_x(const person_box_t *b)
{
    float cx = b->x + b->w * 0.5f;
    return 2.0f * cx - 1.0f;
}

float geom_offset_y(const person_box_t *b)
{
    float cy = b->y + b->h * 0.5f;
    return 1.0f - 2.0f * cy; /* image y grows downward; offset grows upward */
}

float geom_focal_px(float box_h_norm, float image_h_px, float known_dist_m,
                    float person_h_m)
{
    if (box_h_norm <= 0.0f || image_h_px <= 0.0f || known_dist_m <= 0.0f ||
        person_h_m <= 0.0f) {
        return 0.0f;
    }
    return (box_h_norm * image_h_px) * known_dist_m / person_h_m;
}

float geom_distance_m(float focal_px, float person_h_m, float box_h_norm,
                      float image_h_px)
{
    float box_h_px = box_h_norm * image_h_px;
    if (focal_px <= 0.0f || person_h_m <= 0.0f || box_h_px <= 0.0f) {
        return 0.0f;
    }
    return focal_px * person_h_m / box_h_px;
}

void dist_filter_init(dist_filter_t *f)
{
    f->value = 0.0f;
    f->primed = false;
}

float dist_filter_update(dist_filter_t *f, float sample, float alpha)
{
    if (!f->primed) {
        f->value = sample; /* first sample: start exactly there */
        f->primed = true;
    } else {
        f->value += alpha * (sample - f->value);
    }
    return f->value;
}

void dist_filter_reset(dist_filter_t *f)
{
    dist_filter_init(f);
}

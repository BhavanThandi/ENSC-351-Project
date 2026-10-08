#include "balance/comp_filter.h"

void comp_filter_init(comp_filter_t *f, float alpha, float initial_angle_deg)
{
    f->alpha = alpha;
    f->angle_deg = initial_angle_deg;
}

float comp_filter_update(comp_filter_t *f, float rate_dps, float accel_angle_deg, float dt)
{
    f->angle_deg = f->alpha * (f->angle_deg + rate_dps * dt) + (1.0f - f->alpha) * accel_angle_deg;
    return f->angle_deg;
}

void gyro_calib_start(gyro_calib_t *cal)
{
    cal->sum = 0.0;
    cal->min = 0.0f;
    cal->max = 0.0f;
    cal->count = 0;
}

void gyro_calib_add(gyro_calib_t *cal, float raw_rate_dps)
{
    if (cal->count == 0) {
        cal->min = raw_rate_dps;
        cal->max = raw_rate_dps;
    } else {
        if (raw_rate_dps < cal->min) {
            cal->min = raw_rate_dps;
        }
        if (raw_rate_dps > cal->max) {
            cal->max = raw_rate_dps;
        }
    }
    cal->sum += raw_rate_dps;
    cal->count++;
}

uint32_t gyro_calib_count(const gyro_calib_t *cal)
{
    return cal->count;
}

float gyro_calib_bias(const gyro_calib_t *cal)
{
    return cal->count > 0 ? (float)(cal->sum / cal->count) : 0.0f;
}

bool gyro_calib_ok(const gyro_calib_t *cal, float max_spread_dps)
{
    return cal->count > 0 && (cal->max - cal->min) <= max_spread_dps;
}

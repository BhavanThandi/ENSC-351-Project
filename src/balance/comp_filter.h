/*
 * comp_filter.h - complementary filter for tilt, plus gyro bias calibration.
 *
 * The gyro is smooth and fast but drifts; the accelerometer doesn't drift but
 * is noisy and gets fooled by the robot accelerating. The filter trusts the
 * gyro over short times and the accelerometer over long times:
 *
 *   angle = alpha * (angle + gyro_rate * dt) + (1 - alpha) * accel_angle
 *
 * With alpha = 0.98 at 200 Hz, the accelerometer's influence has a time
 * constant of about alpha * dt / (1 - alpha) = 0.25 s.
 */
#ifndef BALANCE_COMP_FILTER_H
#define BALANCE_COMP_FILTER_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    float alpha;
    float angle_deg;
} comp_filter_t;

/* Start at the accelerometer's angle so there's no slow settle at startup. */
void comp_filter_init(comp_filter_t *f, float alpha, float initial_angle_deg);

/* One update. rate_dps must already have the gyro bias removed. Returns the new angle. */
float comp_filter_update(comp_filter_t *f, float rate_dps, float accel_angle_deg, float dt);

/*
 * Gyro bias calibration: average the gyro while the robot is held still.
 *   gyro_calib_t cal;
 *   gyro_calib_start(&cal);
 *   for each sample: gyro_calib_add(&cal, raw_rate);
 *   when gyro_calib_count(&cal) == N: if gyro_calib_ok(&cal, max_spread) bias = gyro_calib_bias(&cal);
 */
typedef struct {
    double sum;
    float min, max;
    uint32_t count;
} gyro_calib_t;

void gyro_calib_start(gyro_calib_t *cal);
void gyro_calib_add(gyro_calib_t *cal, float raw_rate_dps);
uint32_t gyro_calib_count(const gyro_calib_t *cal);
float gyro_calib_bias(const gyro_calib_t *cal);
/* False if the readings spread more than max_spread_dps (the robot moved). */
bool gyro_calib_ok(const gyro_calib_t *cal, float max_spread_dps);

#endif /* BALANCE_COMP_FILTER_H */

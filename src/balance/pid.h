/*
 * pid.h - a PID controller with output and integral limits.
 *
 *   output = kp * error + ki * integral(error) + kd * d(error)/dt
 *
 * The integral term is clamped to +-i_limit (anti-windup: stops it building up
 * while the output is saturated), and the output to +-out_limit.
 */
#ifndef BALANCE_PID_H
#define BALANCE_PID_H

#include <stdbool.h>

typedef struct {
    float kp, ki, kd;
    float i_limit;   /* max |ki * integral| */
    float out_limit; /* max |output| */

    float integral;  /* sum of error * dt */
    float prev_error;
    bool has_prev;   /* false until the first update, so the first derivative is 0 */
} pid_ctrl_t;

void pid_init(pid_ctrl_t *pid, float kp, float ki, float kd, float i_limit, float out_limit);

/* Forget the integral and derivative history (e.g. when the motors switch on). */
void pid_reset(pid_ctrl_t *pid);

/* Derivative computed from the change in error. */
float pid_update(pid_ctrl_t *pid, float error, float dt);

/* Derivative supplied by the caller. Better when a sensor measures the rate
 * directly (the gyro measures tilt rate), since differentiating a noisy angle
 * amplifies the noise. */
float pid_update_with_rate(pid_ctrl_t *pid, float error, float error_rate, float dt);

#endif /* BALANCE_PID_H */

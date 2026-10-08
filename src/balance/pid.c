#include "balance/pid.h"

static float clampf(float v, float limit)
{
    return v > limit ? limit : (v < -limit ? -limit : v);
}

void pid_init(pid_ctrl_t *pid, float kp, float ki, float kd, float i_limit, float out_limit)
{
    pid->kp = kp;
    pid->ki = ki;
    pid->kd = kd;
    pid->i_limit = i_limit;
    pid->out_limit = out_limit;
    pid_reset(pid);
}

void pid_reset(pid_ctrl_t *pid)
{
    pid->integral = 0.0f;
    pid->prev_error = 0.0f;
    pid->has_prev = false;
}

float pid_update_with_rate(pid_ctrl_t *pid, float error, float error_rate, float dt)
{
    if (pid->ki != 0.0f) {
        pid->integral += error * dt;
        /* clamp the stored integral so ki * integral stays within i_limit */
        float max_integral = pid->i_limit / (pid->ki > 0.0f ? pid->ki : -pid->ki);
        pid->integral = clampf(pid->integral, max_integral);
    }
    pid->prev_error = error;
    pid->has_prev = true;

    float out = pid->kp * error + pid->ki * pid->integral + pid->kd * error_rate;
    return clampf(out, pid->out_limit);
}

float pid_update(pid_ctrl_t *pid, float error, float dt)
{
    float rate = (pid->has_prev && dt > 0.0f) ? (error - pid->prev_error) / dt : 0.0f;
    return pid_update_with_rate(pid, error, rate, dt);
}

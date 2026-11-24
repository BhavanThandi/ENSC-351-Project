#include "balance/balance_control.h"

#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "balance/balance_config.h"

#define RAD_TO_DEG 57.2957795f
#define DEG_TO_RAD 0.0174532925f

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/* Gearbox friction means small duties don't turn the wheel at all. Map
 * 0..1 onto DEADBAND..1 so every non-zero command actually moves it. */
static float add_deadband(float u)
{
    if (u > 1e-4f) {
        return MOTOR_DEADBAND + u * (1.0f - MOTOR_DEADBAND);
    }
    if (u < -1e-4f) {
        return -MOTOR_DEADBAND + u * (1.0f - MOTOR_DEADBAND);
    }
    return 0.0f;
}

static void start_balancing(balance_controller_t *c)
{
    pid_reset(&c->angle_pid);
    pid_reset(&c->speed_pid);
    c->target_tilt_deg = 0.0f;
    c->speed_setpoint_mps = 0.0f;
    c->state = BALANCE_BALANCING;
}

balance_gains_t balance_default_gains(void)
{
    balance_gains_t g = {
        .filter_alpha = FILTER_ALPHA,
        .angle_kp = ANGLE_KP,
        .angle_ki = ANGLE_KI,
        .angle_kd = ANGLE_KD,
        .speed_kp = SPEED_KP,
        .speed_ki = SPEED_KI,
        .turn_kp = TURN_KP,
    };
    return g;
}

void balance_control_set_gains(balance_controller_t *c, const balance_gains_t *gains)
{
    c->gains = *gains;
    c->filter.alpha = gains->filter_alpha;
    c->angle_pid.kp = gains->angle_kp;
    c->angle_pid.ki = gains->angle_ki;
    c->angle_pid.kd = gains->angle_kd;
    c->speed_pid.kp = gains->speed_kp;
    c->speed_pid.ki = gains->speed_ki;
}

void balance_control_init(balance_controller_t *c, float initial_accel_tilt_deg,
                          const balance_gains_t *gains)
{
    balance_gains_t g = gains != NULL ? *gains : balance_default_gains();
    comp_filter_init(&c->filter, g.filter_alpha, initial_accel_tilt_deg);
    pid_init(&c->angle_pid, g.angle_kp, g.angle_ki, g.angle_kd, ANGLE_I_LIMIT, 1.0f);
    pid_init(&c->speed_pid, g.speed_kp, g.speed_ki, 0.0f, SPEED_I_LIMIT, MAX_TARGET_TILT_DEG);
    c->gains = g;
    c->state = BALANCE_DISABLED;
    c->target_tilt_deg = 0.0f;
    c->speed_setpoint_mps = 0.0f;
    c->speed_filtered_mps = 0.0f;
    c->upright_time_s = 0.0f;
    c->tick = 0;
    c->drive_only = false;
    pid_init(&c->left_drive_pid, DRIVE_KP, DRIVE_KI, 0.0f, DRIVE_I_LIMIT, 1.0f);
    pid_init(&c->right_drive_pid, DRIVE_KP, DRIVE_KI, 0.0f, DRIVE_I_LIMIT, 1.0f);
}

bool balance_drive_only_requested(void)
{
    const char *v = getenv("ROBOT_DRIVE_ONLY");
    return v != NULL && v[0] != '\0' && strcmp(v, "0") != 0;
}

void balance_control_set_drive_only(balance_controller_t *c, bool on)
{
    c->drive_only = on;
    c->state = BALANCE_DISABLED;
    c->speed_setpoint_mps = 0.0f;
    c->target_tilt_deg = 0.0f;
}

/* One wheel's speed loop in drive-only mode. */
static float drive_wheel(pid_ctrl_t *pid, float target_mps, float measured_mps, float dt)
{
    if (fabsf(target_mps) < 0.005f && fabsf(measured_mps) < 0.02f) {
        /* asked to stand still and already still: let go instead of humming */
        pid_reset(pid);
        return 0.0f;
    }
    float u = target_mps / MOTOR_MAX_SPEED_MPS + pid_update(pid, target_mps - measured_mps, dt);
    return clampf(add_deadband(clampf(u, -1.0f, 1.0f)), -1.0f, 1.0f);
}

static void drive_only_step(balance_controller_t *c, const balance_inputs_t *in, float tilt,
                            bool enabled, balance_outputs_t *out)
{
    const behaviour_to_balance_t *cmd = &in->cmd;

    if (fabsf(tilt) > DRIVE_TIP_ANGLE_DEG) {
        c->state = BALANCE_FALLEN;
    } else if (!enabled) {
        c->state = BALANCE_DISABLED;
    } else if (c->state != BALANCE_BALANCING) {
        pid_reset(&c->left_drive_pid);
        pid_reset(&c->right_drive_pid);
        c->speed_setpoint_mps = 0.0f;
        c->state = BALANCE_BALANCING;
    }

    float speed = 0.5f * (in->left_wheel_mps + in->right_wheel_mps);
    c->speed_filtered_mps += SPEED_FILTER_ALPHA * (speed - c->speed_filtered_mps);

    if (c->state == BALANCE_BALANCING) {
        float wanted = clampf(cmd->forward_speed_mps, -MAX_SPEED_MPS, MAX_SPEED_MPS);
        float max_step = MAX_ACCEL_MPS2 * in->dt;
        c->speed_setpoint_mps += clampf(wanted - c->speed_setpoint_mps, -max_step, max_step);

        /* + turn = left = right wheel faster */
        float turn = clampf(cmd->turn_rate_dps, -MAX_TURN_RATE_DPS, MAX_TURN_RATE_DPS);
        float half_diff = turn * DEG_TO_RAD * WHEEL_TRACK_M * 0.5f;
        out->left_motor = drive_wheel(&c->left_drive_pid, c->speed_setpoint_mps - half_diff,
                                      in->left_wheel_mps, in->dt);
        out->right_motor = drive_wheel(&c->right_drive_pid, c->speed_setpoint_mps + half_diff,
                                       in->right_wheel_mps, in->dt);
        out->motors_on = true;
    } else {
        c->speed_setpoint_mps = 0.0f;
    }
}

/* Decide DISABLED / BALANCING / FALLEN for this tick. */
static void update_state(balance_controller_t *c, float tilt_deg, bool enabled, float dt)
{
    float abs_tilt = fabsf(tilt_deg);

    if (abs_tilt > FALL_ANGLE_DEG) {
        c->state = BALANCE_FALLEN;
        c->upright_time_s = 0.0f;
        return;
    }

    switch (c->state) {
    case BALANCE_FALLEN:
        /* someone has to stand it back up and hold it there for a moment */
        if (abs_tilt < START_ANGLE_DEG) {
            c->upright_time_s += dt;
            if (c->upright_time_s >= RECOVER_TIME_S) {
                if (enabled) {
                    start_balancing(c);
                } else {
                    c->state = BALANCE_DISABLED;
                }
            }
        } else {
            c->upright_time_s = 0.0f;
        }
        break;

    case BALANCE_DISABLED:
        if (enabled && abs_tilt < START_ANGLE_DEG) {
            start_balancing(c);
        }
        break;

    case BALANCE_BALANCING:
        if (!enabled) {
            c->state = BALANCE_DISABLED;
        }
        break;
    }
}

void balance_control_step(balance_controller_t *c, const balance_inputs_t *in, balance_outputs_t *out)
{
    const behaviour_to_balance_t *cmd = &in->cmd;
    float tilt = comp_filter_update(&c->filter, in->tilt_rate_dps, in->accel_tilt_deg, in->dt);
    bool enabled = cmd->enable && in->cmd_age_s <= CMD_TIMEOUT_S;

    out->left_motor = 0.0f;
    out->right_motor = 0.0f;
    out->motors_on = false;

    if (c->drive_only) {
        drive_only_step(c, in, tilt, enabled, out);
        out->servo_deg = clampf(cmd->camera_pitch_deg + tilt, -SERVO_MAX_DEG, SERVO_MAX_DEG);
        out->tilt_deg = tilt;
        out->target_tilt_deg = 0.0f;
        out->fallen = (c->state == BALANCE_FALLEN);
        out->state = c->state;
        c->tick++;
        return;
    }

    update_state(c, tilt, enabled, in->dt);

    /* Outer loop: speed error -> how far to lean. */
    bool outer_tick = (c->tick % BALANCE_SPEED_LOOP_DIV) == 0;
    if (outer_tick) {
        float dt_outer = in->dt * BALANCE_SPEED_LOOP_DIV;
        float speed = 0.5f * (in->left_wheel_mps + in->right_wheel_mps);
        c->speed_filtered_mps += SPEED_FILTER_ALPHA * (speed - c->speed_filtered_mps);

        if (c->state == BALANCE_BALANCING) {
            /* ramp the setpoint so a sudden command doesn't jerk the robot */
            float wanted = clampf(cmd->forward_speed_mps, -MAX_SPEED_MPS, MAX_SPEED_MPS);
            float max_step = MAX_ACCEL_MPS2 * dt_outer;
            c->speed_setpoint_mps += clampf(wanted - c->speed_setpoint_mps, -max_step, max_step);

            /* Going too slow -> lean forward; holding a forward lean makes the inner
             * loop keep accelerating forward. Too fast -> lean back. */
            c->target_tilt_deg =
                pid_update(&c->speed_pid, c->speed_setpoint_mps - c->speed_filtered_mps, dt_outer);
        }
    }

    if (c->state == BALANCE_BALANCING) {
        /* Inner loop: leaning further forward than the target -> drive forward to get
         * the wheels back under the body. The gyro gives the D term directly. */
        float u = pid_update_with_rate(&c->angle_pid, tilt - c->target_tilt_deg, in->tilt_rate_dps,
                                       in->dt);

        /* Steering: feedforward (wheel speed difference the turn needs) plus a
         * correction from the measured turn rate. + turn = left = right wheel faster. */
        float turn_cmd = clampf(cmd->turn_rate_dps, -MAX_TURN_RATE_DPS, MAX_TURN_RATE_DPS);
        float turn_meas = (in->right_wheel_mps - in->left_wheel_mps) / WHEEL_TRACK_M * RAD_TO_DEG;
        float u_turn = (turn_cmd * DEG_TO_RAD * WHEEL_TRACK_M * 0.5f) / MOTOR_MAX_SPEED_MPS +
                       c->gains.turn_kp * (turn_cmd - turn_meas);
        u_turn = clampf(u_turn, -MAX_TURN_CMD, MAX_TURN_CMD);

        out->left_motor = clampf(add_deadband(u - u_turn), -1.0f, 1.0f);
        out->right_motor = clampf(add_deadband(u + u_turn), -1.0f, 1.0f);
        out->motors_on = true;
    }

    /* Camera: the body leaning forward by `tilt` points the camera down by the same
     * amount, so tilt the servo up by `tilt` to keep the commanded pitch relative
     * to the ground. */
    out->servo_deg = clampf(cmd->camera_pitch_deg + tilt, -SERVO_MAX_DEG, SERVO_MAX_DEG);

    out->tilt_deg = tilt;
    out->target_tilt_deg = c->target_tilt_deg;
    out->fallen = (c->state == BALANCE_FALLEN);
    out->state = c->state;
    c->tick++;
}

float balance_imu_raw_rate(const imu_sample_t *imu)
{
    return IMU_GYRO_SIGN * imu->gyro_dps[IMU_GYRO_AXIS];
}

void balance_imu_tilt(const imu_sample_t *imu, float gyro_bias_dps, float *tilt_rate_dps,
                      float *accel_tilt_deg)
{
    *tilt_rate_dps = balance_imu_raw_rate(imu) - gyro_bias_dps;
    *accel_tilt_deg = atan2f(IMU_ACCEL_FWD_SIGN * imu->accel_g[IMU_ACCEL_FWD_AXIS],
                             imu->accel_g[IMU_ACCEL_UP_AXIS]) * RAD_TO_DEG -
                      IMU_TILT_OFFSET_DEG;
}

const char *balance_state_name(balance_state_t s)
{
    switch (s) {
    case BALANCE_DISABLED:
        return "DISABLED";
    case BALANCE_BALANCING:
        return "BALANCING";
    case BALANCE_FALLEN:
        return "FALLEN";
    }
    return "?";
}

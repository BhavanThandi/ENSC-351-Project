/*
 * balance_control.h - the balance controller, with no hardware or threads.
 *
 * Each tick, balance.c reads the sensors, fills a balance_inputs_t, calls
 * balance_control_step(), and sends the outputs to the motors and servo.
 * Keeping the control logic pure means it can be unit-tested and run against
 * the simulated robot on a PC.
 *
 * Structure (cascaded control):
 *
 *   speed cmd --ramp--> [speed PI] --target tilt--> [tilt PD] --> motor cmd --+--> left
 *                          ^ wheel speed               ^ filtered tilt          |
 *   turn cmd  --------> [turn P + feedforward] ------------------------------- -+--> right
 *
 *   Outer loop (50 Hz): how fast are we going vs. asked? -> how far to lean.
 *   Inner loop (200 Hz): how far are we leaning vs. target? -> drive the wheels
 *   under the body to correct it.
 *
 * States:
 *   DISABLED  - motors off (enable = false, Behaviour silent, or too far tilted to start)
 *   BALANCING - motors on
 *   FALLEN    - tilted past FALL_ANGLE_DEG; motors off until held upright for RECOVER_TIME_S
 *
 * Drive-only mode (balance_control_set_drive_only) skips balancing, for a robot
 * resting on stabilizer wheels: each wheel runs its own speed loop
 *
 *   speed, turn cmd --ramp--> wheel speed targets --> [feedforward + PI per wheel] --> motors
 *
 * BALANCING then means "driving", and FALLEN means tipped past DRIVE_TIP_ANGLE_DEG.
 */
#ifndef BALANCE_BALANCE_CONTROL_H
#define BALANCE_BALANCE_CONTROL_H

#include <stdbool.h>
#include <stdint.h>

#include "balance/comp_filter.h"
#include "balance/hw/balance_hw.h"
#include "balance/pid.h"
#include "interfaces/behaviour_to_balance.h"

typedef enum {
    BALANCE_DISABLED = 0,
    BALANCE_BALANCING,
    BALANCE_FALLEN,
} balance_state_t;

typedef struct {
    float dt;                     /* seconds since the last step */
    float tilt_rate_dps;          /* gyro tilt rate, bias removed (see balance_imu_tilt) */
    float accel_tilt_deg;         /* tilt from the accelerometer alone */
    float left_wheel_mps;         /* measured wheel speeds, + forward */
    float right_wheel_mps;
    behaviour_to_balance_t cmd;   /* latest command from Behaviour */
    float cmd_age_s;              /* how old cmd is; too old counts as enable = false */
} balance_inputs_t;

typedef struct {
    float left_motor;   /* -1..1 */
    float right_motor;  /* -1..1 */
    bool motors_on;     /* false: call bhw_motors_off() instead of setting duties */
    float servo_deg;    /* camera servo angle relative to the body, + up */
    float tilt_deg;     /* filtered tilt */
    float target_tilt_deg;
    bool fallen;
    balance_state_t state;
} balance_outputs_t;

/* Gains, adjustable at runtime (e.g. while tuning). Defaults come from balance_config.h. */
typedef struct {
    float filter_alpha;
    float angle_kp, angle_ki, angle_kd;
    float speed_kp, speed_ki;
    float turn_kp;
} balance_gains_t;

/* The defaults from balance_config.h. */
balance_gains_t balance_default_gains(void);

typedef struct {
    balance_gains_t gains;
    comp_filter_t filter;
    pid_ctrl_t angle_pid;
    pid_ctrl_t speed_pid;
    balance_state_t state;
    float target_tilt_deg;
    float speed_setpoint_mps; /* ramped toward the commanded speed */
    float speed_filtered_mps;
    float upright_time_s;     /* how long we've been near upright while FALLEN */
    uint32_t tick;
    bool drive_only;          /* see balance_control_set_drive_only */
    pid_ctrl_t left_drive_pid, right_drive_pid;
} balance_controller_t;

/* Start in DISABLED with the filter at the accelerometer's tilt, using `gains`
 * (pass NULL for the defaults). */
void balance_control_init(balance_controller_t *c, float initial_accel_tilt_deg,
                          const balance_gains_t *gains);

/* Change gains on the fly. Integrators are kept. */
void balance_control_set_gains(balance_controller_t *c, const balance_gains_t *gains);

/* Switch drive-only mode on or off (see the top of this file). Goes back to
 * DISABLED; the next enabled command starts driving or balancing again. */
void balance_control_set_drive_only(balance_controller_t *c, bool on);

/* True if ROBOT_DRIVE_ONLY is set in the environment (to anything but "" or "0").
 * balance.c and the simulated hardware both check it. */
bool balance_drive_only_requested(void);

void balance_control_step(balance_controller_t *c, const balance_inputs_t *in, balance_outputs_t *out);

/*
 * Turn a raw IMU sample into tilt rate and accelerometer tilt, using the axis
 * mapping in balance_config.h. gyro_bias_dps is subtracted from the rate.
 */
void balance_imu_tilt(const imu_sample_t *imu, float gyro_bias_dps, float *tilt_rate_dps,
                      float *accel_tilt_deg);

/* The raw (bias included) tilt-axis gyro reading, for calibration. */
float balance_imu_raw_rate(const imu_sample_t *imu);

const char *balance_state_name(balance_state_t s);

#endif /* BALANCE_BALANCE_CONTROL_H */

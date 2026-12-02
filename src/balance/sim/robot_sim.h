/*
 * robot_sim.h - a simulated two-wheeled balancing robot.
 *
 * Physics: an inverted pendulum (the body) on a wheeled base, driven by two
 * DC motors. Motor torque = stall torque * (duty - wheel speed / no-load speed),
 * so it weakens as the wheels speed up (back-EMF), with a deadband for gearbox
 * friction. The IMU and encoders are simulated from the state, with gyro bias
 * and noise.
 *
 * The numbers are estimates for our parts (JGB37-520 330 rpm motors, 65 mm
 * wheels, ~1.3 kg robot), close enough to check signs, structure and roughly
 * sensible gains. They are NOT a substitute for tuning on the real robot.
 */
#ifndef BALANCE_SIM_ROBOT_SIM_H
#define BALANCE_SIM_ROBOT_SIM_H

#include <stdbool.h>
#include <stdint.h>

#include "balance/hw/balance_hw.h"

typedef struct {
    double body_mass_kg;      /* everything above the axle */
    double com_height_m;      /* axle to body centre of mass */
    double body_inertia;      /* about its centre of mass, kg m^2 */
    double base_mass_kg;      /* wheels + motors, incl. wheel rotational inertia */
    double wheel_radius_m;
    double track_m;
    double yaw_inertia;       /* kg m^2 */
    double stall_torque_nm;   /* per motor, at the gearbox output */
    double no_load_speed_rads;
    double deadband;          /* duty fraction lost to friction */
    double motor_lag_s;       /* time constant of the motor responding to a new duty */
    double imu_lag_s;         /* MPU6050 digital low-pass filter delay */
    double rolling_drag;      /* N per m/s */
    double imu_height_m;      /* IMU above the axle */
    double imu_mount_deg;     /* IMU pitched forward on the body by this much; set it to
                               * IMU_TILT_OFFSET_DEG so the offset cancels as on the robot */
    double gyro_bias_dps;
    double gyro_noise_dps;
    double accel_noise_g;
    double counts_per_rev;
    double stabilizer_deg;    /* > 0: stabilizer wheels stop the body tipping past this (drive-only) */
} robot_sim_params_t;

typedef struct {
    robot_sim_params_t p;
    double theta, theta_dot;  /* tilt, rad, + forward lean */
    double x, x_dot;          /* axle position/speed along the ground, m */
    double yaw, yaw_rate;     /* rad, + left */
    double left_m, right_m;   /* distance each wheel has rolled */
    double x_ddot, theta_ddot;/* last accelerations, for the accelerometer */
    double u_left, u_right;   /* commanded motor duties -1..1 */
    double lag_left, lag_right; /* duties the motors are actually responding to */
    double imu_filt[6];       /* low-passed IMU readings (accel xyz, gyro xyz) */
    bool imu_filt_ready;
    bool held;                /* true: someone is holding it still (calibration) */
    bool on_floor;
    uint32_t rng;
} robot_sim_t;

/* Default parameters for our robot. */
robot_sim_params_t robot_sim_default_params(void);

/* Start still at tilt_deg, held (call robot_sim_release to let go). */
void robot_sim_init(robot_sim_t *s, const robot_sim_params_t *p, double tilt_deg);

void robot_sim_release(robot_sim_t *s);

/* Advance by dt seconds (internally in 1 ms substeps). */
void robot_sim_step(robot_sim_t *s, double dt);

void robot_sim_set_motors(robot_sim_t *s, double left, double right);

/* Sensor readings, in the same units the real hardware gives. */
void robot_sim_read_imu(robot_sim_t *s, imu_sample_t *out);
void robot_sim_read_encoders(const robot_sim_t *s, int32_t *left, int32_t *right);

/* A shove: adds to the tilt rate. */
void robot_sim_push(robot_sim_t *s, double tilt_rate_dps);

double robot_sim_tilt_deg(const robot_sim_t *s);
double robot_sim_speed_mps(const robot_sim_t *s);
double robot_sim_yaw_rate_dps(const robot_sim_t *s);

#endif /* BALANCE_SIM_ROBOT_SIM_H */

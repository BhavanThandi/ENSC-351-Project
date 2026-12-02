#include "balance/sim/robot_sim.h"

#include <math.h>

#define G 9.81
#define PI 3.14159265358979323846
#define RAD_TO_DEG (180.0 / PI)
#define DEG_TO_RAD (PI / 180.0)
#define SUBSTEP_S 0.001
#define FLOOR_ANGLE_RAD (75.0 * DEG_TO_RAD) /* where the body hits the ground */

robot_sim_params_t robot_sim_default_params(void)
{
    robot_sim_params_t p = {
        .body_mass_kg = 1.0,          /* board, battery, chassis */
        .com_height_m = 0.10,
        .body_inertia = 0.006,
        .base_mass_kg = 0.40,         /* motors + wheels, wheel spin inertia folded in */
        .wheel_radius_m = 0.0325,
        .track_m = 0.17,
        .yaw_inertia = 0.008,
        .stall_torque_nm = 0.6,       /* per motor: estimate for a JGB37-520 330 rpm at 11 V */
        .no_load_speed_rads = 34.6,   /* 330 rpm */
        .deadband = 0.05,
        .motor_lag_s = 0.015,
        .imu_lag_s = 0.004,           /* DLPF setting 3 (~44 Hz) */
        .rolling_drag = 0.3,
        .imu_height_m = 0.12,
        .gyro_bias_dps = 2.0,         /* the calibration has to remove this */
        .gyro_noise_dps = 0.1,
        .accel_noise_g = 0.005,
        .counts_per_rev = 1320.0,
        .stabilizer_deg = 0.0,        /* none: a plain two-wheeled robot */
    };
    return p;
}

/* Small deterministic noise source (so test runs are repeatable). */
static double noise(robot_sim_t *s, double amplitude)
{
    double sum = 0.0;
    for (int i = 0; i < 4; i++) { /* sum of uniforms ~ gaussian */
        s->rng = s->rng * 1664525u + 1013904223u;
        sum += (double)(s->rng >> 8) / (double)(1u << 24) - 0.5;
    }
    return sum * amplitude * 1.7; /* scale so amplitude ~ standard deviation */
}

void robot_sim_init(robot_sim_t *s, const robot_sim_params_t *p, double tilt_deg)
{
    s->p = *p;
    s->theta = tilt_deg * DEG_TO_RAD;
    s->theta_dot = 0.0;
    s->x = s->x_dot = 0.0;
    s->yaw = s->yaw_rate = 0.0;
    s->left_m = s->right_m = 0.0;
    s->x_ddot = s->theta_ddot = 0.0;
    s->u_left = s->u_right = 0.0;
    s->lag_left = s->lag_right = 0.0;
    s->imu_filt_ready = false;
    s->held = true;
    s->on_floor = false;
    s->rng = 12345u;
}

void robot_sim_release(robot_sim_t *s)
{
    s->held = false;
}

void robot_sim_set_motors(robot_sim_t *s, double left, double right)
{
    s->u_left = left < -1.0 ? -1.0 : (left > 1.0 ? 1.0 : left);
    s->u_right = right < -1.0 ? -1.0 : (right > 1.0 ? 1.0 : right);
}

/* Torque one motor puts on its wheel (+ = drive forward). */
static double motor_torque(const robot_sim_t *s, double duty, double wheel_ground_speed)
{
    const robot_sim_params_t *p = &s->p;
    /* friction eats the first `deadband` of duty */
    double mag = fabs(duty) - p->deadband;
    double effective = mag > 0.0 ? copysign(mag / (1.0 - p->deadband), duty) : 0.0;
    /* the motor turns relative to the body, so back-EMF depends on wheel minus body rotation */
    double rel_speed = wheel_ground_speed / p->wheel_radius_m - s->theta_dot;
    return p->stall_torque_nm * (effective - rel_speed / p->no_load_speed_rads);
}

static void physics_substep(robot_sim_t *s, double dt)
{
    const robot_sim_params_t *p = &s->p;

    /* motors don't respond instantly to a new duty */
    double k = dt / (p->motor_lag_s + dt);
    s->lag_left += k * (s->u_left - s->lag_left);
    s->lag_right += k * (s->u_right - s->lag_right);

    double half_track = p->track_m / 2.0;
    double v_left = s->x_dot - s->yaw_rate * half_track;
    double v_right = s->x_dot + s->yaw_rate * half_track;
    double tau_left = motor_torque(s, s->lag_left, v_left);
    double tau_right = motor_torque(s, s->lag_right, v_right);
    double tau = tau_left + tau_right;

    /*
     * Wheeled inverted pendulum (theta from vertical, + forward):
     *   (m + M) x''        + M L cos(th) th''  = M L sin(th) th'^2 + tau / r - drag x'
     *   M L cos(th) x''    + (I + M L^2) th''  = M g L sin(th) - tau
     * The motor pushes the wheels forward (+tau / r on the base) and the body
     * backward (-tau): that reaction is what lets the wheels "catch" the body.
     */
    double M = p->body_mass_kg, L = p->com_height_m, m = p->base_mass_kg, r = p->wheel_radius_m;
    double c = cos(s->theta), sn = sin(s->theta);
    double a11 = m + M, a12 = M * L * c;
    double a21 = M * L * c, a22 = p->body_inertia + M * L * L;
    double b1 = M * L * sn * s->theta_dot * s->theta_dot + tau / r - p->rolling_drag * s->x_dot;
    double b2 = M * G * L * sn - tau;
    double det = a11 * a22 - a12 * a21;
    double x_ddot = (b1 * a22 - a12 * b2) / det;
    double theta_ddot = (a11 * b2 - a21 * b1) / det;

    /* Resting on a stabilizer wheel and being pushed further onto it: the body
     * can't rotate, so the base just drives (the stabilizer takes the body's weight). */
    double stop = p->stabilizer_deg * DEG_TO_RAD;
    bool on_stop = stop > 0.0 && fabs(s->theta) >= stop - 1e-9 && theta_ddot * s->theta >= 0.0;
    if (on_stop) {
        theta_ddot = 0.0;
        s->theta_dot = 0.0;
        x_ddot = (tau / r - p->rolling_drag * s->x_dot) / (m + M);
    }

    double yaw_ddot = ((tau_right - tau_left) / r * half_track - 0.02 * s->yaw_rate) / p->yaw_inertia;

    /* semi-implicit Euler */
    s->x_dot += x_ddot * dt;
    s->theta_dot += theta_ddot * dt;
    s->yaw_rate += yaw_ddot * dt;
    s->x += s->x_dot * dt;
    s->theta += s->theta_dot * dt;
    s->yaw += s->yaw_rate * dt;
    s->x_ddot = x_ddot;
    s->theta_ddot = theta_ddot;

    if (stop > 0.0 && fabs(s->theta) > stop) {
        s->theta = copysign(stop, s->theta); /* landed on a stabilizer */
        s->theta_dot = 0.0;
    }

    if (fabs(s->theta) >= FLOOR_ANGLE_RAD) {
        /* lying on the ground: stop rotating, skid to a halt */
        s->theta = copysign(FLOOR_ANGLE_RAD, s->theta);
        s->theta_dot = 0.0;
        s->x_dot *= 0.9;
        s->yaw_rate *= 0.9;
        s->on_floor = true;
    } else {
        s->on_floor = false;
    }

    s->left_m += (s->x_dot - s->yaw_rate * half_track) * dt;
    s->right_m += (s->x_dot + s->yaw_rate * half_track) * dt;
}

/* What a perfect IMU would read right now: accel xyz (g), gyro xyz (deg/s, with bias). */
static void ideal_imu(const robot_sim_t *s, double v[6])
{
    const robot_sim_params_t *p = &s->p;
    double h = p->imu_height_m;
    double c = cos(s->theta), sn = sin(s->theta);
    double td2 = s->theta_dot * s->theta_dot;
    /* the sensor's own axes are pitched by imu_mount_deg relative to the body */
    double mount = p->imu_mount_deg * DEG_TO_RAD;
    double cm = cos(s->theta + mount), sm = sin(s->theta + mount);

    /* acceleration of the IMU point in the world, plus gravity -> specific force */
    double ax = s->x_ddot + h * (s->theta_ddot * c - td2 * sn);
    double az = -h * (s->theta_ddot * sn + td2 * c);
    double fx = ax, fz = az + G;

    /* rotate into the sensor frame (x forward, z up along the body, plus the mount) */
    v[0] = (fx * cm - fz * sm) / G;
    v[1] = 0.0;
    v[2] = (fx * sm + fz * cm) / G;
    v[3] = 0.0;
    v[4] = s->theta_dot * RAD_TO_DEG + p->gyro_bias_dps;
    v[5] = s->yaw_rate * RAD_TO_DEG;
}

static void substep(robot_sim_t *s, double dt)
{
    if (s->held) {
        s->theta_dot = 0.0;
        s->x_dot = 0.0;
        s->yaw_rate = 0.0;
        s->x_ddot = s->theta_ddot = 0.0;
    } else {
        physics_substep(s, dt);
    }

    /* the MPU6050's low-pass filter delays what the controller sees */
    double v[6];
    ideal_imu(s, v);
    double k = s->imu_filt_ready ? dt / (s->p.imu_lag_s + dt) : 1.0;
    for (int i = 0; i < 6; i++) {
        s->imu_filt[i] += k * (v[i] - s->imu_filt[i]);
    }
    s->imu_filt_ready = true;
}

void robot_sim_step(robot_sim_t *s, double dt)
{
    while (dt > 1e-9) {
        double h = dt < SUBSTEP_S ? dt : SUBSTEP_S;
        substep(s, h);
        dt -= h;
    }
}

void robot_sim_read_imu(robot_sim_t *s, imu_sample_t *out)
{
    if (!s->imu_filt_ready) {
        ideal_imu(s, s->imu_filt);
        s->imu_filt_ready = true;
    }
    double an = s->p.accel_noise_g, gn = s->p.gyro_noise_dps;
    for (int i = 0; i < 3; i++) {
        out->accel_g[i] = (float)(s->imu_filt[i] + noise(s, an));
        out->gyro_dps[i] = (float)(s->imu_filt[3 + i] + noise(s, gn));
    }
}

void robot_sim_read_encoders(const robot_sim_t *s, int32_t *left, int32_t *right)
{
    /* encoders sit on the motor shafts, so they measure wheel rotation relative to the body */
    double r = s->p.wheel_radius_m;
    double per_rad = s->p.counts_per_rev / (2.0 * PI);
    *left = (int32_t)lround((s->left_m / r - s->theta) * per_rad);
    *right = (int32_t)lround((s->right_m / r - s->theta) * per_rad);
}

void robot_sim_push(robot_sim_t *s, double tilt_rate_dps)
{
    s->theta_dot += tilt_rate_dps * DEG_TO_RAD;
}

double robot_sim_tilt_deg(const robot_sim_t *s)
{
    return s->theta * RAD_TO_DEG;
}

double robot_sim_speed_mps(const robot_sim_t *s)
{
    return s->x_dot;
}

double robot_sim_yaw_rate_dps(const robot_sim_t *s)
{
    return s->yaw_rate * RAD_TO_DEG;
}

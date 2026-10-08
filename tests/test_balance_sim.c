/*
 * test_balance_sim.c - runs the real balance controller against the simulated
 * robot (faster than real time) and checks it actually balances.
 *
 * Usage: test_balance_sim [trace]    ("trace" prints tilt/speed every 50 ms)
 *
 * The harness does what balance.c does each tick: read the IMU and encoders,
 * compute tilt rate and wheel speeds, step the controller, drive the motors.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "balance/balance_config.h"
#include "balance/balance_control.h"
#include "balance/comp_filter.h"
#include "balance/sim/robot_sim.h"
#include "balance/wheel_speed.h"
#include "test_util.h"

#define DT (1.0f / BALANCE_RATE_HZ)

static bool s_trace = false;

typedef struct {
    robot_sim_t sim;
    balance_controller_t ctrl;
    wheel_speed_t ws_left, ws_right;
    float gyro_bias;
    behaviour_to_balance_t cmd;
    balance_outputs_t out;
    double t;
} harness_t;

static void harness_init(harness_t *h, double tilt_deg)
{
    memset(h, 0, sizeof(*h));
    robot_sim_params_t p = robot_sim_default_params();
    robot_sim_init(&h->sim, &p, tilt_deg);

    /* gyro calibration while the robot is held still */
    gyro_calib_t cal;
    gyro_calib_start(&cal);
    imu_sample_t imu;
    while (gyro_calib_count(&cal) < GYRO_CALIB_SAMPLES) {
        robot_sim_step(&h->sim, DT);
        robot_sim_read_imu(&h->sim, &imu);
        gyro_calib_add(&cal, balance_imu_raw_rate(&imu));
    }
    CHECK(gyro_calib_ok(&cal, GYRO_CALIB_MAX_SPREAD_DPS));
    h->gyro_bias = gyro_calib_bias(&cal);
    CHECK(fabsf(h->gyro_bias - (float)p.gyro_bias_dps) < 0.1f);

    float rate, accel_tilt;
    robot_sim_read_imu(&h->sim, &imu);
    balance_imu_tilt(&imu, h->gyro_bias, &rate, &accel_tilt);
    balance_control_init(&h->ctrl, accel_tilt, NULL);
    wheel_speed_init(&h->ws_left, (float)p.counts_per_rev, (float)(2.0 * p.wheel_radius_m), DT);
    wheel_speed_init(&h->ws_right, (float)p.counts_per_rev, (float)(2.0 * p.wheel_radius_m), DT);
}

static void harness_step(harness_t *h)
{
    imu_sample_t imu;
    int32_t left, right;
    robot_sim_read_imu(&h->sim, &imu);
    robot_sim_read_encoders(&h->sim, &left, &right);

    balance_inputs_t in;
    memset(&in, 0, sizeof(in));
    in.dt = DT;
    balance_imu_tilt(&imu, h->gyro_bias, &in.tilt_rate_dps, &in.accel_tilt_deg);
    in.left_wheel_mps = wheel_speed_update(&h->ws_left, left);
    in.right_wheel_mps = wheel_speed_update(&h->ws_right, right);
    in.cmd = h->cmd;
    in.cmd_age_s = 0.0f;

    balance_control_step(&h->ctrl, &in, &h->out);

    if (h->out.motors_on) {
        if (h->sim.held) {
            robot_sim_release(&h->sim); /* let go once the controller takes over */
        }
        robot_sim_set_motors(&h->sim, h->out.left_motor, h->out.right_motor);
    } else {
        robot_sim_set_motors(&h->sim, 0.0, 0.0);
    }
    robot_sim_step(&h->sim, DT);
    h->t += DT;

    if (s_trace && ((int)lround(h->t / DT) % 10) == 0) {
        printf("  t=%5.2f tilt=%+6.2f est=%+6.2f target=%+5.2f speed=%+5.2f yaw=%+6.1f motors=%+5.2f/%+5.2f %s\n",
               h->t, robot_sim_tilt_deg(&h->sim), h->out.tilt_deg, h->out.target_tilt_deg,
               robot_sim_speed_mps(&h->sim), robot_sim_yaw_rate_dps(&h->sim), h->out.left_motor,
               h->out.right_motor, balance_state_name(h->out.state));
    }
}

typedef struct {
    double max_abs_tilt;
    double mean_speed;
    double mean_yaw_rate;
    bool fell;
} stats_t;

/* Run for `seconds`; statistics cover only the last `measure_s` seconds. */
static stats_t run(harness_t *h, double seconds, double measure_s)
{
    stats_t st = { 0 };
    int steps = (int)lround(seconds / DT);
    int measure_from = steps - (int)lround(measure_s / DT);
    int n = 0;
    for (int i = 0; i < steps; i++) {
        harness_step(h);
        if (h->out.fallen || h->sim.on_floor) {
            st.fell = true;
        }
        if (i >= measure_from) {
            double tilt = fabs(robot_sim_tilt_deg(&h->sim));
            if (tilt > st.max_abs_tilt) {
                st.max_abs_tilt = tilt;
            }
            st.mean_speed += robot_sim_speed_mps(&h->sim);
            st.mean_yaw_rate += robot_sim_yaw_rate_dps(&h->sim);
            n++;
        }
    }
    if (n > 0) {
        st.mean_speed /= n;
        st.mean_yaw_rate /= n;
    }
    return st;
}

static void test_balance_in_place(void)
{
    harness_t h;
    harness_init(&h, 3.0);
    h.cmd.enable = true;
    stats_t st = run(&h, 10.0, 8.0);
    printf("balance in place: max tilt %.2f deg, drift %.3f m, fell=%d\n", st.max_abs_tilt,
           h.sim.x, st.fell);
    CHECK(!st.fell);
    CHECK(st.max_abs_tilt < 3.0);
    CHECK(fabs(h.sim.x) < 0.5);
}

static void test_drive(float speed)
{
    harness_t h;
    harness_init(&h, 0.0);
    h.cmd.enable = true;
    run(&h, 3.0, 0.0);
    h.cmd.forward_speed_mps = speed;
    stats_t st = run(&h, 6.0, 2.0);
    printf("drive %+.1f m/s: mean speed %+.3f, max tilt %.2f, fell=%d\n", speed, st.mean_speed,
           st.max_abs_tilt, st.fell);
    CHECK(!st.fell);
    CHECK(fabs(st.mean_speed - speed) < 0.1);

    h.cmd.forward_speed_mps = 0.0f;
    st = run(&h, 5.0, 1.0);
    printf("  stop: mean speed %+.3f, fell=%d\n", st.mean_speed, st.fell);
    CHECK(!st.fell);
    CHECK(fabs(st.mean_speed) < 0.05);
}

static void test_turn(void)
{
    harness_t h;
    harness_init(&h, 0.0);
    h.cmd.enable = true;
    run(&h, 3.0, 0.0);
    h.cmd.turn_rate_dps = 45.0f;
    stats_t st = run(&h, 4.0, 2.0);
    printf("turn left 45 deg/s: mean yaw rate %+.1f, max tilt %.2f, fell=%d\n", st.mean_yaw_rate,
           st.max_abs_tilt, st.fell);
    CHECK(!st.fell);
    CHECK(fabs(st.mean_yaw_rate - 45.0) < 15.0);
}

static void test_push(void)
{
    harness_t h;
    harness_init(&h, 0.0);
    h.cmd.enable = true;
    run(&h, 3.0, 0.0);
    robot_sim_push(&h.sim, 60.0);
    stats_t st = run(&h, 4.0, 1.0);
    printf("push 60 deg/s: tilt afterwards %.2f, fell=%d\n", st.max_abs_tilt, st.fell);
    CHECK(!st.fell);
    CHECK(st.max_abs_tilt < 3.0);
}

static void test_disable_falls(void)
{
    harness_t h;
    harness_init(&h, 0.0);
    h.cmd.enable = true;
    run(&h, 2.0, 0.0);
    h.cmd.enable = false;
    stats_t st = run(&h, 4.0, 0.5);
    printf("disable: fell=%d, state=%s\n", st.fell, balance_state_name(h.out.state));
    CHECK(st.fell);
    CHECK(h.out.fallen);
    CHECK(!h.out.motors_on);
}

int main(int argc, char **argv)
{
    s_trace = argc > 1 && strcmp(argv[1], "trace") == 0;
    test_balance_in_place();
    test_drive(0.3f);
    test_drive(-0.3f);
    test_turn();
    test_push();
    test_disable_falls();
    printf("test_balance_sim: all passed\n");
    return 0;
}

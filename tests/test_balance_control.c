/*
 * test_balance_control.c - unit tests for the balance building blocks and the
 * controller's state machine and signs.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "balance/balance_config.h"
#include "balance/balance_control.h"
#include "balance/comp_filter.h"
#include "balance/pid.h"
#include "balance/wheel_speed.h"
#include "test_util.h"

#define DT (1.0f / BALANCE_RATE_HZ)
#define NEAR(a, b, tol) (fabsf((float)(a) - (float)(b)) <= (tol))

static void test_pid(void)
{
    pid_ctrl_t pid;

    pid_init(&pid, 2.0f, 0.0f, 0.0f, 0.0f, 10.0f);
    CHECK(NEAR(pid_update(&pid, 3.0f, 0.01f), 6.0f, 1e-6f));
    CHECK(NEAR(pid_update(&pid, 100.0f, 0.01f), 10.0f, 1e-6f)); /* output clamp */

    /* integral builds up, then stops at i_limit */
    pid_init(&pid, 0.0f, 1.0f, 0.0f, 0.5f, 10.0f);
    CHECK(NEAR(pid_update(&pid, 1.0f, 0.1f), 0.1f, 1e-6f));
    for (int i = 0; i < 100; i++) {
        pid_update(&pid, 1.0f, 0.1f);
    }
    CHECK(NEAR(pid_update(&pid, 1.0f, 0.1f), 0.5f, 1e-6f));
    pid_reset(&pid);
    CHECK(NEAR(pid_update(&pid, 0.0f, 0.1f), 0.0f, 1e-6f));

    /* derivative: 0 on the first update, then change / dt */
    pid_init(&pid, 0.0f, 0.0f, 1.0f, 0.0f, 100.0f);
    CHECK(NEAR(pid_update(&pid, 1.0f, 0.1f), 0.0f, 1e-6f));
    CHECK(NEAR(pid_update(&pid, 2.0f, 0.1f), 10.0f, 1e-4f));
    CHECK(NEAR(pid_update_with_rate(&pid, 0.0f, 7.0f, 0.1f), 7.0f, 1e-6f));
}

static void test_comp_filter(void)
{
    comp_filter_t f;

    /* no rotation, accelerometer says 10 deg: converges there */
    comp_filter_init(&f, 0.98f, 0.0f);
    for (int i = 0; i < 400; i++) {
        comp_filter_update(&f, 0.0f, 10.0f, DT);
    }
    CHECK(NEAR(f.angle_deg, 10.0f, 0.1f));

    /* rotating at 20 deg/s with a matching accelerometer: tracks it */
    comp_filter_init(&f, 0.98f, 0.0f);
    float truth = 0.0f;
    for (int i = 0; i < 200; i++) {
        truth += 20.0f * DT;
        comp_filter_update(&f, 20.0f, truth, DT);
    }
    CHECK(NEAR(f.angle_deg, truth, 0.1f));

    /* calibration */
    gyro_calib_t cal;
    gyro_calib_start(&cal);
    for (int i = 0; i < 100; i++) {
        gyro_calib_add(&cal, (i % 2) ? 2.1f : 1.9f);
    }
    CHECK(gyro_calib_count(&cal) == 100);
    CHECK(NEAR(gyro_calib_bias(&cal), 2.0f, 1e-4f));
    CHECK(gyro_calib_ok(&cal, 0.5f));
    gyro_calib_add(&cal, 9.0f); /* someone bumped it */
    CHECK(!gyro_calib_ok(&cal, 0.5f));
}

static void test_wheel_speed(void)
{
    wheel_speed_t ws;
    wheel_speed_init(&ws, 1000.0f, 0.1f, 0.01f);
    float metres_per_count = 3.14159265f * 0.1f / 1000.0f;

    int32_t count = 0;
    float speed = 0.0f;
    for (int i = 0; i < 30; i++) {
        speed = wheel_speed_update(&ws, count);
        count += 5;
    }
    CHECK(NEAR(speed, 5.0f * metres_per_count / 0.01f, 1e-4f));

    /* counter wrap-around doesn't produce a huge spike */
    wheel_speed_init(&ws, 1000.0f, 0.1f, 0.01f);
    count = INT32_MAX - 20;
    for (int i = 0; i < 30; i++) {
        speed = wheel_speed_update(&ws, count);
        count = (int32_t)((uint32_t)count + 5u);
    }
    CHECK(NEAR(speed, 5.0f * metres_per_count / 0.01f, 1e-4f));
}

static void test_imu_tilt(void)
{
    imu_sample_t imu;
    memset(&imu, 0, sizeof(imu));
    /* leaning forward 10 deg with the default mounting (x forward, z up) */
    float th = 10.0f * 3.14159265f / 180.0f;
    imu.accel_g[IMU_ACCEL_FWD_AXIS] = IMU_ACCEL_FWD_SIGN * sinf(th);
    imu.accel_g[IMU_ACCEL_UP_AXIS] = cosf(th);
    imu.gyro_dps[IMU_GYRO_AXIS] = IMU_GYRO_SIGN * 5.0f;

    float rate, accel_tilt;
    balance_imu_tilt(&imu, 2.0f, &rate, &accel_tilt);
    CHECK(NEAR(accel_tilt, 10.0f - IMU_TILT_OFFSET_DEG, 0.01f));
    CHECK(NEAR(rate, 3.0f, 1e-5f));
    CHECK(NEAR(balance_imu_raw_rate(&imu), 5.0f, 1e-5f));
}

/* One controller step with a steady tilt. */
static balance_outputs_t step(balance_controller_t *c, float tilt, const behaviour_to_balance_t *cmd,
                              float cmd_age)
{
    balance_inputs_t in;
    memset(&in, 0, sizeof(in));
    in.dt = DT;
    in.accel_tilt_deg = tilt;
    in.cmd = *cmd;
    in.cmd_age_s = cmd_age;
    balance_outputs_t out;
    balance_control_step(c, &in, &out);
    return out;
}

static void test_controller_states(void)
{
    balance_controller_t c;
    behaviour_to_balance_t cmd;
    memset(&cmd, 0, sizeof(cmd));
    balance_outputs_t out;

    /* disabled by default: motors off */
    balance_control_init(&c, 0.0f, NULL);
    out = step(&c, 0.0f, &cmd, 0.0f);
    CHECK(out.state == BALANCE_DISABLED && !out.motors_on && !out.fallen);

    /* enable while upright -> balancing */
    cmd.enable = true;
    out = step(&c, 0.0f, &cmd, 0.0f);
    CHECK(out.state == BALANCE_BALANCING && out.motors_on);

    /* stale command -> disabled */
    out = step(&c, 0.0f, &cmd, CMD_TIMEOUT_S + 0.1f);
    CHECK(out.state == BALANCE_DISABLED && !out.motors_on);

    /* won't start from too far tilted (past START_ANGLE_DEG, short of FALL_ANGLE_DEG) */
    const float too_far = 0.5f * (START_ANGLE_DEG + FALL_ANGLE_DEG);
    balance_control_init(&c, too_far, NULL);
    out = step(&c, too_far, &cmd, 0.0f);
    CHECK(out.state == BALANCE_DISABLED && !out.motors_on);

    /* falls past the limit -> fallen, motors off */
    balance_control_init(&c, 0.0f, NULL);
    step(&c, 0.0f, &cmd, 0.0f);
    balance_control_init(&c, 60.0f, NULL);
    out = step(&c, 60.0f, &cmd, 0.0f);
    CHECK(out.state == BALANCE_FALLEN && out.fallen && !out.motors_on);

    /* stood back up and held: resumes after RECOVER_TIME_S */
    c.filter.angle_deg = 0.0f;
    int ticks = 0;
    do {
        out = step(&c, 0.0f, &cmd, 0.0f);
        ticks++;
    } while (out.state == BALANCE_FALLEN && ticks < 1000);
    CHECK(out.state == BALANCE_BALANCING);
    CHECK(NEAR(ticks * DT, RECOVER_TIME_S, 2 * DT));
}

static void test_controller_signs(void)
{
    balance_controller_t c;
    behaviour_to_balance_t cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.enable = true;
    balance_outputs_t out;

    /* leaning forward -> drive forward */
    balance_control_init(&c, 3.0f, NULL);
    out = step(&c, 3.0f, &cmd, 0.0f);
    CHECK(out.left_motor > 0.0f && out.right_motor > 0.0f);

    /* leaning back -> drive backward */
    balance_control_init(&c, -3.0f, NULL);
    out = step(&c, -3.0f, &cmd, 0.0f);
    CHECK(out.left_motor < 0.0f && out.right_motor < 0.0f);

    /* turn left -> right wheel faster */
    balance_control_init(&c, 0.0f, NULL);
    cmd.turn_rate_dps = 60.0f;
    out = step(&c, 0.0f, &cmd, 0.0f);
    CHECK(out.right_motor > out.left_motor);
    cmd.turn_rate_dps = 0.0f;

    /* camera: body leaning forward 5 deg, want the camera 10 deg up -> servo at 15 */
    balance_control_init(&c, 5.0f, NULL);
    cmd.camera_pitch_deg = 10.0f;
    out = step(&c, 5.0f, &cmd, 0.0f);
    CHECK(NEAR(out.servo_deg, 15.0f, 0.1f));
    cmd.camera_pitch_deg = 200.0f;
    out = step(&c, 5.0f, &cmd, 0.0f);
    CHECK(NEAR(out.servo_deg, SERVO_MAX_DEG, 1e-4f));
}

int main(void)
{
    test_pid();
    test_comp_filter();
    test_wheel_speed();
    test_imu_tilt();
    test_controller_states();
    test_controller_signs();
    printf("test_balance_control: all passed\n");
    return 0;
}

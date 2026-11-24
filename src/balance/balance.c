/*
 * balance.c - Balance and Motors module (owner: Bhavan)
 *
 * The real-time loop:
 *   1. At startup, calibrate the gyro bias (robot must be held still ~2.5 s).
 *   2. Every 5 ms: read the IMU and encoders, run balance_control_step(),
 *      drive the motors and camera servo, publish status to Behaviour.
 *
 * All control logic is in balance_control.c; all hardware access goes through
 * hw/balance_hw.h, so the same loop runs on the board and in simulation.
 *
 * Drive-only mode (ROBOT_DRIVE_ONLY=1 in the environment): no balancing, for a
 * robot on stabilizer wheels. Only the motors and encoders are required then; a
 * missing IMU or servo is reported and the robot drives anyway (tilt reads 0).
 */
#include "balance/balance.h"

#include <stdio.h>
#include <sys/mman.h>

#include "balance/balance_config.h"
#include "balance/balance_control.h"
#include "balance/comp_filter.h"
#include "balance/hw/balance_hw.h"
#include "balance/wheel_speed.h"
#include "common/module_thread.h"
#include "common/time_util.h"
#include "interfaces/balance_to_behaviour.h"
#include "interfaces/behaviour_to_balance.h"

#define CALIB_ATTEMPTS 5

static balance_io_t s_io;
static module_thread_t s_thread;
static bool s_hw_ready = false;
static balance_gains_t s_gains; /* set before the thread starts; read once by balance_loop */
static bool s_drive_only = false; /* set in balance_init, before the thread starts */
static bool s_have_imu = true;    /* false only in drive-only mode without an IMU */

/* Loop statistics, printed when the module stops. */
static struct {
    uint64_t ticks;
    uint64_t overruns;     /* ticks that took longer than the period */
    uint64_t imu_errors;
    uint64_t max_work_ns;  /* longest time spent working in one tick */
} s_stats;

static void publish_status(float tilt_deg, float left_mps, float right_mps, bool fallen)
{
    balance_to_behaviour_t status = { 0 };
    status.timestamp_ns = time_now_ns();
    status.tilt_deg = tilt_deg;
    status.left_wheel_mps = left_mps;
    status.right_wheel_mps = right_mps;
    status.fallen = fallen;
    mailbox_publish(s_io.status_out, &status);
}

/*
 * Average the gyro while the robot is still. Retries if it was moved.
 * Returns false only if the thread was asked to stop.
 */
static bool calibrate(periodic_timer_t *timer, float *gyro_bias, float *accel_tilt)
{
    gyro_calib_t cal;
    imu_sample_t imu;
    float rate;

    for (int attempt = 1; attempt <= CALIB_ATTEMPTS; attempt++) {
        printf("[balance] calibrating gyro: hold the robot still...\n");
        gyro_calib_start(&cal);
        uint32_t fails = 0;
        while (gyro_calib_count(&cal) < GYRO_CALIB_SAMPLES) {
            if (!module_thread_should_run(&s_thread)) {
                return false;
            }
            if (bhw_read_imu(&imu) == 0) {
                fails = 0;
                gyro_calib_add(&cal, balance_imu_raw_rate(&imu));
                balance_imu_tilt(&imu, 0.0f, &rate, accel_tilt);
                publish_status(*accel_tilt, 0.0f, 0.0f, false); /* keep Behaviour informed */
            } else {
                /* Keep publishing so Behaviour and the watchdog know Balance is alive. */
                publish_status(0.0f, 0.0f, 0.0f, false);
                if (++fails % (2 * BALANCE_RATE_HZ) == 0) {
                    printf("[balance] IMU reads failing; check the wiring (balance_hwcheck imu)\n");
                }
                if (s_drive_only && fails >= BALANCE_RATE_HZ) {
                    printf("[balance] no IMU readings: driving without tilt\n");
                    s_have_imu = false;
                    *gyro_bias = 0.0f;
                    *accel_tilt = 0.0f;
                    return true;
                }
            }
            periodic_timer_wait(timer);
        }
        *gyro_bias = gyro_calib_bias(&cal);
        if (gyro_calib_ok(&cal, GYRO_CALIB_MAX_SPREAD_DPS)) {
            printf("[balance] gyro bias %.2f deg/s, tilt %.1f deg\n", *gyro_bias, *accel_tilt);
            return true;
        }
        printf("[balance] robot moved during calibration (spread %.1f deg/s), retrying\n",
               cal.max - cal.min);
    }
    printf("[balance] WARNING: calibration never settled; using bias %.2f deg/s anyway\n", *gyro_bias);
    return true;
}

static void *balance_loop(void *arg)
{
    (void)arg;
    const float dt = 1.0f / BALANCE_RATE_HZ;

    periodic_timer_t timer;
    periodic_timer_init(&timer, BALANCE_RATE_HZ);
    bhw_motors_off();

    float gyro_bias = 0.0f, accel_tilt = 0.0f;
    if (s_have_imu && !calibrate(&timer, &gyro_bias, &accel_tilt)) {
        return NULL;
    }

    balance_controller_t ctrl;
    balance_control_init(&ctrl, accel_tilt, &s_gains);
    if (s_drive_only) {
        balance_control_set_drive_only(&ctrl, true);
        printf("[balance] DRIVE-ONLY mode: not balancing, the robot must be on its stabilizers\n");
    }
    wheel_speed_t left_speed, right_speed;
    wheel_speed_init(&left_speed, ENCODER_COUNTS_PER_REV, WHEEL_DIAMETER_M, dt);
    wheel_speed_init(&right_speed, ENCODER_COUNTS_PER_REV, WHEEL_DIAMETER_M, dt);

    uint32_t cmd_seq = 0;
    behaviour_to_balance_t cmd = { 0 };
    uint64_t cmd_ts = 0;
    bool have_cmd = false;
    int imu_fail_streak = 0;
    balance_outputs_t out = { 0 };

    while (module_thread_should_run(&s_thread)) {
        uint64_t start = time_now_ns();

        mailbox_read_latest(s_io.cmd_in, &cmd, &cmd_seq, &cmd_ts);
        have_cmd = have_cmd || cmd_seq != 0;

        imu_sample_t imu;
        bool imu_ok = s_have_imu && bhw_read_imu(&imu) == 0;
        if (s_have_imu && !imu_ok) {
            s_stats.imu_errors++;
            ++imu_fail_streak;
        } else {
            imu_fail_streak = 0;
        }
        if (!imu_ok && !s_drive_only) {
            bool blind = imu_fail_streak >= IMU_MAX_ERRORS;
            if (blind) {
                bhw_motors_off(); /* flying blind: stop */
                out.motors_on = false;
            }
            /* Still publish (as fallen once the motors are off), so Behaviour stops
             * and the watchdog knows this thread is alive. */
            publish_status(out.tilt_deg, 0.0f, 0.0f, out.fallen || blind);
            periodic_timer_wait(&timer);
            continue;
        }

        int32_t left_count, right_count;
        bhw_read_encoders(&left_count, &right_count);

        balance_inputs_t in = { 0 };
        in.dt = dt;
        if (imu_ok) {
            balance_imu_tilt(&imu, gyro_bias, &in.tilt_rate_dps, &in.accel_tilt_deg);
        } /* else drive-only without a working IMU: tilt stays 0 */
        in.left_wheel_mps = wheel_speed_update(&left_speed, left_count);
        in.right_wheel_mps = wheel_speed_update(&right_speed, right_count);
        in.cmd = cmd;
        if (!have_cmd) {
            in.cmd_age_s = 1e9f; /* never heard from Behaviour: stay disabled */
        } else {
            /* cmd may have been published after `start` was taken */
            in.cmd_age_s = cmd_ts > start ? 0.0f : (float)(start - cmd_ts) / (float)NS_PER_SEC;
        }

        balance_control_step(&ctrl, &in, &out);

        if (out.motors_on) {
            bhw_set_motors(out.left_motor, out.right_motor);
        } else {
            bhw_motors_off();
        }
        bhw_set_servo(out.servo_deg);
        publish_status(out.tilt_deg, in.left_wheel_mps, in.right_wheel_mps, out.fallen);

        uint64_t work = time_now_ns() - start;
        if (work > s_stats.max_work_ns) {
            s_stats.max_work_ns = work;
        }
        s_stats.ticks++;
        if (periodic_timer_wait(&timer)) {
            s_stats.overruns++;
        }
    }

    bhw_motors_off();
    return NULL;
}

int balance_init(const balance_io_t *io)
{
    if (io == NULL || io->cmd_in == NULL || io->status_out == NULL) {
        fprintf(stderr, "[balance] init: missing mailbox\n");
        return -1;
    }
    s_io = *io;
    s_gains = balance_default_gains();
    s_drive_only = balance_drive_only_requested();
    s_have_imu = true;

    if (s_drive_only) {
        /* only the motors and encoders are essential for driving */
        unsigned failed = bhw_open_parts(BHW_ALL);
        if (failed & (BHW_MOTORS | BHW_ENCODERS)) {
            fprintf(stderr, "[balance] drive-only mode needs the motors and encoders\n");
            bhw_cleanup();
            return -1;
        }
        if (failed & BHW_IMU) {
            s_have_imu = false;
            fprintf(stderr, "[balance] no IMU: driving without tilt readings\n");
        }
        if (failed & BHW_SERVO) {
            fprintf(stderr, "[balance] no camera servo: driving without it\n");
        }
    } else if (bhw_init() != 0) {
        return -1;
    }
    s_hw_ready = true;

    /* Keep all memory resident so the real-time loop never waits on a page fault. */
    if (mlockall(MCL_CURRENT | MCL_FUTURE) != 0) {
        fprintf(stderr, "[balance] mlockall failed (not root?); timing may be less steady\n");
    }
    return 0;
}

void balance_set_gains(const balance_gains_t *gains)
{
    if (gains != NULL) {
        s_gains = *gains;
    }
}

int balance_start(void)
{
    s_stats.ticks = s_stats.overruns = s_stats.imu_errors = s_stats.max_work_ns = 0;
    return module_thread_start(&s_thread, "balance", balance_loop, NULL, BALANCE_RT_PRIORITY);
}

void balance_stop(void)
{
    module_thread_stop(&s_thread);
    if (s_hw_ready) {
        bhw_motors_off();
    }
    if (s_stats.ticks > 0) {
        printf("[balance] %llu ticks, %llu overruns, %llu IMU errors, longest tick %.2f ms\n",
               (unsigned long long)s_stats.ticks, (unsigned long long)s_stats.overruns,
               (unsigned long long)s_stats.imu_errors, (double)s_stats.max_work_ns / 1e6);
    }
}

void balance_emergency_stop(void)
{
    if (s_hw_ready) {
        bhw_motors_off();
    }
}

void balance_cleanup(void)
{
    if (s_hw_ready) {
        bhw_cleanup();
        s_hw_ready = false;
    }
    s_io = (balance_io_t){ 0 };
}

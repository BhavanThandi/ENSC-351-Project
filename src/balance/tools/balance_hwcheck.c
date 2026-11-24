/*
 * balance_hwcheck.c - check the Balance hardware one piece at a time, on the
 * board, before trusting the balance loop with it. Run as root.
 *
 *   balance_hwcheck imu              print tilt (filtered), tilt rate, raw accel/gyro
 *   balance_hwcheck enc              print encoder counts and wheel speeds
 *   balance_hwcheck motor left 0.2   run one motor at a duty (-1..1) for 1 s
 *   balance_hwcheck motor right -0.2
 *   balance_hwcheck servo 20         move the camera servo to an angle
 *   balance_hwcheck off              set every motor output to 0 and disable it (the robot
 *                                    service runs this after a crash; see deploy/robot.service)
 *
 * Each check opens only the hardware it needs, so it works before every pin
 * in balance_config.h is right.
 * What to look for is in src/balance/README.md ("Bring-up checklist").
 * Ctrl+C stops the streaming commands.
 */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "balance/balance_config.h"
#include "balance/balance_control.h"
#include "balance/comp_filter.h"
#include "balance/hw/balance_hw.h"
#include "balance/wheel_speed.h"
#include "common/time_util.h"

static volatile sig_atomic_t s_quit = 0;

static void on_signal(int sig)
{
    (void)sig;
    s_quit = 1;
}

static int usage(void)
{
    fprintf(stderr, "usage: balance_hwcheck imu | enc | motor <left|right> <duty> | servo <deg> | off\n");
    return 2;
}

static void check_imu(void)
{
    printf("Lean the robot FORWARD: tilt and rate must go positive.\n");
    imu_sample_t imu;
    float rate, accel_tilt;
    while (bhw_read_imu(&imu) != 0 && !s_quit) {
        time_sleep_ms(10);
    }
    balance_imu_tilt(&imu, 0.0f, &rate, &accel_tilt);
    comp_filter_t f;
    comp_filter_init(&f, FILTER_ALPHA, accel_tilt);

    const float dt = 1.0f / BALANCE_RATE_HZ;
    periodic_timer_t timer;
    periodic_timer_init(&timer, BALANCE_RATE_HZ);
    for (uint32_t n = 0; !s_quit; n++) {
        if (bhw_read_imu(&imu) != 0) {
            printf("IMU read failed\n");
        } else {
            balance_imu_tilt(&imu, 0.0f, &rate, &accel_tilt);
            comp_filter_update(&f, rate, accel_tilt, dt);
            if (n % 20 == 0) { /* 10 Hz */
                printf("tilt %+7.2f (accel-only %+7.2f)  rate %+8.2f deg/s | "
                       "accel %+5.2f %+5.2f %+5.2f g  gyro %+7.2f %+7.2f %+7.2f\n",
                       f.angle_deg, accel_tilt, rate, imu.accel_g[0], imu.accel_g[1],
                       imu.accel_g[2], imu.gyro_dps[0], imu.gyro_dps[1], imu.gyro_dps[2]);
            }
        }
        periodic_timer_wait(&timer);
    }
}

static void check_encoders(void)
{
    printf("Roll the robot FORWARD by hand: both counts and speeds must go positive.\n");
    printf("One full wheel turn should change the count by about %.0f.\n", ENCODER_COUNTS_PER_REV);
    const float dt = 1.0f / BALANCE_RATE_HZ;
    wheel_speed_t ws_left, ws_right;
    wheel_speed_init(&ws_left, ENCODER_COUNTS_PER_REV, WHEEL_DIAMETER_M, dt);
    wheel_speed_init(&ws_right, ENCODER_COUNTS_PER_REV, WHEEL_DIAMETER_M, dt);

    periodic_timer_t timer;
    periodic_timer_init(&timer, BALANCE_RATE_HZ);
    for (uint32_t n = 0; !s_quit; n++) {
        int32_t left, right;
        bhw_read_encoders(&left, &right);
        float vl = wheel_speed_update(&ws_left, left);
        float vr = wheel_speed_update(&ws_right, right);
        if (n % 20 == 0) {
            printf("left %8d (%+.2f m/s)   right %8d (%+.2f m/s)\n", (int)left, vl, (int)right, vr);
        }
        periodic_timer_wait(&timer);
    }
}

static void check_motor(const char *side, float duty)
{
    bool left = strcmp(side, "left") == 0;
    if (!left && strcmp(side, "right") != 0) {
        usage();
        return;
    }
    if (duty > 0.5f || duty < -0.5f) {
        printf("Limiting duty to +-0.5 for a bench test.\n");
        duty = duty > 0.0f ? 0.5f : -0.5f;
    }
    printf("Running the %s motor at %+.2f for 1 s. Wheels OFF THE GROUND.\n", side, duty);
    printf("Positive duty must roll that wheel FORWARD; otherwise flip MOTOR_%s_SIGN.\n",
           left ? "LEFT" : "RIGHT");

    int32_t l0, r0, l1, r1;
    bhw_read_encoders(&l0, &r0);
    for (int i = 0; i < 100 && !s_quit; i++) {
        bhw_set_motors(left ? duty : 0.0f, left ? 0.0f : duty);
        time_sleep_ms(10);
    }
    bhw_motors_off();
    bhw_read_encoders(&l1, &r1);
    printf("Encoder change: left %+d, right %+d (the running wheel should match the duty's sign)\n",
           (int)(l1 - l0), (int)(r1 - r0));
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        return usage();
    }

    if (strcmp(argv[1], "off") == 0) {
        /* Sysfs PWM keeps its last duty when a program dies, so after a crash the
         * motors could keep running. Opening the outputs sets duty 0; closing disables them. */
        unsigned failed = bhw_open_parts(BHW_MOTORS);
        bhw_cleanup();
        printf("%s\n", failed ? "motor outputs: some could not be opened" : "motor outputs off");
        return failed ? 1 : 0;
    }

    /* Open only what this check needs, so a wrong pin for one part doesn't block
     * checking the others. `want` parts are nice to have: the motor check reports
     * encoder changes if it can, and every check opens the motors (which starts
     * them at 0 duty) so a duty left on by a crashed run gets cleared. */
    unsigned need, want = BHW_MOTORS;
    if (strcmp(argv[1], "imu") == 0) {
        need = BHW_IMU;
    } else if (strcmp(argv[1], "enc") == 0) {
        need = BHW_ENCODERS;
    } else if (strcmp(argv[1], "motor") == 0 && argc == 4) {
        need = BHW_MOTORS;
        want |= BHW_ENCODERS;
    } else if (strcmp(argv[1], "servo") == 0 && argc == 3) {
        need = BHW_SERVO;
    } else {
        return usage();
    }

    struct sigaction sa = { 0 };
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);

    unsigned failed = bhw_open_parts(need | want);
    if (failed & need) {
        bhw_cleanup();
        return 1;
    }
    if (failed & BHW_MOTORS) {
        printf("(Motors not opened; that's fine for this check.)\n");
    }
    if ((failed & BHW_ENCODERS) && (want & BHW_ENCODERS)) {
        printf("(Encoders not opened, so encoder changes will read 0.)\n");
    }
    bhw_motors_off();

    if (strcmp(argv[1], "imu") == 0) {
        check_imu();
    } else if (strcmp(argv[1], "enc") == 0) {
        check_encoders();
    } else if (strcmp(argv[1], "motor") == 0) {
        check_motor(argv[2], (float)atof(argv[3]));
    } else {
        float deg = (float)atof(argv[2]);
        printf("Servo to %+.1f deg (+ should tilt the camera UP, else flip SERVO_SIGN)\n", deg);
        bhw_set_servo(deg);
        time_sleep_ms(1000);
    }

    bhw_cleanup();
    return 0;
}

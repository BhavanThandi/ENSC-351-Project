/*
 * balance_demo.c - runs the real Balance module (its real-time thread and
 * all) with stand-in Behaviour commands, and prints what Balance reports.
 * On the host it drives the simulated robot; on the board, the real one.
 *
 * Usage: balance_demo [seconds] [hold] [drive] [gain=value ...]
 *   seconds  default 15; 0 = run until Ctrl+C
 *   hold     just balance in place (enable, zero speed). Use this for the
 *            first real-robot tests. Without it, the fake Behaviour drives
 *            forward/back, turns and pitches the camera.
 *   drive    drive-only mode: no balancing, for a robot on stabilizer wheels
 *            (same as ROBOT_DRIVE_ONLY=1). Works without the IMU.
 *   gain=value  override a gain from balance_config.h for this run, so tuning
 *            doesn't need a rebuild. Gains: angle_kp angle_ki angle_kd
 *            speed_kp speed_ki turn_kp alpha. Example:
 *              sudo ./balance_demo 0 hold angle_kp=0.35 angle_kd=0.008
 *            Copy the values that work back into balance_config.h.
 *
 * The first ~2.5 s is gyro calibration: hold the robot still and upright.
 */
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "balance/balance.h"
#include "common/mailbox.h"
#include "common/time_util.h"
#include "fake.h"

static volatile sig_atomic_t s_quit = 0;

static void on_signal(int sig)
{
    (void)sig;
    s_quit = 1;
}

/* Find the gain called `name` in `g`, or NULL if there isn't one. */
static float *gain_by_name(balance_gains_t *g, const char *name, size_t len)
{
    static const struct {
        const char *name;
        size_t offset;
    } table[] = {
        { "angle_kp", offsetof(balance_gains_t, angle_kp) },
        { "angle_ki", offsetof(balance_gains_t, angle_ki) },
        { "angle_kd", offsetof(balance_gains_t, angle_kd) },
        { "speed_kp", offsetof(balance_gains_t, speed_kp) },
        { "speed_ki", offsetof(balance_gains_t, speed_ki) },
        { "turn_kp", offsetof(balance_gains_t, turn_kp) },
        { "alpha", offsetof(balance_gains_t, filter_alpha) },
    };
    for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); i++) {
        if (strlen(table[i].name) == len && strncmp(table[i].name, name, len) == 0) {
            return (float *)((char *)g + table[i].offset);
        }
    }
    return NULL;
}

/* Apply one "name=value" argument. Returns 0 on success, -1 (with a message) if it's bad. */
static int parse_gain(balance_gains_t *g, const char *arg)
{
    const char *eq = strchr(arg, '=');
    float *field = gain_by_name(g, arg, (size_t)(eq - arg));
    if (field == NULL) {
        fprintf(stderr, "unknown gain '%.*s' (use angle_kp angle_ki angle_kd speed_kp speed_ki "
                        "turn_kp alpha)\n", (int)(eq - arg), arg);
        return -1;
    }
    char *end;
    float value = strtof(eq + 1, &end);
    if (end == eq + 1 || *end != '\0' || !(value >= 0.0f)) {
        fprintf(stderr, "bad value in '%s' (needs a number >= 0)\n", arg);
        return -1;
    }
    if (field == &g->filter_alpha && value > 1.0f) {
        fprintf(stderr, "alpha must be between 0 and 1\n");
        return -1;
    }
    *field = value;
    return 0;
}

int main(int argc, char **argv)
{
    double run_seconds = 15.0;
    bool hold = false;
    balance_gains_t gains = balance_default_gains();
    for (int i = 1; i < argc; i++) {
        if (strchr(argv[i], '=') != NULL) {
            if (parse_gain(&gains, argv[i]) != 0) {
                return 2;
            }
        } else if (strcmp(argv[i], "hold") == 0) {
            hold = true;
        } else if (strcmp(argv[i], "drive") == 0) {
            setenv("ROBOT_DRIVE_ONLY", "1", 1); /* read by balance_init */
        } else {
            run_seconds = atof(argv[i]);
        }
    }
    printf("Gains: angle_kp=%g angle_ki=%g angle_kd=%g speed_kp=%g speed_ki=%g turn_kp=%g alpha=%g\n",
           (double)gains.angle_kp, (double)gains.angle_ki, (double)gains.angle_kd,
           (double)gains.speed_kp, (double)gains.speed_ki, (double)gains.turn_kp,
           (double)gains.filter_alpha);

    struct sigaction sa = { 0 };
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);

    mailbox_t mb_cmd, mb_status;
    if (mailbox_init(&mb_cmd, sizeof(behaviour_to_balance_t)) != 0 ||
        mailbox_init(&mb_status, sizeof(balance_to_behaviour_t)) != 0) {
        return 1;
    }

    const balance_io_t io = { .cmd_in = &mb_cmd, .status_out = &mb_status };
    if (balance_init(&io) != 0) {
        fprintf(stderr, "balance failed to start\n");
        return 1;
    }
    balance_set_gains(&gains);
    if (balance_start() != 0) {
        fprintf(stderr, "balance failed to start\n");
        return 1;
    }
    if (!hold && fake_start(FAKE_BEHAVIOUR_TO_BALANCE, &mb_cmd) != 0) {
        return 1;
    }

    uint32_t seq_cmd = 0, seq_status = 0;
    behaviour_to_balance_t cmd = { 0 };
    balance_to_behaviour_t status = { 0 };
    uint64_t start = time_now_ns();
    periodic_timer_t timer;
    periodic_timer_init(&timer, 50);

    for (uint32_t tick = 0; !s_quit; tick++) {
        periodic_timer_wait(&timer);
        double t = (double)(time_now_ns() - start) / NS_PER_SEC;
        if (run_seconds > 0 && t > run_seconds) {
            break;
        }
        if (hold) {
            /* stand-in Behaviour: balance in place (sent at 50 Hz so it never goes stale) */
            behaviour_to_balance_t still = { 0 };
            still.timestamp_ns = time_now_ns();
            still.enable = true;
            mailbox_publish(&mb_cmd, &still);
        }
        if (tick % 12 != 0) { /* print ~4 times a second */
            continue;
        }
        mailbox_read_latest(&mb_cmd, &cmd, &seq_cmd, NULL);
        mailbox_read_latest(&mb_status, &status, &seq_status, NULL);
        printf("[%5.2fs] CMD en=%d fwd=%+.2f turn=%+5.1f pitch=%+4.1f | STATUS tilt=%+6.2f wheels=%+.2f/%+.2f%s\n",
               t, cmd.enable, cmd.forward_speed_mps, cmd.turn_rate_dps, cmd.camera_pitch_deg,
               status.tilt_deg, status.left_wheel_mps, status.right_wheel_mps,
               status.fallen ? " FALLEN" : "");
    }

    fake_stop_all();
    balance_stop();
    balance_cleanup();
    mailbox_destroy(&mb_cmd);
    mailbox_destroy(&mb_status);
    return status.fallen ? 1 : 0;
}

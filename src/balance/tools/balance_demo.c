/*
 * balance_demo.c - runs the real Balance module (its real-time thread and
 * all) with stand-in Behaviour commands, and prints what Balance reports.
 * On the host it drives the simulated robot; on the board, the real one.
 *
 * Usage: balance_demo [seconds] [hold]
 *   seconds  default 15; 0 = run until Ctrl+C
 *   hold     just balance in place (enable, zero speed). Use this for the
 *            first real-robot tests. Without it, the fake Behaviour drives
 *            forward/back, turns and pitches the camera.
 *
 * The first ~2.5 s is gyro calibration: hold the robot still and upright.
 */
#include <signal.h>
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

int main(int argc, char **argv)
{
    double run_seconds = (argc > 1) ? atof(argv[1]) : 15.0;
    bool hold = argc > 2 && strcmp(argv[2], "hold") == 0;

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
    if (balance_init(&io) != 0 || balance_start() != 0) {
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

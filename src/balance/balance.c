/*
 * balance.c - Balance and Motors stub (owner: Bhavan)
 *
 * Placeholder loop: reads commands and publishes a zeroed status.
 */
#include "balance/balance.h"

#include <stdio.h>

#include "common/module_thread.h"
#include "common/time_util.h"
#include "interfaces/balance_to_behaviour.h"
#include "interfaces/behaviour_to_balance.h"

#define BALANCE_RATE_HZ 200    /* placeholder; the inner loop should run at a few hundred Hz */
#define BALANCE_RT_PRIORITY 80 /* SCHED_FIFO priority, 1..99 (higher runs first) */

static balance_io_t s_io;
static module_thread_t s_thread;

static void *balance_loop(void *arg)
{
    (void)arg;

    periodic_timer_t timer;
    periodic_timer_init(&timer, BALANCE_RATE_HZ);

    uint32_t cmd_seq = 0;
    behaviour_to_balance_t cmd = { 0 }; /* enable = false until Behaviour says otherwise */

    while (module_thread_should_run(&s_thread)) {
        mailbox_read_latest(s_io.cmd_in, &cmd, &cmd_seq, NULL);

        // TODO(Bhavan): treat a stale command (old cmd.timestamp_ns) as enable = false.
        // TODO(Bhavan): read the MPU6050 over I2C and both wheel encoders.
        // TODO(Bhavan): complementary filter -> tilt angle (calibrate gyro bias at startup).
        // TODO(Bhavan): cascaded PID: speed loop (cmd.forward_speed_mps) -> target tilt ->
        //               balance loop -> motor command; add/subtract cmd.turn_rate_dps per wheel.
        // TODO(Bhavan): drive the motors only when cmd.enable; cut them and set fallen if tilted too far.
        // TODO(Bhavan): camera servo angle = cmd.camera_pitch_deg minus the current tilt.

        balance_to_behaviour_t status = { 0 };
        status.timestamp_ns = time_now_ns();
        mailbox_publish(s_io.status_out, &status);

        if (periodic_timer_wait(&timer)) {
            // TODO(Bhavan): count missed deadlines; they matter for a balance loop.
        }
    }

    // TODO(Bhavan): motors off before the thread exits.
    return NULL;
}

int balance_init(const balance_io_t *io)
{
    if (io == NULL || io->cmd_in == NULL || io->status_out == NULL) {
        fprintf(stderr, "[balance] init: missing mailbox\n");
        return -1;
    }
    s_io = *io;

    // TODO(Bhavan): open I2C, GPIO/PWM for the motor driver, encoders, servo PWM.
    // TODO(Bhavan): mlockall() so the real-time loop never waits on a page fault.
    return 0;
}

int balance_start(void)
{
    return module_thread_start(&s_thread, "balance", balance_loop, NULL, BALANCE_RT_PRIORITY);
}

void balance_stop(void)
{
    module_thread_stop(&s_thread);
}

void balance_cleanup(void)
{
    // TODO(Bhavan): close hardware handles.
    s_io = (balance_io_t){ 0 };
}

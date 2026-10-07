/*
 * controller.c - Bluetooth controller stub (owner: Albert)
 *
 * Placeholder loop: publishes "not connected".
 */
#include "behaviour/controller.h"

#include <stdio.h>

#include "common/module_thread.h"
#include "common/time_util.h"
#include "interfaces/controller_to_behaviour.h"

#define CONTROLLER_RATE_HZ 100 /* placeholder; really driven by input events */

static controller_io_t s_io;
static module_thread_t s_thread;

static void *controller_loop(void *arg)
{
    (void)arg;

    periodic_timer_t timer;
    periodic_timer_init(&timer, CONTROLLER_RATE_HZ);

    while (module_thread_should_run(&s_thread)) {
        // TODO(Albert): read the controller's /dev/input/event* device (evdev), map axes to -1..1
        //               (flip y so forward is +1) and buttons to CTRL_BTN_* bits.
        // TODO(Albert): only publish when input arrives, so a silent controller goes stale.

        controller_to_behaviour_t msg = { 0 };
        msg.timestamp_ns = time_now_ns();
        msg.connected = false;
        mailbox_publish(s_io.behaviour_out, &msg);

        periodic_timer_wait(&timer);
    }
    return NULL;
}

int controller_init(const controller_io_t *io)
{
    if (io == NULL || io->behaviour_out == NULL) {
        fprintf(stderr, "[controller] init: missing mailbox\n");
        return -1;
    }
    s_io = *io;

    // TODO(Albert): find and open the controller's input device.
    return 0;
}

int controller_start(void)
{
    return module_thread_start(&s_thread, "controller", controller_loop, NULL, 0);
}

void controller_stop(void)
{
    module_thread_stop(&s_thread);
}

void controller_cleanup(void)
{
    // TODO(Albert): close the input device.
    s_io = (controller_io_t){ 0 };
}

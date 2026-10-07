/*
 * behaviour.c - Behaviour and Safety stub (owner: Albert)
 *
 * Placeholder loop: reads every input and publishes a safe "motors off,
 * zero speed" command.
 */
#include "behaviour/behaviour.h"

#include <stdio.h>

#include "common/module_thread.h"
#include "common/time_util.h"
#include "interfaces/balance_to_behaviour.h"
#include "interfaces/behaviour_to_balance.h"
#include "interfaces/controller_to_behaviour.h"
#include "interfaces/vision_to_behaviour.h"
#include "interfaces/voice_to_behaviour.h"
#include "interfaces/web_to_behaviour.h"

#define BEHAVIOUR_RATE_HZ 50 /* placeholder */

static behaviour_io_t s_io;
static module_thread_t s_thread;

static void *behaviour_loop(void *arg)
{
    (void)arg;

    periodic_timer_t timer;
    periodic_timer_init(&timer, BEHAVIOUR_RATE_HZ);

    uint32_t vision_seq = 0, balance_seq = 0, web_seq = 0, voice_seq = 0, controller_seq = 0;
    vision_to_behaviour_t vision = { 0 };
    balance_to_behaviour_t balance = { 0 };
    web_to_behaviour_t web = { 0 };
    voice_to_behaviour_t voice = { 0 };
    controller_to_behaviour_t controller = { 0 };
    uint64_t controller_ts = 0;

    while (module_thread_should_run(&s_thread)) {
        mailbox_read_latest(s_io.vision_in, &vision, &vision_seq, NULL);
        mailbox_read_latest(s_io.balance_in, &balance, &balance_seq, NULL);
        mailbox_read_latest(s_io.web_in, &web, &web_seq, NULL);
        mailbox_read_latest(s_io.controller_in, &controller, &controller_seq, &controller_ts);
        if (mailbox_read_latest(s_io.voice_in, &voice, &voice_seq, NULL)) {
            // TODO(Albert): act on voice.command (STOP always; others only above a confidence threshold).
        }

        // TODO(Albert): mode state machine: FOLLOW / SEARCH / MANUAL / STOP.
        // TODO(Albert): MANUAL: controller sticks -> speed and turn; the controller always overrides.
        // TODO(Albert): FOLLOW: keep vision.offset_x near 0 and vision.distance_m near web.set_distance_m;
        //               camera pitch from vision.offset_y.
        // TODO(Albert): SEARCH: record the target's recent path; when lost, move slowly along it for 3-5 s.
        // TODO(Albert): stop rules: voice STOP, controller disconnected or stale, target lost past the
        //               search limits, balance.fallen, or any input mailbox going stale.

        behaviour_to_balance_t cmd = { 0 }; /* enable = false: motors off until real logic exists */
        cmd.timestamp_ns = time_now_ns();
        mailbox_publish(s_io.balance_out, &cmd);

        periodic_timer_wait(&timer);
    }
    return NULL;
}

int behaviour_init(const behaviour_io_t *io)
{
    if (io == NULL || io->vision_in == NULL || io->balance_in == NULL || io->web_in == NULL ||
        io->voice_in == NULL || io->controller_in == NULL || io->balance_out == NULL) {
        fprintf(stderr, "[behaviour] init: missing mailbox\n");
        return -1;
    }
    s_io = *io;

    // TODO(Albert): open the hardware watchdog.
    return 0;
}

int behaviour_start(void)
{
    return module_thread_start(&s_thread, "behaviour", behaviour_loop, NULL, 0);
}

void behaviour_stop(void)
{
    module_thread_stop(&s_thread);
}

void behaviour_cleanup(void)
{
    // TODO(Albert): close the watchdog cleanly.
    s_io = (behaviour_io_t){ 0 };
}

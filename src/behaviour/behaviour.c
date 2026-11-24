/*
 * behaviour.c - Behaviour and Safety module (owner: Albert)
 *
 * 50 times a second: read every input mailbox (with its publish time, so stale
 * inputs can be spotted), let behaviour_logic.c decide, and publish the command
 * to Balance. The rules themselves (modes, stop rules, following, searching,
 * controller override) are described in behaviour_logic.h.
 *
 * Mode changes are printed, with the reason, so the console shows why the robot
 * did what it did.
 */
#include "behaviour/behaviour.h"

#include <stdio.h>
#include <string.h>

#include "behaviour/behaviour_config.h"
#include "behaviour/behaviour_logic.h"
#include "common/module_thread.h"
#include "common/time_util.h"

static behaviour_io_t s_io;
static module_thread_t s_thread;

static void *behaviour_loop(void *arg)
{
    (void)arg;
    const float dt = 1.0f / BEHAVIOUR_RATE_HZ;

    periodic_timer_t timer;
    periodic_timer_init(&timer, BEHAVIOUR_RATE_HZ);

    uint32_t vision_seq = 0, balance_seq = 0, web_seq = 0, voice_seq = 0, controller_seq = 0;
    behaviour_inputs_t in;
    memset(&in, 0, sizeof(in));
    behaviour_logic_t logic;
    behaviour_logic_init(&logic);
    behaviour_mode_t last_mode = BMODE_STOP;
    const char *last_reason = "";
    uint32_t tick = 0;

    printf("[behaviour] started in STOP (balance in place)\n");

    while (module_thread_should_run(&s_thread)) {
        mailbox_read_latest(s_io.vision_in, &in.vision, &vision_seq, &in.vision_ts);
        mailbox_read_latest(s_io.balance_in, &in.balance, &balance_seq, &in.balance_ts);
        mailbox_read_latest(s_io.web_in, &in.web, &web_seq, &in.web_ts);
        mailbox_read_latest(s_io.controller_in, &in.controller, &controller_seq, &in.controller_ts);
        in.voice_new = mailbox_read_latest(s_io.voice_in, &in.voice, &voice_seq, NULL);
        if (in.voice_new) {
            printf("[behaviour] heard \"%s\" (confidence %.2f)\n", voice_command_name(in.voice.command),
                   (double)in.voice.confidence);
        }
        in.now_ns = time_now_ns();

        behaviour_to_balance_t cmd;
        behaviour_logic_step(&logic, &in, dt, &cmd);
        mailbox_publish(s_io.balance_out, &cmd);

        if (logic.mode != last_mode || strcmp(logic.reason, last_reason) != 0) {
            printf("[behaviour] %s: %s\n", behaviour_mode_name(logic.mode), logic.reason);
            fflush(stdout);
            last_mode = logic.mode;
            last_reason = logic.reason;
        }
        if ((logic.mode == BMODE_FOLLOW || logic.mode == BMODE_MANUAL) && ++tick % BEHAVIOUR_RATE_HZ == 0) {
            printf("[behaviour] %s: speed %+.2f m/s, turn %+.0f deg/s, camera %+.0f deg\n",
                   behaviour_mode_name(logic.mode), (double)cmd.forward_speed_mps,
                   (double)cmd.turn_rate_dps, (double)cmd.camera_pitch_deg);
            fflush(stdout);
        }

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
    s_io = (behaviour_io_t){ 0 };
}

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
#define MANUAL_MAX_SPEED_MPS 0.25f
#define MANUAL_MAX_TURN_DPS 45.0f
#define JOYSTICK_DEADZONE 0.10f
#define CONTROLLER_TIMEOUT_MS 250

// State machine for control modes
typedef enum {
    MODE_STOP,
    MODE_FOLLOW,
    MODE_SEARCH,
    MODE_MANUAL
} behaviour_mode_t;

static behaviour_io_t s_io;
static module_thread_t s_thread;

static float apply_deadzone(float value)
{
    if (value > -JOYSTICK_DEADZONE && value < JOYSTICK_DEADZONE) {
        return 0.0f;
    }

    return value;
}

static float clamp_axis(float value)
{
    if (value > 1.0f) {
        return 1.0f;
    }

    if (value < -1.0f) {
        return -1.0f;
    }

    return value;
}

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
    behaviour_mode_t mode = MODE_STOP;
    behaviour_mode_t previous_mode = MODE_STOP;
    bool stop_latched = false;

    while (module_thread_should_run(&s_thread)) {
        mailbox_read_latest(s_io.vision_in, &vision, &vision_seq, NULL);
        mailbox_read_latest(s_io.balance_in, &balance, &balance_seq, NULL);
        mailbox_read_latest(s_io.web_in, &web, &web_seq, NULL);
        mailbox_read_latest(s_io.controller_in, &controller, &controller_seq, &controller_ts);
        if (mailbox_read_latest(s_io.voice_in, &voice, &voice_seq, NULL)) {
            if (voice.command == VOICE_CMD_STOP) {
                stop_latched = true;
            }
        }

        // Check whether controller input is valid/recent
        uint64_t now_ns = time_now_ns();
        bool controller_fresh = controller_ts != 0 && now_ns >= controller_ts && (now_ns - controller_ts) <= (uint64_t)CONTROLLER_TIMEOUT_MS * NS_PER_MS;
        bool controller_valid = controller.connected && controller_fresh;

        // TODO(Albert): mode state machine: FOLLOW / SEARCH / MANUAL / STOP.

        // Clear stop latch
        if (web.mode == WEB_MODE_STOP) {
            stop_latched = false;
        }

        // Safety conditions
        if (balance.fallen || stop_latched) {
            mode = MODE_STOP;
        }

        // Webpage requests stop
        else if (web.mode == WEB_MODE_STOP) {
            mode = MODE_STOP;
        }

        //Webpage requests manual
        else if (web.mode == WEB_MODE_MANUAL) {
            if (controller_valid) {
                mode = MODE_MANUAL;
            }
            else {
                mode = MODE_STOP;
            }
        }

        // Webpage requests follow
        else if (web.mode == WEB_MODE_FOLLOW) {
            if (vision.target_detected) {
                mode = MODE_FOLLOW;
            }
            else {
                mode = MODE_SEARCH;
            }
        }

        // Default to stop
        else {
            mode = MODE_STOP;
        }
        // TODO(Albert): MANUAL: controller sticks -> speed and turn; the controller always overrides.
        // TODO(Albert): FOLLOW: keep vision.offset_x near 0 and vision.distance_m near web.set_distance_m;
        //               camera pitch from vision.offset_y.
        // TODO(Albert): SEARCH: record the target's recent path; when lost, move slowly along it for 3-5 s.
        // TODO(Albert): stop rules: voice STOP, controller disconnected or stale, target lost past the
        //               search limits, balance.fallen, or any input mailbox going stale.

        behaviour_to_balance_t cmd = { 0 }; /* enable = false: motors off until real logic exists */
        cmd.timestamp_ns = time_now_ns();

        // Disabled
        cmd.enable = false;
        cmd.forward_speed_mps = 0.0f;
        cmd.turn_rate_dps = 0.0f;
        cmd.camera_pitch_deg = 0.0f;

        // State-specific behaviour
        switch (mode) {
            case MODE_STOP:
                // No movement, do nothing
                break;

            case MODE_FOLLOW:
                // TODO: calculate commands
                break;
            
            case MODE_SEARCH:
                // TODO: implement target search
                break;
            
            case MODE_MANUAL:
                // TODO: calculate commands
                float forward = clamp_axis(apply_deadzone(controller.left_y));
                float steering = clamp_axis(apply_deadzone(controller.left_x));

                cmd.forward_speed_mps = forward * MANUAL_MAX_SPEED_MPS;
                cmd.turn_rate_dps = -steering * MANUAL_MAX_TURN_DPS;
                cmd.enable = false;
                break;
            
            default:
                mode = MODE_STOP;
                break;
        }

        // Debugging output to print manual mode commands
        if (mode == MODE_MANUAL) {
            static int print_counter = 0;
            if (++print_counter >= BEHAVIOUR_RATE_HZ) {
                printf("[manual] forward=%+.3f m/s, turn=%+.1f deg/s\n", cmd.forward_speed_mps, cmd.turn_rate_dps);
                print_counter = 0;
            }
        }

        // Debugging output to print current mode upon mode change
        if (mode != previous_mode) {
            const char *mode_name = "UNKNOWN";

            switch (mode) {
                case MODE_STOP:
                    mode_name = "STOP";
                    break;
                case MODE_FOLLOW:
                    mode_name = "FOLLOW";
                    break;
                case MODE_SEARCH:
                    mode_name = "SEARCH";
                    break;
                case MODE_MANUAL:
                    mode_name = "MANUAL";
                    break;
            }

            printf("Mode: %s \n", mode_name);
            fflush(stdout);
            previous_mode = mode;
        }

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
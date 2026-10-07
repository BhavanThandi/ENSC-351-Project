/*
 * fake_demo.c - runs the real Behaviour module against fake Vision, Balance,
 * Web, Voice and Controller, and prints what Behaviour sends to Balance.
 *
 * Usage: fake_demo [seconds]     (default 10; 0 = run until Ctrl+C)
 *
 * To test your own module the same way, copy this file, start your real
 * module, and fake_start() whatever it reads.
 */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>

#include "behaviour/behaviour.h"
#include "common/mailbox.h"
#include "common/time_util.h"
#include "fake.h"

#define PRINT_RATE_HZ 2

static volatile sig_atomic_t s_quit = 0;

static void on_signal(int sig)
{
    (void)sig;
    s_quit = 1;
}

int main(int argc, char **argv)
{
    double run_seconds = (argc > 1) ? atof(argv[1]) : 10.0;

    struct sigaction sa = { 0 };
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);

    mailbox_t mb_vision, mb_balance_status, mb_web, mb_voice, mb_controller, mb_cmd;
    if (mailbox_init(&mb_vision, sizeof(vision_to_behaviour_t)) != 0 ||
        mailbox_init(&mb_balance_status, sizeof(balance_to_behaviour_t)) != 0 ||
        mailbox_init(&mb_web, sizeof(web_to_behaviour_t)) != 0 ||
        mailbox_init(&mb_voice, sizeof(voice_to_behaviour_t)) != 0 ||
        mailbox_init(&mb_controller, sizeof(controller_to_behaviour_t)) != 0 ||
        mailbox_init(&mb_cmd, sizeof(behaviour_to_balance_t)) != 0) {
        fprintf(stderr, "mailbox_init failed\n");
        return 1;
    }

    /* the real Behaviour stub */
    const behaviour_io_t io = {
        .vision_in = &mb_vision,
        .balance_in = &mb_balance_status,
        .web_in = &mb_web,
        .voice_in = &mb_voice,
        .controller_in = &mb_controller,
        .balance_out = &mb_cmd,
    };
    if (behaviour_init(&io) != 0 || behaviour_start() != 0) {
        fprintf(stderr, "behaviour failed to start\n");
        return 1;
    }

    /* fakes for everything Behaviour reads */
    if (fake_start(FAKE_VISION_TO_BEHAVIOUR, &mb_vision) != 0 ||
        fake_start(FAKE_BALANCE_TO_BEHAVIOUR, &mb_balance_status) != 0 ||
        fake_start(FAKE_WEB_TO_BEHAVIOUR, &mb_web) != 0 ||
        fake_start(FAKE_VOICE_TO_BEHAVIOUR, &mb_voice) != 0 ||
        fake_start(FAKE_CONTROLLER_TO_BEHAVIOUR, &mb_controller) != 0) {
        fprintf(stderr, "fake_start failed\n");
        return 1;
    }

    printf("fake_demo: real Behaviour + fake inputs, %s\n",
           run_seconds > 0 ? "running" : "Ctrl+C to stop");

    /* The demo reads the same mailboxes as Behaviour, with its own bookmarks,
     * so it can show what went in next to what came out. */
    uint32_t seq_vision = 0, seq_balance = 0, seq_web = 0, seq_voice = 0, seq_ctrl = 0, seq_cmd = 0;
    vision_to_behaviour_t vision = { 0 };
    balance_to_behaviour_t balance = { 0 };
    web_to_behaviour_t web = { 0 };
    voice_to_behaviour_t voice = { 0 };
    controller_to_behaviour_t ctrl = { 0 };
    behaviour_to_balance_t cmd = { 0 };
    uint64_t ctrl_ts = 0;

    uint64_t start_ns = time_now_ns();
    periodic_timer_t timer;
    periodic_timer_init(&timer, PRINT_RATE_HZ);

    while (!s_quit) {
        periodic_timer_wait(&timer);
        uint64_t now = time_now_ns();
        double t = (double)(now - start_ns) / NS_PER_SEC;
        if (run_seconds > 0 && t > run_seconds) {
            break;
        }

        mailbox_read_latest(&mb_vision, &vision, &seq_vision, NULL);
        mailbox_read_latest(&mb_balance_status, &balance, &seq_balance, NULL);
        mailbox_read_latest(&mb_web, &web, &seq_web, NULL);
        mailbox_read_latest(&mb_controller, &ctrl, &seq_ctrl, &ctrl_ts);
        bool new_voice = mailbox_read_latest(&mb_voice, &voice, &seq_voice, NULL);
        bool new_cmd = mailbox_read_latest(&mb_cmd, &cmd, &seq_cmd, NULL);

        printf("[%6.2fs] IN  vision f=%-4u tgt=%d %s x=%+.2f y=%+.2f d=%.2fm | balance tilt=%+5.1f%s"
               " | web %-6s | ctrl %s age=%3llums lx=%+.2f ly=%+.2f",
               t, (unsigned)vision.frame, (int)vision.target_id,
               vision.target_detected ? "seen" : "LOST", vision.offset_x, vision.offset_y,
               vision.distance_m, balance.tilt_deg, balance.fallen ? " FALLEN" : "",
               web_mode_name(web.mode), ctrl.connected ? "on " : "off",
               (unsigned long long)((now - ctrl_ts) / NS_PER_MS), ctrl.left_x, ctrl.left_y);
        if (new_voice) {
            printf(" | voice %s (%.2f)", voice_command_name(voice.command), voice.confidence);
        }
        printf("\n");
        printf("          OUT behaviour->balance fwd=%+.2f m/s turn=%+.1f deg/s pitch=%+.1f deg enable=%d %s\n",
               cmd.forward_speed_mps, cmd.turn_rate_dps, cmd.camera_pitch_deg, cmd.enable,
               new_cmd ? "" : "(STALE: Behaviour stopped publishing)");
    }

    fake_stop_all();
    behaviour_stop();
    behaviour_cleanup();

    mailbox_destroy(&mb_vision);
    mailbox_destroy(&mb_balance_status);
    mailbox_destroy(&mb_web);
    mailbox_destroy(&mb_voice);
    mailbox_destroy(&mb_controller);
    mailbox_destroy(&mb_cmd);

    printf("fake_demo: done\n");
    return 0;
}

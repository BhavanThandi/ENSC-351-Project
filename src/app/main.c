/*
 * main.c - robot entry point.
 *
 * Creates one mailbox per interface, hands them to the modules, starts every
 * module thread, then waits for Ctrl+C (SIGINT) or SIGTERM and shuts down.
 */
#include <signal.h>
#include <stddef.h>
#include <stdio.h>

#include "balance/balance.h"
#include "behaviour/behaviour.h"
#include "behaviour/controller.h"
#include "common/mailbox.h"
#include "common/time_util.h"
#include "interfaces/balance_to_behaviour.h"
#include "interfaces/behaviour_to_balance.h"
#include "interfaces/controller_to_behaviour.h"
#include "interfaces/reid_to_vision.h"
#include "interfaces/vision_to_behaviour.h"
#include "interfaces/vision_to_reid.h"
#include "interfaces/vision_to_web.h"
#include "interfaces/voice_to_behaviour.h"
#include "interfaces/web_to_behaviour.h"
#include "interfaces/web_to_vision.h"
#include "reid/reid.h"
#include "vision/vision.h"
#include "voice/voice.h"
#include "web/web.h"

/* One mailbox per interface. */
static mailbox_t mb_vision_to_behaviour;
static mailbox_t mb_behaviour_to_balance;
static mailbox_t mb_balance_to_behaviour;
static mailbox_t mb_vision_to_web;
static mailbox_t mb_web_to_vision;
static mailbox_t mb_vision_to_reid;
static mailbox_t mb_reid_to_vision;
static mailbox_t mb_web_to_behaviour;
static mailbox_t mb_voice_to_behaviour;
static mailbox_t mb_controller_to_behaviour;

static const struct {
    mailbox_t *mb;
    size_t size;
    const char *name;
} MAILBOXES[] = {
    { &mb_vision_to_behaviour, sizeof(vision_to_behaviour_t), "vision_to_behaviour" },
    { &mb_behaviour_to_balance, sizeof(behaviour_to_balance_t), "behaviour_to_balance" },
    { &mb_balance_to_behaviour, sizeof(balance_to_behaviour_t), "balance_to_behaviour" },
    { &mb_vision_to_web, sizeof(vision_to_web_t), "vision_to_web" },
    { &mb_web_to_vision, sizeof(web_to_vision_t), "web_to_vision" },
    { &mb_vision_to_reid, sizeof(vision_to_reid_t), "vision_to_reid" },
    { &mb_reid_to_vision, sizeof(reid_to_vision_t), "reid_to_vision" },
    { &mb_web_to_behaviour, sizeof(web_to_behaviour_t), "web_to_behaviour" },
    { &mb_voice_to_behaviour, sizeof(voice_to_behaviour_t), "voice_to_behaviour" },
    { &mb_controller_to_behaviour, sizeof(controller_to_behaviour_t), "controller_to_behaviour" },
};
#define NUM_MAILBOXES (sizeof(MAILBOXES) / sizeof(MAILBOXES[0]))

/*
 * Start order. Balance is first so it's running (motors off, enable = false)
 * before anything sends it commands; it is also stopped first on shutdown so
 * the motors go off as soon as possible.
 */
static const struct {
    const char *name;
    int (*start)(void);
    void (*stop)(void);
    void (*cleanup)(void);
} MODULES[] = {
    { "balance", balance_start, balance_stop, balance_cleanup },
    { "behaviour", behaviour_start, behaviour_stop, behaviour_cleanup },
    { "controller", controller_start, controller_stop, controller_cleanup },
    { "vision", vision_start, vision_stop, vision_cleanup },
    { "reid", reid_start, reid_stop, reid_cleanup },
    { "web", web_start, web_stop, web_cleanup },
    { "voice", voice_start, voice_stop, voice_cleanup },
};
#define NUM_MODULES (sizeof(MODULES) / sizeof(MODULES[0]))

static volatile sig_atomic_t s_quit = 0;

static void on_signal(int sig)
{
    (void)sig;
    s_quit = 1;
}

static int install_signal_handlers(void)
{
    struct sigaction sa = { 0 };
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGINT, &sa, NULL) != 0 || sigaction(SIGTERM, &sa, NULL) != 0) {
        perror("sigaction");
        return -1;
    }
    return 0;
}

static int init_modules(void)
{
    const balance_io_t balance_io = {
        .cmd_in = &mb_behaviour_to_balance,
        .status_out = &mb_balance_to_behaviour,
    };
    const behaviour_io_t behaviour_io = {
        .vision_in = &mb_vision_to_behaviour,
        .balance_in = &mb_balance_to_behaviour,
        .web_in = &mb_web_to_behaviour,
        .voice_in = &mb_voice_to_behaviour,
        .controller_in = &mb_controller_to_behaviour,
        .balance_out = &mb_behaviour_to_balance,
    };
    const controller_io_t controller_io = {
        .behaviour_out = &mb_controller_to_behaviour,
    };
    const vision_io_t vision_io = {
        .click_in = &mb_web_to_vision,
        .reid_in = &mb_reid_to_vision,
        .behaviour_out = &mb_vision_to_behaviour,
        .web_out = &mb_vision_to_web,
        .reid_out = &mb_vision_to_reid,
    };
    const reid_io_t reid_io = {
        .vision_in = &mb_vision_to_reid,
        .vision_out = &mb_reid_to_vision,
    };
    _Static_assert(WEB_VIDEO_W == VISION_STREAM_W && WEB_VIDEO_H == VISION_STREAM_H,
                   "Web's video size must match Vision's stream frames");
    const web_io_t web_io = {
        .vision_in = &mb_vision_to_web,
        .click_out = &mb_web_to_vision,
        .behaviour_out = &mb_web_to_behaviour,
        .get_frame = vision_copy_latest_frame, /* Web encodes Vision's frames for the page */
    };
    const voice_io_t voice_io = {
        .behaviour_out = &mb_voice_to_behaviour,
    };

    if (balance_init(&balance_io) != 0 || behaviour_init(&behaviour_io) != 0 ||
        controller_init(&controller_io) != 0 || vision_init(&vision_io) != 0 ||
        reid_init(&reid_io) != 0 || web_init(&web_io) != 0 || voice_init(&voice_io) != 0) {
        return -1;
    }
    return 0;
}

int main(void)
{
    int exit_code = 0;
    size_t mailboxes_ready = 0;
    size_t modules_started = 0;

    if (install_signal_handlers() != 0) {
        return 1;
    }

    for (; mailboxes_ready < NUM_MAILBOXES; mailboxes_ready++) {
        if (mailbox_init(MAILBOXES[mailboxes_ready].mb, MAILBOXES[mailboxes_ready].size) != 0) {
            fprintf(stderr, "mailbox_init(%s) failed\n", MAILBOXES[mailboxes_ready].name);
            exit_code = 1;
            goto shutdown;
        }
    }

    if (init_modules() != 0) {
        fprintf(stderr, "module init failed\n");
        exit_code = 1;
        goto shutdown;
    }

    for (; modules_started < NUM_MODULES; modules_started++) {
        if (MODULES[modules_started].start() != 0) {
            fprintf(stderr, "%s_start failed\n", MODULES[modules_started].name);
            exit_code = 1;
            goto shutdown;
        }
    }

    printf("robot running, Ctrl+C to stop\n");
    while (!s_quit) {
        time_sleep_ms(100);
        // TODO(Albert): pet the hardware watchdog here, or from Behaviour.
    }
    printf("\nshutting down\n");

shutdown:
    for (size_t i = 0; i < modules_started; i++) {
        MODULES[i].stop();
    }
    for (size_t i = 0; i < NUM_MODULES; i++) {
        MODULES[i].cleanup();
    }
    for (size_t i = 0; i < mailboxes_ready; i++) {
        mailbox_destroy(MAILBOXES[i].mb);
    }
    return exit_code;
}

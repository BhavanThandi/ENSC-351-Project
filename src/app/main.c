/*
 * main.c - robot entry point.
 *
 * Creates one mailbox per interface, hands them to the modules, starts every
 * module thread, then waits for Ctrl+C (SIGINT) or SIGTERM and shuts down.
 *
 * Watchdog: while waiting, main checks that the modules are still publishing.
 * Under systemd (deploy/robot.service) it sends WATCHDOG=1 only while Balance and
 * Behaviour are, so if either hangs (or the whole program freezes) systemd kills
 * `robot` and starts it again; if Balance is the one that hung, main first turns
 * the motors off itself. A silent Vision or Web is only logged: Behaviour already
 * treats their silence as "target lost" / "no webpage", so the robot keeps
 * balancing and the controller keeps working. Outside systemd it only logs.
 */
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "balance/balance.h"
#include "behaviour/behaviour.h"
#include "behaviour/controller.h"
#include "common/mailbox.h"
#include "common/sd_notify.h"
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
 * Start order. Balance is first so it's running before anything sends it
 * commands (it keeps the motors off until the first command, then balances or
 * drives as Behaviour says); it is also stopped first on shutdown so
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

/*
 * Mailboxes the watchdog watches: each must get a new message at least every
 * `max_silence_s` once the robot has been up for WATCHDOG_GRACE_S.
 */
#define WATCHDOG_GRACE_S 10.0   /* startup: gyro calibration, camera, web server */
#define WATCHDOG_PET_MS 500     /* WATCHDOG=1 this often (deploy/robot.service has WatchdogSec=3) */
static struct {
    mailbox_t *mb;
    const char *who;
    double max_silence_s;
    bool restart;        /* true: going quiet restarts the robot; false: just log it */
    uint32_t seq;
    uint64_t last_new_ns;
    bool reported;
} s_watched[] = {
    { &mb_balance_to_behaviour, "balance", 0.5, true, 0, 0, false },   /* 200 Hz */
    { &mb_behaviour_to_balance, "behaviour", 0.5, true, 0, 0, false }, /* 50 Hz */
    { &mb_vision_to_behaviour, "vision", 3.0, false, 0, 0, false },    /* ~9 Hz, 15 Hz without a camera */
    { &mb_web_to_behaviour, "web", 2.0, false, 0, 0, false },          /* 30 Hz */
};
#define NUM_WATCHED (sizeof(s_watched) / sizeof(s_watched[0]))

/* Look at every watched module, log the ones that went quiet or came back, and
 * return the first quiet one that needs a restart (NULL if none). */
static const char *watchdog_check(uint64_t now_ns, bool in_grace)
{
    static unsigned char buf[1024]; /* every watched message is smaller */
    const char *fatal = NULL;
    for (size_t i = 0; i < NUM_WATCHED; i++) {
        if (s_watched[i].mb->msg_size > sizeof(buf)) {
            continue; /* never: all watched messages are small */
        }
        if (mailbox_read_latest(s_watched[i].mb, buf, &s_watched[i].seq, NULL) ||
            s_watched[i].last_new_ns == 0) {
            s_watched[i].last_new_ns = now_ns;
        }
        double silent_s = (double)(now_ns - s_watched[i].last_new_ns) / (double)NS_PER_SEC;
        bool quiet = !in_grace && silent_s > s_watched[i].max_silence_s;
        if (quiet && !s_watched[i].reported) {
            fprintf(stderr, "[robot] WATCHDOG: %s has stopped publishing%s\n", s_watched[i].who,
                    !s_watched[i].restart   ? "; carrying on without it"
                    : sd_notify_available() ? "; motors off, systemd will restart the robot"
                                            : "; motors off");
            s_watched[i].reported = true;
        } else if (!quiet && s_watched[i].reported) {
            fprintf(stderr, "[robot] WATCHDOG: %s is publishing again\n", s_watched[i].who);
            s_watched[i].reported = false;
        }
        if (quiet && s_watched[i].restart && fatal == NULL) {
            fatal = s_watched[i].who;
        }
    }
    return fatal;
}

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

    printf("robot running, Ctrl+C to stop%s\n",
           sd_notify_available() ? " (systemd watchdog on)" : "");
    sd_notify_send("READY=1");

    uint64_t started_ns = time_now_ns(), last_pet_ns = 0;
    while (!s_quit) {
        time_sleep_ms(100);
        uint64_t now = time_now_ns();
        bool in_grace = (double)(now - started_ns) / (double)NS_PER_SEC < WATCHDOG_GRACE_S;
        const char *fatal = watchdog_check(now, in_grace);
        if (fatal != NULL) {
            if (strcmp(fatal, "balance") == 0) {
                balance_emergency_stop(); /* the balance thread can't do it any more */
            }
            continue; /* no WATCHDOG=1: systemd restarts the robot */
        }
        if (now - last_pet_ns >= (uint64_t)WATCHDOG_PET_MS * NS_PER_MS) {
            sd_notify_send("WATCHDOG=1");
            last_pet_ns = now;
        }
    }
    sd_notify_send("STOPPING=1");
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

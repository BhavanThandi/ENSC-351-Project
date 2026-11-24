/*
 * controller_demo.c - run only the controller module and print what it publishes
 *
 *   controller_demo [-r] [-t seconds] [/dev/input/eventN]
 *
 * Prints connected, both sticks and the pressed buttons 10 times a second, so you
 * can check the axes, the y direction (pushed forward = +1) and which physical
 * button sets which bit. The module prints the device name when it connects.
 *   -r  also print the evdev code of every button press (CONTROLLER_DEBUG=1)
 *   -t  stop after this many seconds (default: until Ctrl+C)
 *   a device path sets CONTROLLER_DEVICE instead of searching /dev/input
 */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "behaviour/controller.h"
#include "common/mailbox.h"
#include "common/time_util.h"
#include "interfaces/controller_to_behaviour.h"

static volatile sig_atomic_t s_quit = 0;

static void on_signal(int sig)
{
    (void)sig;
    s_quit = 1;
}

static void usage(const char *prog)
{
    fprintf(stderr, "Usage: %s [-r] [-t seconds] [/dev/input/eventN]\n", prog);
}

static void print_buttons(uint32_t buttons)
{
    static const struct {
        uint32_t bit;
        const char *name;
    } NAMES[] = {
        { CTRL_BTN_SOUTH, "SOUTH" }, { CTRL_BTN_EAST, "EAST" },   { CTRL_BTN_WEST, "WEST" },
        { CTRL_BTN_NORTH, "NORTH" }, { CTRL_BTN_L1, "L1" },       { CTRL_BTN_R1, "R1" },
        { CTRL_BTN_L2, "L2" },       { CTRL_BTN_R2, "R2" },       { CTRL_BTN_SELECT, "SELECT" },
        { CTRL_BTN_START, "START" },
    };
    for (size_t i = 0; i < sizeof(NAMES) / sizeof(NAMES[0]); i++) {
        if (buttons & NAMES[i].bit) {
            printf(" %s", NAMES[i].name);
        }
    }
}

int main(int argc, char **argv)
{
    double run_s = 0.0; /* 0 = until Ctrl+C */

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-r") == 0) {
            setenv("CONTROLLER_DEBUG", "1", 1);
        } else if (strcmp(argv[i], "-t") == 0 && i + 1 < argc) {
            run_s = atof(argv[++i]);
        } else if (argv[i][0] != '-') {
            setenv("CONTROLLER_DEVICE", argv[i], 1);
        } else {
            usage(argv[0]);
            return 1;
        }
    }

    struct sigaction sa = { 0 };
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGINT, &sa, NULL) != 0 || sigaction(SIGTERM, &sa, NULL) != 0) {
        perror("sigaction");
        return 1;
    }

    mailbox_t mb;
    if (mailbox_init(&mb, sizeof(controller_to_behaviour_t)) != 0) {
        fprintf(stderr, "mailbox_init failed\n");
        return 1;
    }
    const controller_io_t io = { .behaviour_out = &mb };
    if (controller_init(&io) != 0 || controller_start() != 0) {
        controller_cleanup();
        mailbox_destroy(&mb);
        return 1;
    }
    printf("controller_demo: printing 10 times a second, Ctrl+C to stop\n");
    fflush(stdout);

    uint64_t start_ns = time_now_ns();
    uint32_t seq = 0;
    periodic_timer_t timer;
    periodic_timer_init(&timer, 10);
    while (!s_quit) {
        periodic_timer_wait(&timer);
        uint64_t now = time_now_ns();
        if (run_s > 0.0 && (double)(now - start_ns) / (double)NS_PER_SEC >= run_s) {
            break;
        }

        controller_to_behaviour_t msg = { 0 };
        uint64_t ts = 0;
        mailbox_read_latest(&mb, &msg, &seq, &ts);
        double age_ms = ts != 0 ? (double)(now - ts) / (double)NS_PER_MS : -1.0;
        printf("connected=%d  L(%+5.2f, %+5.2f)  R(%+5.2f, %+5.2f)  age=%3.0fms  buttons=0x%03x",
               msg.connected ? 1 : 0, (double)msg.left_x, (double)msg.left_y,
               (double)msg.right_x, (double)msg.right_y, age_ms, (unsigned int)msg.buttons);
        print_buttons(msg.buttons);
        printf("\n");
        fflush(stdout);
    }

    controller_stop();
    controller_cleanup();
    mailbox_destroy(&mb);
    return 0;
}

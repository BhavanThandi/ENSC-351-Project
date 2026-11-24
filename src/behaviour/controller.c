/*
 * controller.c - Bluetooth/USB game controller (owner: Albert)
 *
 * Reads the gamepad's /dev/input/event* device (evdev) and publishes its sticks
 * and buttons at a fixed 50 Hz, also when nothing changes: a held stick sends no
 * events, and Behaviour treats input older than 250 ms as stale. With no
 * controller it publishes connected = false (zeroed) at the same rate and looks
 * for one once a second.
 *
 * Environment:
 *   CONTROLLER_DEVICE=/dev/input/eventN   use this device instead of searching
 *   CONTROLLER_SWAP_NORTH_WEST=1 / 0      force the top/left button swap on / off
 *                                         (unset: on for Xbox pads only, see README)
 *   CONTROLLER_DEBUG=1                    print every button's evdev code
 * See src/behaviour/README.md.
 */
#include "behaviour/controller.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "behaviour/controller_evdev.h"
#include "behaviour/controller_map.h"
#include "common/module_thread.h"
#include "common/time_util.h"
#include "interfaces/controller_to_behaviour.h"

#define CONTROLLER_RATE_HZ 50
#define RESCAN_INTERVAL_NS NS_PER_SEC

static controller_io_t s_io;
static module_thread_t s_thread;

/* Only the controller thread touches these while it runs. */
static controller_reader_t s_reader = { .fd = -1 };
static controller_map_t s_map;
static const char *s_device_path; /* CONTROLLER_DEVICE, or NULL to search */
static int s_swap_override; /* CONTROLLER_SWAP_AUTO/_OFF/_ON */
static bool s_log_keys;
static bool s_quiet; /* "no controller" already logged; stay quiet until the next connect */

static bool env_flag(const char *name)
{
    const char *v = getenv(name);
    return v != NULL && v[0] != '\0' && strcmp(v, "0") != 0;
}

static void try_connect(void)
{
    char path[256];
    char name[128] = "unknown";
    int fd;

    if (s_device_path != NULL) {
        fd = controller_evdev_open(s_device_path, &s_map, s_swap_override, false, name,
                                   sizeof(name));
        if (fd < 0 && !s_quiet) {
            printf("[controller] can't open %s (%s); retrying every second\n", s_device_path,
                   errno == ENOTTY ? "not an input device" : strerror(errno));
        }
        snprintf(path, sizeof(path), "%s", s_device_path);
    } else {
        int denied = 0;
        fd = controller_evdev_find(&s_map, s_swap_override, path, sizeof(path), name,
                                   sizeof(name), &denied);
        if (fd < 0 && !s_quiet) {
            printf("[controller] no gamepad found in /dev/input; looking again every second\n");
            if (denied > 0) {
                printf("[controller] %d input device(s) need permission: run as root or join "
                       "the 'input' group\n",
                       denied);
            }
        }
    }

    if (fd < 0) {
        s_quiet = true;
        fflush(stdout);
        return;
    }
    controller_reader_init(&s_reader, fd, s_log_keys);
    s_quiet = false;
    printf("[controller] connected: %s (%s)\n", name, path);
    if (s_swap_override != CONTROLLER_SWAP_AUTO) {
        printf("[controller] CONTROLLER_SWAP_NORTH_WEST=%d: X/Y (north/west) swap %s\n",
               s_swap_override, s_map.swap_north_west ? "on" : "off");
    } else if (s_map.swap_north_west) {
        printf("[controller] Xbox pad: swapping X/Y to positional "
               "(CONTROLLER_SWAP_NORTH_WEST=0 to undo)\n");
    }
    fflush(stdout);
}

static void disconnect(void)
{
    close(s_reader.fd);
    s_reader.fd = -1;
    controller_map_init(&s_map, false); /* zero sticks and buttons */
    s_quiet = true; /* the disconnect is the one message until it comes back */
    printf("[controller] disconnected; looking again every second\n");
    fflush(stdout);
}

/* Read input until deadline_ns (to the nearest ms); disconnect if the device goes away. */
static void read_until(uint64_t deadline_ns)
{
    while (s_reader.fd >= 0) {
        uint64_t now = time_now_ns();
        if (now >= deadline_ns) {
            return;
        }
        int timeout_ms = (int)((deadline_ns - now) / NS_PER_MS);
        if (timeout_ms == 0) {
            return; /* periodic_timer_wait sleeps the rest */
        }

        struct pollfd pfd = { .fd = s_reader.fd, .events = POLLIN };
        int rc = poll(&pfd, 1, timeout_ms);
        if (rc < 0 && errno == EINTR) {
            continue;
        }
        if (rc == 0) {
            return;
        }
        bool gone = rc < 0 || controller_evdev_read(&s_reader, &s_map) != 0 ||
                    (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0;
        if (gone) {
            disconnect();
        }
    }
}

static void publish(void)
{
    controller_to_behaviour_t msg = { 0 };
    msg.timestamp_ns = time_now_ns();
    msg.connected = s_reader.fd >= 0;
    if (msg.connected) {
        controller_map_state(&s_map, &msg);
    }
    mailbox_publish(s_io.behaviour_out, &msg);
}

static void *controller_loop(void *arg)
{
    (void)arg;

    periodic_timer_t timer;
    periodic_timer_init(&timer, CONTROLLER_RATE_HZ);
    uint64_t next_scan_ns = 0;

    while (module_thread_should_run(&s_thread)) {
        uint64_t now = time_now_ns();
        if (s_reader.fd < 0 && now >= next_scan_ns) {
            next_scan_ns = now + RESCAN_INTERVAL_NS;
            try_connect();
        }

        /* heartbeat: the latest state every tick, so a held stick stays fresh */
        publish();

        read_until(timer.next_ns + timer.period_ns);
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

    const char *dev = getenv("CONTROLLER_DEVICE");
    s_device_path = (dev != NULL && dev[0] != '\0') ? dev : NULL;
    s_swap_override = controller_map_parse_swap(getenv("CONTROLLER_SWAP_NORTH_WEST"));
    s_log_keys = env_flag("CONTROLLER_DEBUG");
    s_quiet = false;
    controller_map_init(&s_map, false);
    controller_reader_init(&s_reader, -1, s_log_keys);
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
    if (s_reader.fd >= 0) {
        close(s_reader.fd);
        s_reader.fd = -1;
    }
    s_io = (controller_io_t){ 0 };
}

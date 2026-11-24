/*
 * controller_evdev.h - find, open and read a gamepad's /dev/input/event* device
 * (part of the controller, owner: Albert)
 *
 * The mapping itself is in controller_map.c; this file only does the I/O.
 */
#ifndef BEHAVIOUR_CONTROLLER_EVDEV_H
#define BEHAVIOUR_CONTROLLER_EVDEV_H

#include <linux/input.h>
#include <stdbool.h>
#include <stddef.h>

#include "behaviour/controller_map.h"

#define CONTROLLER_READ_BATCH 64 /* events per read() */

/* An open device plus any partly read event (only pipes split events; evdev never does). */
typedef struct {
    int fd;
    unsigned char buf[CONTROLLER_READ_BATCH * sizeof(struct input_event)];
    size_t buf_len;
    bool log_keys; /* print every EV_KEY code (CONTROLLER_DEBUG), to see what each button sends */
} controller_reader_t;

/* Set up a reader for an already open, non-blocking fd. */
void controller_reader_init(controller_reader_t *r, int fd, bool log_keys);

/*
 * Open an input device (O_RDONLY | O_NONBLOCK | O_CLOEXEC), re-initialise m and
 * load the device's axis ranges and current state into it.
 * swap_override: CONTROLLER_SWAP_AUTO/_OFF/_ON; with AUTO, m->swap_north_west is
 * set for Microsoft (Xbox) pads, from EVIOCGID (see controller_map_swap_for).
 * require_gamepad: fail if it doesn't look like a gamepad (see controller_map_is_gamepad).
 * name: receives the device name (EVIOCGNAME).
 * Returns the fd, or -1 with errno set (ENOTTY: not an input device / not a gamepad).
 */
int controller_evdev_open(const char *path, controller_map_t *m, int swap_override,
                          bool require_gamepad, char *name, size_t name_len);

/*
 * Open the first gamepad in /dev/input (lowest event number).
 * path: receives its path. denied: set to how many event devices couldn't be
 * opened for lack of permission (may be NULL).
 * Returns the fd, or -1 if none was found.
 */
int controller_evdev_find(controller_map_t *m, int swap_override, char *path, size_t path_len,
                          char *name, size_t name_len, int *denied);

/* Re-read every button and axis (EVIOCGKEY, EVIOCGABS) into m. Returns 0, or -1 on failure. */
int controller_evdev_resync(int fd, controller_map_t *m);

/*
 * Read and apply every event waiting on r->fd, resyncing after SYN_DROPPED.
 * Returns 0 if the device is still there (including "nothing to read"), or -1 if
 * it has gone (ENODEV, end of file or another read error) or the resync after
 * SYN_DROPPED failed.
 */
int controller_evdev_read(controller_reader_t *r, controller_map_t *m);

#endif /* BEHAVIOUR_CONTROLLER_EVDEV_H */

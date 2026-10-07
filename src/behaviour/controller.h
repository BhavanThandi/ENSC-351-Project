/*
 * controller.h - Bluetooth game controller input (owner: Albert, part of Behaviour)
 *
 * Reads the paired Bluetooth controller and publishes its sticks and buttons.
 */
#ifndef BEHAVIOUR_CONTROLLER_H
#define BEHAVIOUR_CONTROLLER_H

#include "common/mailbox.h"

typedef struct {
    mailbox_t *behaviour_out; /* publishes controller_to_behaviour_t */
} controller_io_t;

/* Store the mailbox. Returns 0 on success, -1 on failure. */
int controller_init(const controller_io_t *io);

/* Spawn the controller thread. Returns 0 on success, -1 on failure. */
int controller_start(void);

/* Stop the thread. */
void controller_stop(void);

/* Close the input device. Safe to call even if init failed. */
void controller_cleanup(void);

#endif /* BEHAVIOUR_CONTROLLER_H */

/*
 * behaviour.h - Behaviour and Safety module (owner: Albert)
 *
 * Decides what the robot does: follow / search / manual / stop. Combines the
 * target position from Vision, the controller, the webpage and voice commands,
 * applies the stop rules, and sends speed / turn / camera-pitch commands to
 * Balance.
 */
#ifndef BEHAVIOUR_BEHAVIOUR_H
#define BEHAVIOUR_BEHAVIOUR_H

#include "common/mailbox.h"

typedef struct {
    mailbox_t *vision_in;     /* reads vision_to_behaviour_t */
    mailbox_t *balance_in;    /* reads balance_to_behaviour_t */
    mailbox_t *web_in;        /* reads web_to_behaviour_t */
    mailbox_t *voice_in;      /* reads voice_to_behaviour_t */
    mailbox_t *controller_in; /* reads controller_to_behaviour_t */
    mailbox_t *balance_out;   /* publishes behaviour_to_balance_t */
} behaviour_io_t;

/* Store the mailboxes. Returns 0 on success, -1 on failure. */
int behaviour_init(const behaviour_io_t *io);

/* Spawn the behaviour thread. Returns 0 on success, -1 on failure. */
int behaviour_start(void);

/* Stop the thread. */
void behaviour_stop(void);

/* Safe to call even if init failed. */
void behaviour_cleanup(void);

#endif /* BEHAVIOUR_BEHAVIOUR_H */

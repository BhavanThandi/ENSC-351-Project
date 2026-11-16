/*
 * vision.h - Vision module (owner: Ishaan)
 *
 * Camera pipeline (IMX219 on CSI0), person detection on the AI accelerator,
 * distance estimate, target tracking and person IDs.
 */
#ifndef VISION_VISION_H
#define VISION_VISION_H

#include "common/mailbox.h"

typedef struct {
    mailbox_t *click_in;      /* reads web_to_vision_t */
    mailbox_t *reid_in;       /* reads reid_to_vision_t */
    mailbox_t *behaviour_out; /* publishes vision_to_behaviour_t */
    mailbox_t *web_out;       /* publishes vision_to_web_t */
    mailbox_t *reid_out;      /* publishes vision_to_reid_t */
} vision_io_t;

/* Store the mailboxes and open the camera. Returns 0 on success, -1 on failure. */
int vision_init(const vision_io_t *io);

/* Spawn the vision thread. Returns 0 on success, -1 on failure. */
int vision_start(void);

/* Stop the thread. */
void vision_stop(void);

/* Release the camera and accelerator. Safe to call even if init failed. */
void vision_cleanup(void);

#endif /* VISION_VISION_H */

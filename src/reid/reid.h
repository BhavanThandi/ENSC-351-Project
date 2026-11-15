/*
 * reid.h - Person re-identification module (owner: Noah)
 *
 * Keeps an appearance signature of the target (colour histograms first, then
 * an embedding model on the accelerator) and compares new detections against
 * it, to recover the target after it's lost and to catch wrong matches.
 */
#ifndef REID_REID_H
#define REID_REID_H

#include "common/mailbox.h"

typedef struct {
    mailbox_t *vision_in;  /* reads vision_to_reid_t */
    mailbox_t *vision_out; /* publishes reid_to_vision_t */
} reid_io_t;

/* Store the mailboxes. Returns 0 on success, -1 on failure. */
int reid_init(const reid_io_t *io);

/* Spawn the re-ID thread. Returns 0 on success, -1 on failure. */
int reid_start(void);

/* Stop the thread. */
void reid_stop(void);

/* Reset the module after reid_stop. Safe to call even if init failed. */
void reid_cleanup(void);

#endif /* REID_REID_H */

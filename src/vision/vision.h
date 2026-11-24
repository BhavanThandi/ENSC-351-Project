/*
 * vision.h - Vision module (owner: Ishaan)
 *
 * Camera pipeline (IMX219 on CSI0), person detection on the AI accelerator,
 * distance estimate, target tracking and person IDs.
 */
#ifndef VISION_VISION_H
#define VISION_VISION_H

#include <stdint.h>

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

/* Size of the picture vision_copy_latest_frame() gives (for the video stream). */
#define VISION_STREAM_W 640
#define VISION_STREAM_H 360
#define VISION_STREAM_BYTES (VISION_STREAM_W * VISION_STREAM_H * 3)

/*
 * Copy the newest camera frame into out, shrunk to VISION_STREAM_W x
 * VISION_STREAM_H as RGB888 (3 bytes per pixel, R first, row by row, no padding;
 * out must hold VISION_STREAM_BYTES). Colours are not white-balanced.
 *
 * Returns the frame number, numbered like vision_to_web_t.frame so the picture
 * matches the boxes of that frame; returns 0 (out untouched) if there is no
 * frame yet or no camera, e.g. on a PC or after the camera failed, until it
 * works again ("no signal"). Safe to call from any thread.
 */
uint32_t vision_copy_latest_frame(uint8_t *out);

#endif /* VISION_VISION_H */

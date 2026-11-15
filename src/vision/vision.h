/*
 * vision.h - Vision module (owner: Ishaan)
 *
 * Camera pipeline (IMX219 on CSI0), person detection on the AI accelerator,
 * distance estimate, target tracking and person IDs.
 */
#ifndef VISION_VISION_H
#define VISION_VISION_H

#include "common/mailbox.h"
#include "interfaces/interfaces_common.h"

typedef struct {
    mailbox_t *click_in;      /* reads web_to_vision_t */
    mailbox_t *reid_in;       /* reads reid_to_vision_t */
    mailbox_t *behaviour_out; /* publishes vision_to_behaviour_t */
    mailbox_t *web_out;       /* publishes vision_to_web_t */
    mailbox_t *reid_out;      /* publishes vision_to_reid_t */
} vision_io_t;

typedef struct {
    person_box_t box; /* Camera track ID and normalized coordinates. */
    float distance_m; /* Distance estimate from the detector. */
} vision_detection_t;

/* Store the mailboxes. Returns 0 on success, -1 on failure. */
int vision_init(const vision_io_t *io);

/* Process one RGB888 frame and its detections on the Vision producer thread.
 * Call serially after vision_init. Frame numbers advance once per publication.
 * A stand-alone caller drives this function in place of starting the worker.
 */
int vision_process_frame(uint32_t frame, const uint8_t *rgb, uint16_t width, uint16_t height,
                         size_t stride, const vision_detection_t *detections, uint32_t count);

/* Spawn the vision thread. Returns 0 on success, -1 on failure. */
int vision_start(void);

/* Stop the thread. */
void vision_stop(void);

/* Reset the module after vision_stop. Safe to call even if init failed. */
void vision_cleanup(void);

#endif /* VISION_VISION_H */

/*
 * web.h - Web and Streaming module (owner: Joban)
 *
 * Serves the webpage in src/web/static, forwards the camera's MJPEG stream (from a
 * GStreamer pipeline) and the detection boxes to the browser over a WebSocket, and
 * receives clicks and mode changes back. Clicks are matched to people here (click_match.c).
 */
#ifndef WEB_WEB_H
#define WEB_WEB_H

#include "common/mailbox.h"

typedef struct {
    mailbox_t *vision_in;     /* reads vision_to_web_t */
    mailbox_t *click_out;     /* publishes web_to_vision_t */
    mailbox_t *behaviour_out; /* publishes web_to_behaviour_t */
} web_io_t;

/* Store the mailboxes and open the server socket. Returns 0 on success, -1 on failure. */
int web_init(const web_io_t *io);

/* Spawn the web thread. Returns 0 on success, -1 on failure. */
int web_start(void);

/* Stop the thread. */
void web_stop(void);

/* Close sockets and the encoder. Safe to call even if init failed. */
void web_cleanup(void);

#endif /* WEB_WEB_H */

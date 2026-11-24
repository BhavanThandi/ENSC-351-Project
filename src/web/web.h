/*
 * web.h - Web and Streaming module (owner: Joban)
 *
 * Serves the webpage in src/web/static, sends the camera picture and the detection boxes to
 * the browser over a WebSocket, and receives clicks and mode changes back. Clicks are matched
 * to people here (click_match.c).
 *
 * Where the picture comes from:
 *  - get_frame set (what `robot` does): Web asks Vision for its newest frame ~15 times a second
 *    and JPEG-encodes it itself on its own thread (vision_video.c). Each picture is tagged with
 *    Vision's real frame number, so the boxes and clicks line up with it. Nothing is encoded
 *    while no browser is connected.
 *  - get_frame NULL, or the environment variable WEB_VIDEO_SOURCE=tcp: Web reads an MJPEG stream
 *    from a GStreamer pipeline instead (video_stream.c, see the README). Only useful when nothing
 *    else has the camera open, e.g. with the GStreamer test pattern.
 */
#ifndef WEB_WEB_H
#define WEB_WEB_H

#include <stdint.h>

#include "common/mailbox.h"

/* Size of the picture get_frame gives. main.c checks it matches VISION_STREAM_W/H. */
#define WEB_VIDEO_W 640
#define WEB_VIDEO_H 360
#define WEB_VIDEO_RGB_BYTES (WEB_VIDEO_W * WEB_VIDEO_H * 3)

/*
 * Copy the newest camera frame into rgb (WEB_VIDEO_W x WEB_VIDEO_H, RGB888, R first, row by row,
 * no padding; WEB_VIDEO_RGB_BYTES bytes) and return its frame number, numbered like
 * vision_to_web_t.frame. Return 0, leaving rgb alone, if there is no frame yet. Called from
 * Web's video thread, so it must be thread-safe. vision_copy_latest_frame() is one.
 */
typedef uint32_t (*web_get_frame_fn)(uint8_t *rgb);

typedef struct {
    mailbox_t *vision_in;     /* reads vision_to_web_t */
    mailbox_t *click_out;     /* publishes web_to_vision_t */
    mailbox_t *behaviour_out; /* publishes web_to_behaviour_t */
    web_get_frame_fn get_frame; /* optional: the camera picture (see above); NULL = GStreamer */
} web_io_t;

/* Store the mailboxes and open the server socket. Returns 0 on success, -1 on failure. */
int web_init(const web_io_t *io);

/* Spawn the web thread and the video source's thread. Returns 0 on success, -1 on failure. */
int web_start(void);

/* Stop the threads. */
void web_stop(void);

/* Close sockets and free the video buffer. Safe to call even if init failed. */
void web_cleanup(void);

#endif /* WEB_WEB_H */

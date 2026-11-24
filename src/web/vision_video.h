/*
 * vision_video.h - the webpage's video, made from Vision's frames.
 *
 * Vision owns the camera, so Web can't open it. Instead a thread here asks Vision for its newest
 * frame (web_io_t.get_frame) VISION_VIDEO_RATE_HZ times a second and, while a browser is
 * connected, JPEG-encodes it when its frame number has changed, keeping the newest JPEG together
 * with that frame number. With nobody watching it only notes the frame numbers (for "live") and
 * encodes nothing; the first browser to connect gets a picture on the next poll. The encoding
 * happens here, not on the libwebsockets thread, so a slow encode never delays the browsers or
 * the settings Web publishes. The thread is a normal (not real-time) thread, so Balance's
 * SCHED_FIFO loop always runs first.
 *
 * Cost: one 640x360 frame at quality 70 takes about 3.7 ms to encode in the course VM (camera-like
 * picture, encoder built with -O2 even in Debug builds); expect roughly 11-19 ms on the board's
 * Cortex-A53, i.e. at Vision's ~9 frames a second about 10-17% of one of its four cores, and only
 * while someone is watching. The thread logs the measured average after its first 30 frames.
 */
#ifndef WEB_VISION_VIDEO_H
#define WEB_VISION_VIDEO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "web/web.h"

#define VISION_VIDEO_RATE_HZ 15 /* Vision makes about 9 frames a second on the board */

/* Start the thread. Returns 0 on success, -1 on failure (get_frame NULL, out of memory). */
int vision_video_start(web_get_frame_fn get_frame);
/* Stop it and free everything. Safe to call if it never started. */
void vision_video_stop(void);

/* Copy the newest JPEG into dst if it is newer than *seq. Returns its size (and updates *seq and
 * *frame, the Vision frame number of that picture), or 0 if there is nothing new or it doesn't
 * fit in cap. */
size_t vision_video_get_latest(uint8_t *dst, size_t cap, uint32_t *seq, uint32_t *frame);

/* Encode only while watched is true (web.c sets it while a browser is connected). Starts false and
 * is kept across start/stop. */
void vision_video_set_watched(bool watched);

/* True while get_frame gave a new frame number within the last 1.5 s, watched or not (like
 * video_stream_is_live(): the camera is delivering). */
bool vision_video_is_live(void);

/* Frames encoded since start, and the average encode time in microseconds; for tests and logs. */
unsigned vision_video_encode_count(void);
unsigned vision_video_avg_encode_us(void);

#endif /* WEB_VISION_VIDEO_H */

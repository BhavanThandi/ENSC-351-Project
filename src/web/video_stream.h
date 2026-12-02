/*
 * video_stream.h - reads the camera's MJPEG stream from GStreamer.
 *
 * Connects as a TCP client to the `multipartmux ! tcpserversink` pipeline
 * described in docs/building.md (default 127.0.0.1:5000), keeps the newest JPEG, and
 * reconnects by itself when the connection drops or the pipeline isn't up yet.
 *
 * Host and port can be changed with the WEB_STREAM_HOST / WEB_STREAM_PORT
 * environment variables.
 *
 * This is the fallback video source (see web.h). On the robot Vision has the
 * camera open, so `robot` uses vision_video.c instead; this reader is used when
 * web_io_t.get_frame is NULL or WEB_VIDEO_SOURCE=tcp, e.g. to show the GStreamer
 * test pattern. The stream carries no Vision frame numbers, so Web can only tag
 * these pictures approximately.
 */
#ifndef WEB_VIDEO_STREAM_H
#define WEB_VIDEO_STREAM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VIDEO_STREAM_DEFAULT_HOST "127.0.0.1"
#define VIDEO_STREAM_DEFAULT_PORT 5000

/* Start the reader thread. Returns 0 on success, -1 on failure. */
int video_stream_start(const char *host, int port);
/* Stop it and free everything. Safe to call if it never started. */
void video_stream_stop(void);

/* Copy the newest frame into dst if it is newer than *seq. Returns its size
 * (and updates *seq), or 0 if there is nothing new or it doesn't fit in cap. */
size_t video_stream_get_latest(uint8_t *dst, size_t cap, uint32_t *seq);

/* True while a frame arrived within the last 1.5 s. */
bool video_stream_is_live(void);

/* Times a connection was (re)established; for tests and logging. */
unsigned video_stream_connect_count(void);

#endif /* WEB_VIDEO_STREAM_H */

/*
 * mjpeg_parser.h - pulls JPEG frames out of a GStreamer multipart stream.
 *
 * The stream is what `multipartmux ! tcpserversink` produces (see README):
 *
 *   --ThisRandomString\r\nContent-Type: image/jpeg\r\nContent-Length: N\r\n\r\n<N bytes of JPEG>\r\n
 *
 * Feed it whatever bytes arrive from the socket, in any chunk size; it calls
 * the callback once for every complete frame.
 */
#ifndef WEB_MJPEG_PARSER_H
#define WEB_MJPEG_PARSER_H

#include <stddef.h>
#include <stdint.h>

/* Largest JPEG we accept; a bigger "frame" is treated as corrupt and dropped. Web sizes its
 * video buffer from this, so everything the parser delivers is something Web can send. */
#define MJPEG_MAX_FRAME_BYTES (512 * 1024)

typedef void (*mjpeg_frame_fn)(const uint8_t *jpeg, size_t len, void *ctx);

typedef struct {
    uint8_t *buf;
    size_t len;
    size_t cap;
    unsigned resyncs; /* times data was skipped to find the next frame (also normal when joining mid-stream) */
    unsigned too_big; /* frames refused because they were over MJPEG_MAX_FRAME_BYTES */
} mjpeg_parser_t;

void mjpeg_parser_init(mjpeg_parser_t *p);
void mjpeg_parser_free(mjpeg_parser_t *p);
/* Discard buffered bytes (call after a reconnect). */
void mjpeg_parser_reset(mjpeg_parser_t *p);
/* Returns the number of frames delivered, or -1 if out of memory. */
int mjpeg_parser_feed(mjpeg_parser_t *p, const uint8_t *data, size_t len, mjpeg_frame_fn on_frame,
                      void *ctx);

#endif /* WEB_MJPEG_PARSER_H */

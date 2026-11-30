/*
 * frame_source.h - where Vision gets its camera frames from.
 *
 * Two sources, both giving raw 8-bit RGGB Bayer frames of FRAME_W x FRAME_H:
 *   - the real camera (V4L2, /dev/video-imx219-cam0), on the board
 *   - a raw recording (the files made with v4l2-ctl --stream-to), for testing
 *     on the host without a camera
 */
#ifndef VISION_FRAME_SOURCE_H
#define VISION_FRAME_SOURCE_H

#include <stdint.h>

#define FRAME_W 1920
#define FRAME_H 1080
#define FRAME_BYTES ((size_t)FRAME_W * FRAME_H)
#define FRAME_RATE_HZ 15 /* what the camera delivers at 1080p */

/* Camera focal length in pixels at 1080p. Measured with `marker_check <recording>
 * <distance_m>` (1553: tape-measured at 2.0 m using the tag's side length, 137
 * detections, 2026-11-29; was 1520). Re-check with a tape measure: stand at 2.0 m and
 * vision_demo should print about 2.0 m. */
#define FOCAL_PX 1553.0f

typedef struct frame_source frame_source_t;

/* Open the camera at `device` and start streaming. NULL on failure. */
frame_source_t *frame_source_open_camera(const char *device);

/* Play a raw recording in a loop at FRAME_RATE_HZ. NULL on failure. */
frame_source_t *frame_source_open_file(const char *path);

/* Change a recording's playback speed in frames per second (0 = as fast as
 * possible, e.g. for tests). No effect on the camera. */
void frame_source_set_rate(frame_source_t *fs, int rate_hz);

/*
 * Wait for the next frame (at most about 200 ms).
 *   returns 0  and sets *raw to the frame (FRAME_BYTES long). The pointer is
 *              only valid until the next call.
 *   returns 1  nothing arrived yet (call again)
 *   returns -1 failure
 */
int frame_source_next(frame_source_t *fs, const uint8_t **raw);

void frame_source_close(frame_source_t *fs);

/* Set the sensor's exposure and analogue gain through its V4L2 sub-device
 * (they reset to dark defaults every time the camera is set up). Returns 0 on success. */
int camera_set_exposure_gain(const char *subdev, int exposure, int analogue_gain);

#endif /* VISION_FRAME_SOURCE_H */

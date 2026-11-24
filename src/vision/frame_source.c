#include "vision/frame_source.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#define NUM_BUFFERS 4

struct frame_source {
    /* camera */
    int fd;
    void *map[NUM_BUFFERS];
    size_t map_len[NUM_BUFFERS];
    bool streaming;
    /* file (or, for the camera, the cached copy of the latest frame) */
    FILE *fp;
    uint8_t *frame;
    int rate_hz; /* file playback speed; 0 = as fast as possible */
};

/* ioctl that retries when a signal interrupts it. */
static int xioctl(int fd, unsigned long req, void *arg)
{
    int r;
    do {
        r = ioctl(fd, req, arg);
    } while (r == -1 && errno == EINTR);
    return r;
}

frame_source_t *frame_source_open_camera(const char *device)
{
    frame_source_t *fs = calloc(1, sizeof(*fs));
    if (fs == NULL) {
        return NULL;
    }
    fs->fd = -1;
    fs->frame = malloc(FRAME_BYTES);
    if (fs->frame == NULL) {
        goto fail;
    }

    fs->fd = open(device, O_RDWR);
    if (fs->fd < 0) {
        fprintf(stderr, "[vision] cannot open %s: %s (did you run beagle-camera-setup?)\n",
                device, strerror(errno));
        goto fail;
    }

    struct v4l2_format fmt;
    memset(&fmt, 0, sizeof fmt);
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    fmt.fmt.pix.width = FRAME_W;
    fmt.fmt.pix.height = FRAME_H;
    fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_SRGGB8;
    fmt.fmt.pix.field = V4L2_FIELD_NONE;
    if (xioctl(fs->fd, VIDIOC_S_FMT, &fmt) < 0) {
        fprintf(stderr, "[vision] set format failed: %s\n", strerror(errno));
        goto fail;
    }
    if (fmt.fmt.pix.width != FRAME_W || fmt.fmt.pix.height != FRAME_H ||
        fmt.fmt.pix.pixelformat != V4L2_PIX_FMT_SRGGB8 ||
        fmt.fmt.pix.bytesperline != FRAME_W) {
        fprintf(stderr, "[vision] camera gave an unexpected format (%ux%u, line %u bytes)\n",
                fmt.fmt.pix.width, fmt.fmt.pix.height, fmt.fmt.pix.bytesperline);
        goto fail;
    }

    struct v4l2_requestbuffers req;
    memset(&req, 0, sizeof req);
    req.count = NUM_BUFFERS;
    req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;
    if (xioctl(fs->fd, VIDIOC_REQBUFS, &req) < 0 || req.count < 2) {
        fprintf(stderr, "[vision] cannot get camera buffers: %s\n", strerror(errno));
        goto fail;
    }

    for (unsigned i = 0; i < req.count && i < NUM_BUFFERS; i++) {
        struct v4l2_buffer buf;
        memset(&buf, 0, sizeof buf);
        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        buf.index = i;
        if (xioctl(fs->fd, VIDIOC_QUERYBUF, &buf) < 0) {
            goto fail;
        }
        fs->map_len[i] = buf.length;
        fs->map[i] = mmap(NULL, buf.length, PROT_READ | PROT_WRITE, MAP_SHARED, fs->fd,
                          buf.m.offset);
        if (fs->map[i] == MAP_FAILED) {
            fs->map[i] = NULL;
            goto fail;
        }
        if (xioctl(fs->fd, VIDIOC_QBUF, &buf) < 0) {
            goto fail;
        }
    }

    enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (xioctl(fs->fd, VIDIOC_STREAMON, &type) < 0) {
        fprintf(stderr, "[vision] cannot start streaming: %s\n", strerror(errno));
        goto fail;
    }
    fs->streaming = true;
    return fs;

fail:
    frame_source_close(fs);
    return NULL;
}

frame_source_t *frame_source_open_file(const char *path)
{
    frame_source_t *fs = calloc(1, sizeof(*fs));
    if (fs == NULL) {
        return NULL;
    }
    fs->fd = -1;
    fs->fp = fopen(path, "rb");
    fs->rate_hz = FRAME_RATE_HZ;
    fs->frame = malloc(FRAME_BYTES);
    if (fs->fp == NULL || fs->frame == NULL) {
        fprintf(stderr, "[vision] cannot open recording %s\n", path);
        frame_source_close(fs);
        return NULL;
    }
    return fs;
}

/* Take one filled buffer from the camera, or return -1/1 as frame_source_next does. */
static int dequeue(frame_source_t *fs, int timeout_ms)
{
    struct pollfd pfd = { .fd = fs->fd, .events = POLLIN };
    int r = poll(&pfd, 1, timeout_ms);
    if (r == 0) {
        return -2; /* nothing ready */
    }
    if (r < 0) {
        return (errno == EINTR) ? -2 : -1;
    }
    struct v4l2_buffer buf;
    memset(&buf, 0, sizeof buf);
    buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buf.memory = V4L2_MEMORY_MMAP;
    if (xioctl(fs->fd, VIDIOC_DQBUF, &buf) < 0) {
        return (errno == EAGAIN) ? -2 : -1;
    }
    return (int)buf.index;
}

static void requeue(frame_source_t *fs, int index)
{
    struct v4l2_buffer buf;
    memset(&buf, 0, sizeof buf);
    buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buf.memory = V4L2_MEMORY_MMAP;
    buf.index = (unsigned)index;
    xioctl(fs->fd, VIDIOC_QBUF, &buf);
}

static int next_from_camera(frame_source_t *fs, const uint8_t **raw)
{
    /* Wait up to 200 ms so the caller can notice a stop request. */
    int idx = dequeue(fs, 200);
    if (idx == -2) {
        return 1;
    }
    if (idx < 0) {
        return -1;
    }

    /* If we fell behind, frames are queued: skip to the newest one. */
    for (;;) {
        int newer = dequeue(fs, 0);
        if (newer < 0) {
            break;
        }
        requeue(fs, idx);
        idx = newer;
    }

    /* The camera's buffers are very slow to read pixel by pixel, so copy the
     * frame into ordinary memory once and hand the buffer straight back. */
    memcpy(fs->frame, fs->map[idx], FRAME_BYTES);
    requeue(fs, idx);
    *raw = fs->frame;
    return 0;
}

static int next_from_file(frame_source_t *fs, const uint8_t **raw)
{
    /* Pace like the real camera (unless asked to play as fast as possible). */
    if (fs->rate_hz > 0) {
        struct timespec ts = { 1 / fs->rate_hz, (1000000000L / fs->rate_hz) % 1000000000L };
        nanosleep(&ts, NULL);
    }

    if (fread(fs->frame, 1, FRAME_BYTES, fs->fp) != FRAME_BYTES) {
        rewind(fs->fp); /* end of recording: start again */
        if (fread(fs->frame, 1, FRAME_BYTES, fs->fp) != FRAME_BYTES) {
            return -1;
        }
    }
    *raw = fs->frame;
    return 0;
}

void frame_source_set_rate(frame_source_t *fs, int rate_hz)
{
    fs->rate_hz = (rate_hz > 0) ? rate_hz : 0;
}

int frame_source_next(frame_source_t *fs, const uint8_t **raw)
{
    return (fs->fp != NULL) ? next_from_file(fs, raw) : next_from_camera(fs, raw);
}

void frame_source_close(frame_source_t *fs)
{
    if (fs == NULL) {
        return;
    }
    if (fs->streaming) {
        enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        xioctl(fs->fd, VIDIOC_STREAMOFF, &type);
    }
    for (int i = 0; i < NUM_BUFFERS; i++) {
        if (fs->map[i] != NULL) {
            munmap(fs->map[i], fs->map_len[i]);
        }
    }
    if (fs->fd >= 0) {
        close(fs->fd);
    }
    if (fs->fp != NULL) {
        fclose(fs->fp);
    }
    free(fs->frame);
    free(fs);
}

int camera_set_exposure_gain(const char *subdev, int exposure, int analogue_gain)
{
    int fd = open(subdev, O_RDWR);
    if (fd < 0) {
        fprintf(stderr, "[vision] cannot open %s: %s\n", subdev, strerror(errno));
        return -1;
    }
    int rc = 0;
    struct v4l2_control c;

    c.id = V4L2_CID_EXPOSURE;
    c.value = exposure;
    if (xioctl(fd, VIDIOC_S_CTRL, &c) < 0) {
        fprintf(stderr, "[vision] cannot set exposure: %s\n", strerror(errno));
        rc = -1;
    }
    c.id = V4L2_CID_ANALOGUE_GAIN;
    c.value = analogue_gain;
    if (xioctl(fd, VIDIOC_S_CTRL, &c) < 0) {
        fprintf(stderr, "[vision] cannot set gain: %s\n", strerror(errno));
        rc = -1;
    }
    close(fd);
    return rc;
}

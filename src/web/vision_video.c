/*
 * vision_video.c - see vision_video.h.
 */
#include "web/vision_video.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common/module_thread.h"
#include "common/time_util.h"
#include "web/jpeg_encode.h"
#include "web/mjpeg_parser.h"

#define MAX_JPEG MJPEG_MAX_FRAME_BYTES /* the same limit as the GStreamer source; Web's buffer fits it */
#define LIVE_TIMEOUT_NS 1500000000ull  /* no new frame for this long = not live */
#define REPORT_AFTER_FRAMES 30         /* log the encode time once, after this many frames */

static module_thread_t s_thread;
static web_get_frame_fn s_get_frame;
static uint8_t *s_rgb = NULL;  /* Vision's picture; only the thread touches it */
static uint8_t *s_back = NULL; /* JPEG being encoded; only the thread touches it */
static atomic_bool s_watched; /* a browser is connected (set by web.c); encode only then */

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static uint8_t *s_front = NULL; /* newest finished JPEG; this and everything below is guarded by s_lock */
static size_t s_front_len = 0;
static uint32_t s_seq = 0;   /* bumped for every new JPEG, never 0 once there is one */
static uint32_t s_frame = 0; /* Vision frame number of s_front */
static uint64_t s_time_ns = 0; /* when a new frame number was last seen (encoded or not) */
static unsigned s_encodes = 0;
static uint64_t s_encode_ns_total = 0;

static void *video_loop(void *arg)
{
    (void)arg;
    periodic_timer_t timer;
    periodic_timer_init(&timer, VISION_VIDEO_RATE_HZ);
    uint32_t last_seen = 0;    /* newest frame number Vision gave us */
    uint32_t last_encoded = 0; /* frame number of the newest JPEG */
    bool warned = false;

    while (module_thread_should_run(&s_thread)) {
        uint32_t frame = s_get_frame(s_rgb);

        if (frame != 0 && frame != last_seen) {
            last_seen = frame; /* the camera is delivering, watched or not */
            pthread_mutex_lock(&s_lock);
            s_time_ns = time_now_ns();
            pthread_mutex_unlock(&s_lock);
        }

        /* Encode only for an audience; s_rgb still holds frame last_seen, so a browser that
         * connects gets a picture on the next poll. */
        if (frame != 0 && frame != last_encoded && atomic_load(&s_watched)) {
            last_encoded = frame;
            uint64_t t0 = time_now_ns();
            size_t n = jpeg_encode_rgb(s_rgb, WEB_VIDEO_W, WEB_VIDEO_H, JPEG_ENCODE_QUALITY, s_back,
                                       MAX_JPEG);
            uint64_t took = time_now_ns() - t0;

            if (n > 0) {
                pthread_mutex_lock(&s_lock);
                uint8_t *done = s_back; /* swap instead of copying */
                s_back = s_front;
                s_front = done;
                s_front_len = n;
                s_seq = (s_seq + 1 == 0) ? 1 : s_seq + 1;
                s_frame = frame;
                s_encodes++;
                s_encode_ns_total += took;
                unsigned encodes = s_encodes;
                uint64_t total = s_encode_ns_total;
                pthread_mutex_unlock(&s_lock);

                if (encodes == REPORT_AFTER_FRAMES) {
                    printf("[web] video: %dx%d JPEG takes %.1f ms on average to encode\n",
                           WEB_VIDEO_W, WEB_VIDEO_H, (double)total / encodes / 1e6);
                }
            } else if (!warned) {
                warned = true;
                fprintf(stderr, "[web] video: could not encode Vision's frame %u as a JPEG\n",
                        (unsigned)frame);
            }
        }
        periodic_timer_wait(&timer);
    }
    return NULL;
}

static void free_buffers(void)
{
    free(s_rgb);
    free(s_back);
    s_rgb = s_back = NULL;
    pthread_mutex_lock(&s_lock);
    free(s_front);
    s_front = NULL;
    s_front_len = 0;
    s_time_ns = 0; /* stopped = not live */
    pthread_mutex_unlock(&s_lock);
}

int vision_video_start(web_get_frame_fn get_frame)
{
    if (get_frame == NULL) {
        return -1;
    }
    vision_video_stop(); /* in case it is still running */

    s_get_frame = get_frame;
    s_rgb = malloc(WEB_VIDEO_RGB_BYTES);
    s_back = malloc(MAX_JPEG);
    uint8_t *front = malloc(MAX_JPEG);
    pthread_mutex_lock(&s_lock);
    s_front = front;
    s_front_len = 0;
    s_seq = 0;
    s_frame = 0;
    s_time_ns = 0;
    s_encodes = 0;
    s_encode_ns_total = 0;
    pthread_mutex_unlock(&s_lock);

    if (s_rgb == NULL || s_back == NULL || front == NULL) {
        fprintf(stderr, "[web] video: out of memory\n");
        free_buffers();
        return -1;
    }
    if (module_thread_start(&s_thread, "web-video", video_loop, NULL, 0) != 0) {
        free_buffers();
        return -1;
    }
    return 0;
}

void vision_video_stop(void)
{
    module_thread_stop(&s_thread);
    free_buffers();
}

size_t vision_video_get_latest(uint8_t *dst, size_t cap, uint32_t *seq, uint32_t *frame)
{
    size_t n = 0;
    pthread_mutex_lock(&s_lock);
    if (s_seq != *seq && s_front != NULL && s_front_len > 0 && s_front_len <= cap) {
        memcpy(dst, s_front, s_front_len);
        n = s_front_len;
        *seq = s_seq;
        *frame = s_frame;
    }
    pthread_mutex_unlock(&s_lock);
    return n;
}

bool vision_video_is_live(void)
{
    pthread_mutex_lock(&s_lock);
    bool live = s_time_ns != 0 && time_now_ns() - s_time_ns < LIVE_TIMEOUT_NS;
    pthread_mutex_unlock(&s_lock);
    return live;
}

unsigned vision_video_encode_count(void)
{
    pthread_mutex_lock(&s_lock);
    unsigned c = s_encodes;
    pthread_mutex_unlock(&s_lock);
    return c;
}

unsigned vision_video_avg_encode_us(void)
{
    pthread_mutex_lock(&s_lock);
    unsigned us = s_encodes > 0 ? (unsigned)(s_encode_ns_total / s_encodes / 1000u) : 0;
    pthread_mutex_unlock(&s_lock);
    return us;
}

void vision_video_set_watched(bool watched)
{
    atomic_store(&s_watched, watched);
}

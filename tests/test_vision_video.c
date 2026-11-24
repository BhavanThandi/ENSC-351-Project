/*
 * test_vision_video.c - the video source that JPEG-encodes Vision's frames, with a fake
 * get_frame: nothing happens until there is a frame, each new frame number is encoded once and
 * comes out tagged with that number, unchanged numbers are skipped, the source polls at about
 * VISION_VIDEO_RATE_HZ, goes "not live" 1.5 s after the frames stop, encodes nothing while no
 * browser watches (but still reports live) and starts again within a poll when one does, and
 * stops and restarts cleanly (run under ASan to check for leaks).
 */
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "common/time_util.h"
#include "web/vision_video.h"
#include "test_util.h"

#define CAP (512 * 1024)

static atomic_uint g_frame; /* what the fake Vision reports; 0 = no frame yet */
static atomic_uint g_calls; /* how often get_frame was called */

static uint32_t fake_get_frame(uint8_t *rgb)
{
    atomic_fetch_add(&g_calls, 1);
    uint32_t frame = atomic_load(&g_frame);
    if (frame == 0) {
        return 0; /* like Vision before its first frame: rgb untouched */
    }
    for (size_t i = 0; i < WEB_VIDEO_RGB_BYTES; i++) {
        rgb[i] = (uint8_t)(i / 3 % WEB_VIDEO_W + frame * 7); /* a stripe pattern that moves */
    }
    return frame;
}

static uint8_t g_jpeg[CAP];

/* Wait up to timeout_ms for a new JPEG; returns its size (0 = timed out). */
static size_t wait_for_jpeg(uint32_t *seq, uint32_t *frame, int timeout_ms)
{
    for (int waited = 0; waited < timeout_ms; waited += 10) {
        size_t n = vision_video_get_latest(g_jpeg, sizeof(g_jpeg), seq, frame);
        if (n > 0) {
            return n;
        }
        time_sleep_ms(10);
    }
    return 0;
}

static void check_is_jpeg(size_t n)
{
    CHECK(n > 4 && n < CAP);
    CHECK(g_jpeg[0] == 0xFF && g_jpeg[1] == 0xD8);
    CHECK(g_jpeg[n - 2] == 0xFF && g_jpeg[n - 1] == 0xD9);
}

int main(void)
{
    uint32_t seq = 0, frame = 0;

    CHECK(vision_video_start(NULL) == -1);
    vision_video_stop(); /* never started: harmless */
    CHECK(!vision_video_is_live());
    CHECK(vision_video_get_latest(g_jpeg, sizeof(g_jpeg), &seq, &frame) == 0);

    vision_video_set_watched(true); /* a browser is connected (see the unwatched part below) */

    /* no frame from Vision yet: polled, but nothing encoded and not live */
    atomic_store(&g_frame, 0);
    CHECK(vision_video_start(fake_get_frame) == 0);
    time_sleep_ms(300);
    CHECK(atomic_load(&g_calls) >= 2);
    CHECK(vision_video_encode_count() == 0);
    CHECK(!vision_video_is_live());
    CHECK(vision_video_get_latest(g_jpeg, sizeof(g_jpeg), &seq, &frame) == 0);

    /* frame 5 arrives: encoded once, tagged 5 */
    atomic_store(&g_frame, 5);
    size_t n = wait_for_jpeg(&seq, &frame, 1000);
    check_is_jpeg(n);
    CHECK(frame == 5);
    CHECK(vision_video_is_live());

    /* the same frame number again: skipped, nothing new to fetch */
    time_sleep_ms(400);
    CHECK(vision_video_encode_count() == 1);
    CHECK(vision_video_get_latest(g_jpeg, sizeof(g_jpeg), &seq, &frame) == 0);

    /* new frames are picked up, each with its own number */
    for (uint32_t f = 6; f <= 9; f++) {
        atomic_store(&g_frame, f);
        n = wait_for_jpeg(&seq, &frame, 1000);
        check_is_jpeg(n);
        CHECK(frame == f);
    }
    CHECK(vision_video_encode_count() == 5);
    printf("vision_video: average encode %u us\n", vision_video_avg_encode_us());

    /* a buffer too small for the JPEG: nothing copied, and the frame is still there afterwards */
    atomic_store(&g_frame, 10);
    time_sleep_ms(300);
    uint32_t seq_before = seq;
    CHECK(vision_video_get_latest(g_jpeg, 100, &seq, &frame) == 0);
    CHECK(seq == seq_before);
    n = wait_for_jpeg(&seq, &frame, 1000);
    check_is_jpeg(n);
    CHECK(frame == 10);

    /* polling rate: about VISION_VIDEO_RATE_HZ calls a second */
    unsigned calls0 = atomic_load(&g_calls);
    time_sleep_ms(1000);
    unsigned calls = atomic_load(&g_calls) - calls0;
    CHECK(calls >= VISION_VIDEO_RATE_HZ - 4 && calls <= VISION_VIDEO_RATE_HZ + 2);

    /* Vision stops producing new frames (same number forever): not live 1.5 s after the last one */
    atomic_store(&g_frame, 11);
    n = wait_for_jpeg(&seq, &frame, 1000);
    check_is_jpeg(n);
    CHECK(frame == 11);
    time_sleep_ms(1000);
    CHECK(vision_video_is_live());
    time_sleep_ms(700);
    CHECK(!vision_video_is_live());
    /* ...and live again as soon as a new frame comes */
    atomic_store(&g_frame, 12);
    n = wait_for_jpeg(&seq, &frame, 1000);
    check_is_jpeg(n);
    CHECK(frame == 12 && vision_video_is_live());

    /* nobody watching: new frame numbers still count as live, but nothing is encoded */
    vision_video_set_watched(false);
    unsigned encodes = vision_video_encode_count();
    for (uint32_t f = 20; f <= 24; f++) {
        atomic_store(&g_frame, f);
        time_sleep_ms(150);
    }
    CHECK(vision_video_encode_count() == encodes);
    CHECK(vision_video_get_latest(g_jpeg, sizeof(g_jpeg), &seq, &frame) == 0);
    CHECK(vision_video_is_live());
    time_sleep_ms(1700); /* frames stop: not live, watched or not */
    CHECK(!vision_video_is_live());
    atomic_store(&g_frame, 25);
    for (int waited = 0; waited < 1000 && !vision_video_is_live(); waited += 10) {
        time_sleep_ms(10);
    }
    CHECK(vision_video_is_live());
    CHECK(vision_video_encode_count() == encodes);

    /* a browser connects: the current frame is encoded on the next poll */
    uint64_t t0 = time_now_ns();
    vision_video_set_watched(true);
    n = wait_for_jpeg(&seq, &frame, 1000);
    check_is_jpeg(n);
    CHECK(frame == 25 && vision_video_encode_count() == encodes + 1);
    printf("vision_video: first picture %.0f ms after a browser connected\n",
           (double)(time_now_ns() - t0) / 1e6);
    CHECK(time_now_ns() - t0 < 400000000ull); /* one poll is 67 ms; generous for ASan */

    /* stopping: not live, nothing to fetch, no leaks */
    vision_video_stop();
    CHECK(!vision_video_is_live());
    CHECK(vision_video_get_latest(g_jpeg, sizeof(g_jpeg), &seq, &frame) == 0);
    vision_video_stop(); /* twice is fine */

    /* restart: starts from scratch, even with the same frame number Vision had before */
    seq = 0;
    CHECK(vision_video_start(fake_get_frame) == 0);
    CHECK(vision_video_start(fake_get_frame) == 0); /* starting twice restarts it */
    n = wait_for_jpeg(&seq, &frame, 1000);
    check_is_jpeg(n);
    CHECK(frame == 25 && vision_video_encode_count() == 1);
    vision_video_stop();

    printf("test_vision_video: all passed\n");
    return 0;
}

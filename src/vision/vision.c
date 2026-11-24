/*
 * vision.c - Vision module (owner: Ishaan)
 *
 * Pipeline, once per camera frame:
 *   raw Bayer frame -> grey image -> AprilTag detector -> tracker (stable IDs)
 *   -> pick the target -> offsets + distance -> publish to Behaviour / Web / Re-ID.
 *
 * The person to follow wears a printed AprilTag. (Person detection from the TI
 * accelerator can later replace the marker detector; everything after it stays.)
 *
 * Frame source: the real camera, or - if the environment variable
 * VISION_RAW_FILE names a raw recording - that file played in a loop, so the
 * module can be run on a PC without a camera.
 *
 * Vision never stops publishing while its thread runs:
 *   - No camera (a PC, or the board before beagle-camera-setup): a warning,
 *     then "no target" at 15 Hz while it tries to open the camera every 2 s.
 *   - The camera fails mid-run: logged once, the camera is closed, and Vision
 *     carries on as if there were none (and so reopens it when it can).
 *   - The camera is late (no frame for 200 ms): "not seen" for the newest
 *     frame number, once per 200 ms, until frames come back.
 * A VISION_RAW_FILE that can't be opened at start-up is still an error.
 */
#include "vision/vision.h"

#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "common/module_thread.h"
#include "common/time_util.h"
#include "interfaces/reid_to_vision.h"
#include "interfaces/vision_to_behaviour.h"
#include "interfaces/vision_to_reid.h"
#include "interfaces/vision_to_web.h"
#include "interfaces/web_to_vision.h"
#include "vision/bayer.h"
#include "vision/crops.h"
#include "vision/frame_source.h"
#include "vision/geometry.h"
#include "vision/marker.h"
#include "vision/tracker.h"

#define CAMERA_DEVICE "/dev/video-imx219-cam0"
#define CAMERA_SUBDEV "/dev/v4l-imx219-subdev0"
#define CAMERA_EXPOSURE 800
#define CAMERA_ANALOGUE_GAIN 225

/* FOCAL_PX (the camera's focal length in pixels) is in frame_source.h. */
/* Smoothing of the distance: 0..1, higher follows changes faster. */
#define DISTANCE_ALPHA 0.3f
/* Frames the target may be out of sight before we give up on it (about 5 s at
 * the board's 9 frames per second; 3 s at the camera's full 15). */
#define TARGET_LOST_FRAMES 45
/* A target out of sight longer than this many frames gets a fresh distance
 * (no smoothing from before) when it is seen again. */
#define DIST_STALE_FRAMES 3
/* Detector resolution: 1.0 = full (slow), 2.0 = half, 4.0 = quarter.
 * On the board: 2.0 takes 264 ms per frame, 4.0 takes 83 ms and finds the tag
 * just as often at 3 m. */
#define MARKER_DECIMATE 4.0f
/* Oldest Re-ID match (in frames) still trusted to rename a track. */
#define REID_MAX_MATCH_AGE 4u
/* How often "no target" is published when running without a camera. */
#define NO_CAMERA_RATE_HZ 15
/* How often to try opening the camera again when there is none. */
#define CAMERA_RETRY_MS 2000

static vision_io_t s_io;
static module_thread_t s_thread;

static frame_source_t *s_source;
static marker_detector_t *s_detector;
static uint8_t *s_gray;
static crops_t *s_crops;

/* Find the box with this ID in boxes[]; NULL if absent. */
static const person_box_t *find_box(const person_box_t *boxes, int n, int32_t id)
{
    for (int i = 0; i < n; i++) {
        if (boxes[i].id == id) {
            return &boxes[i];
        }
    }
    return NULL;
}

/* The detection a tracked box came from (the tracker copies the detection's
 * box, so it overlaps it completely). NULL if none. */
static const marker_hit_t *hit_for_box(const marker_hit_t *hits, int n, const person_box_t *box)
{
    const marker_hit_t *best = NULL;
    float best_iou = 0.9f;
    for (int i = 0; i < n; i++) {
        float iou = box_iou(&hits[i].box, box);
        if (iou > best_iou) {
            best_iou = iou;
            best = &hits[i];
        }
    }
    return best;
}

/* The box covering the most image (the closest person). */
static int32_t biggest_box_id(const person_box_t *boxes, int n)
{
    int best = 0;
    for (int i = 1; i < n; i++) {
        if (boxes[i].w * boxes[i].h > boxes[best].w * boxes[best].h) {
            best = i;
        }
    }
    return boxes[best].id;
}

/* "Nobody seen" for this frame number: no boxes, target not detected. Sent
 * while there is no camera, and while the camera is late, so Behaviour, Web
 * and Re-ID still get regular (state) updates and can tell Vision is alive. */
static void publish_empty(uint32_t frame, int32_t target_id)
{
    vision_to_behaviour_t to_behaviour = { 0 };
    to_behaviour.frame = frame;
    to_behaviour.target_id = target_id;
    mailbox_publish(s_io.behaviour_out, &to_behaviour);

    vision_to_web_t to_web = { 0 };
    to_web.frame = frame;
    to_web.target_id = target_id;
    mailbox_publish(s_io.web_out, &to_web);

    vision_to_reid_t to_reid = { 0 };
    to_reid.frame = frame;
    to_reid.target_id = target_id;
    mailbox_publish(s_io.reid_out, &to_reid);
}

/* Where frames come from: the recording named by VISION_RAW_FILE (NULL = the
 * camera), and its playback speed from VISION_RAW_FPS (-1 = default). */
static char *s_recording;
static int s_recording_fps = -1;

/* Open the recording or the camera. quiet: if it isn't there at all (no file,
 * no camera device), return NULL without printing anything, for the retries
 * every CAMERA_RETRY_MS. */
static frame_source_t *open_source(bool quiet)
{
    if (s_recording != NULL) {
        if (quiet && access(s_recording, R_OK) != 0) {
            return NULL;
        }
        frame_source_t *fs = frame_source_open_file(s_recording);
        if (fs != NULL && s_recording_fps >= 0) {
            frame_source_set_rate(fs, s_recording_fps);
        }
        return fs;
    }
    if (quiet && access(CAMERA_DEVICE, F_OK) != 0) {
        return NULL;
    }
    /* The sensor forgets its exposure/gain after every camera setup. */
    camera_set_exposure_gain(CAMERA_SUBDEV, CAMERA_EXPOSURE, CAMERA_ANALOGUE_GAIN);
    return frame_source_open_camera(CAMERA_DEVICE);
}

/* The newest frame, shrunk for the video stream (see vision_copy_latest_frame). */
static pthread_mutex_t s_stream_lock = PTHREAD_MUTEX_INITIALIZER;
static uint8_t s_stream_rgb[VISION_STREAM_BYTES];
static uint32_t s_stream_frame; /* 0 = none yet */

/* No camera any more: vision_copy_latest_frame() returns 0 ("no signal"). */
static void clear_stream_frame(void)
{
    pthread_mutex_lock(&s_stream_lock);
    s_stream_frame = 0;
    pthread_mutex_unlock(&s_stream_lock);
}

static void publish_stream_frame(const uint8_t *raw, uint32_t frame)
{
    /* Convert outside the lock, so a reader never waits for the conversion. */
    static uint8_t scratch[VISION_STREAM_BYTES];
    bayer_rggb8_to_rgb_scaled(raw, FRAME_W, FRAME_H, scratch, VISION_STREAM_W, VISION_STREAM_H);
    pthread_mutex_lock(&s_stream_lock);
    memcpy(s_stream_rgb, scratch, sizeof scratch);
    s_stream_frame = frame;
    pthread_mutex_unlock(&s_stream_lock);
}

uint32_t vision_copy_latest_frame(uint8_t *out)
{
    pthread_mutex_lock(&s_stream_lock);
    uint32_t frame = s_stream_frame;
    if (frame != 0) {
        memcpy(out, s_stream_rgb, sizeof s_stream_rgb);
    }
    pthread_mutex_unlock(&s_stream_lock);
    return frame;
}

static void *vision_loop(void *arg)
{
    (void)arg;

    tracker_t tracker;
    tracker_init(&tracker);
    dist_filter_t dist;
    dist_filter_init(&dist);

    int32_t target_id = PERSON_ID_NONE;
    int frames_lost = 0;
    /* The code printed on the target's tag (-1 = not known yet), and the first
     * track ID handed out after the target was last seen. */
    int32_t target_tag = -1;
    int32_t new_since = 1;
    uint32_t frame = 0; /* keeps counting through camera outages, never goes back */
    uint32_t click_seq = 0;
    uint32_t reid_seq = 0;

    /* Camera trouble. Each problem is logged once, and so is the recovery. */
    bool camera_down = (s_source == NULL); /* no camera now, or it failed */
    bool stalled = false;                  /* the camera is open but late */
    uint64_t next_retry_ms = time_now_ms() + CAMERA_RETRY_MS;
    periodic_timer_t no_camera_timer;
    periodic_timer_init(&no_camera_timer, NO_CAMERA_RATE_HZ);

    while (module_thread_should_run(&s_thread)) {
        if (s_source == NULL) {
            /* No camera: "nobody there" at the camera's rate; try to open it
             * every CAMERA_RETRY_MS. */
            publish_empty(++frame, PERSON_ID_NONE);
            if (time_now_ms() >= next_retry_ms) {
                next_retry_ms = time_now_ms() + CAMERA_RETRY_MS;
                s_source = open_source(true);
            }
            if (s_source == NULL) {
                periodic_timer_wait(&no_camera_timer);
            }
            continue;
        }

        const uint8_t *raw = NULL;
        int rc = frame_source_next(s_source, &raw);
        if (rc > 0) {
            /* Nothing for 200 ms. Say "not seen" (same target, the tracker
             * untouched: no frame came) so everyone knows Vision is alive. */
            if (!stalled) {
                fprintf(stderr, "[vision] camera is late (no frame for 200 ms); "
                                "publishing \"not seen\" until frames come back\n");
                stalled = true;
            }
            publish_empty(frame, target_id);
            continue;
        }
        if (rc < 0) {
            /* Hard failure: close the camera and carry on as if there were none. */
            if (!camera_down) {
                fprintf(stderr, "[vision] camera failed; publishing \"no target\" and trying to "
                                "reopen it every %d s\n", CAMERA_RETRY_MS / 1000);
                camera_down = true;
            }
            frame_source_close(s_source);
            s_source = NULL;
            stalled = false;
            clear_stream_frame();
            /* Whoever was in view is gone; keep the IDs counting up so an old ID
             * is never handed to someone new. */
            int32_t next_id = tracker.next_id;
            tracker_init(&tracker);
            tracker.next_id = next_id;
            target_id = PERSON_ID_NONE;
            target_tag = -1;
            frames_lost = 0;
            dist_filter_reset(&dist);
            next_retry_ms = time_now_ms() + CAMERA_RETRY_MS;
            periodic_timer_init(&no_camera_timer, NO_CAMERA_RATE_HZ);
            continue;
        }
        if (camera_down) {
            fprintf(stderr, "[vision] camera frames are arriving; vision running\n");
            camera_down = false;
        }
        if (stalled) {
            fprintf(stderr, "[vision] camera frames are arriving again\n");
            stalled = false;
        }
        frame++;

        /* 1. Find the tags in this frame. */
        bayer_rggb8_to_gray(raw, FRAME_W, FRAME_H, s_gray);
        publish_stream_frame(raw, frame); /* before the boxes for this frame go out */
        marker_hit_t hits[MAX_PEOPLE];
        int n_hits = marker_detect(s_detector, s_gray, FRAME_W, FRAME_H, hits, MAX_PEOPLE);

        /* 2. Messages from other modules (applied to the tracker's IDs before
         *    this frame's boxes are matched). */
        web_to_vision_t click;
        if (mailbox_read_latest(s_io.click_in, &click, &click_seq, NULL)) {
            /* The user clicked a person: make them the target (ignore it if gone). */
            if (tracker_has_id(&tracker, click.person_id) && click.person_id != target_id) {
                target_id = click.person_id;
                target_tag = -1; /* learnt when they are next seen */
                frames_lost = 0;
                dist_filter_reset(&dist);
            }
        }
        reid_to_vision_t match;
        if (mailbox_read_latest(s_io.reid_in, &match, &reid_seq, NULL)) {
            /* Re-ID says this person is our target again: give them the target's ID.
             * Only while the target is actually missing, and only for a recent
             * frame, so a late result can't swap IDs after the target reappears. */
            if (match.is_match && target_id != PERSON_ID_NONE && match.target_id == target_id &&
                !tracker_has_id(&tracker, target_id) && frame - match.frame <= REID_MAX_MATCH_AGE) {
                tracker_rename(&tracker, match.person_id, target_id);
            }
        }

        /* 3. Give every box a stable ID. */
        person_box_t dets[MAX_PEOPLE];
        for (int i = 0; i < n_hits; i++) {
            dets[i] = hits[i].box;
        }
        person_box_t boxes[MAX_PEOPLE];
        int n = tracker_update(&tracker, dets, n_hits, boxes);

        /* 4. The tag's code says who it is. If the target is out of sight and
         *    exactly one box that appeared since then has the target's code, it
         *    is the target back: after a hide longer than the tracker remembers,
         *    or a move too fast for the boxes to overlap. Boxes that were
         *    already there are left alone, in case two people wear the same tag. */
        if (target_id != PERSON_ID_NONE && target_tag >= 0 && find_box(boxes, n, target_id) == NULL) {
            int match = -1;
            int matches = 0;
            for (int i = 0; i < n; i++) {
                const marker_hit_t *hit = hit_for_box(hits, n_hits, &boxes[i]);
                if (boxes[i].id >= new_since && hit != NULL && hit->tag_id == target_tag) {
                    match = i;
                    matches++;
                }
            }
            if (matches == 1) {
                tracker_rename(&tracker, boxes[match].id, target_id);
                boxes[match].id = target_id;
            }
        }

        /* 5. Choose / keep the target. */
        if (target_id == PERSON_ID_NONE && n > 0) {
            target_id = biggest_box_id(boxes, n); /* nobody chosen yet: take the closest */
            frames_lost = 0;
            dist_filter_reset(&dist);
        }
        const person_box_t *target = (target_id != PERSON_ID_NONE) ? find_box(boxes, n, target_id) : NULL;
        const marker_hit_t *target_hit = (target != NULL) ? hit_for_box(hits, n_hits, target) : NULL;
        if (target != NULL) {
            if (frames_lost > DIST_STALE_FRAMES) {
                /* Back after a while (by the tracker, the tag code or Re-ID): they
                 * may have moved, so start the distance afresh instead of easing
                 * out of the old value. */
                dist_filter_reset(&dist);
            }
            frames_lost = 0;
            target_tag = (target_hit != NULL) ? target_hit->tag_id : -1;
            new_since = tracker.next_id;
        } else if (target_id != PERSON_ID_NONE && ++frames_lost > TARGET_LOST_FRAMES) {
            target_id = PERSON_ID_NONE; /* gone too long: next frame picks a new one */
            target_tag = -1;
            dist_filter_reset(&dist);
        }

        /* 6. Publish. */
        vision_to_behaviour_t to_behaviour = { 0 };
        to_behaviour.frame = frame;
        to_behaviour.target_id = target_id;
        to_behaviour.target_detected = (target != NULL);
        if (target != NULL) {
            to_behaviour.offset_x = geom_offset_x(target);
            to_behaviour.offset_y = geom_offset_y(target);
            /* Distance from the tag's edge length, which (unlike the upright
             * box) does not change when the tag is turned in the image. */
            float side_px = (target_hit != NULL) ? target_hit->side_px : target->h * FRAME_H;
            float d = geom_distance_m(FOCAL_PX, MARKER_TAG_SIZE_M, side_px / FRAME_H, FRAME_H);
            if (d > 0.0f) {
                to_behaviour.distance_m = dist_filter_update(&dist, d, DISTANCE_ALPHA);
            }
        }
        mailbox_publish(s_io.behaviour_out, &to_behaviour);

        vision_to_web_t to_web = { 0 };
        to_web.frame = frame;
        to_web.target_id = target_id;
        to_web.count = (uint32_t)n;
        for (int i = 0; i < n; i++) {
            to_web.boxes[i] = boxes[i];
        }
        mailbox_publish(s_io.web_out, &to_web);

        /* Re-ID gets each tag box plus a small RGB crop of the torso below it (the
         * tags all look alike; the clothes don't). The crop pixels live in a ring of
         * buffers owned by `s_crops`; see vision_to_reid.h for how long they stay valid. */
        vision_to_reid_t to_reid = { 0 };
        to_reid.frame = frame;
        to_reid.target_id = target_id;
        to_reid.count = (uint32_t)n;
        person_box_t torso[MAX_PEOPLE];
        for (int i = 0; i < n; i++) {
            torso[i] = crops_torso_box(&boxes[i]);
        }
        image_crop_t crop[MAX_PEOPLE];
        crops_fill(s_crops, frame, raw, FRAME_W, FRAME_H, torso, n, crop);
        for (int i = 0; i < n; i++) {
            to_reid.people[i].box = boxes[i];
            to_reid.people[i].crop = crop[i];
        }
        mailbox_publish(s_io.reid_out, &to_reid);
    }
    return NULL;
}

int vision_init(const vision_io_t *io)
{
    if (io == NULL || io->click_in == NULL || io->reid_in == NULL || io->behaviour_out == NULL ||
        io->web_out == NULL || io->reid_out == NULL) {
        fprintf(stderr, "[vision] init: missing mailbox\n");
        return -1;
    }
    s_io = *io;

    const char *recording = getenv("VISION_RAW_FILE");
    if (recording != NULL && recording[0] != '\0') {
        s_recording = strdup(recording);
        /* VISION_RAW_FPS: playback speed (default the camera's 15; 0 = as fast as possible). */
        const char *fps = getenv("VISION_RAW_FPS");
        if (fps != NULL && fps[0] != '\0') {
            char *end = NULL;
            long v = strtol(fps, &end, 10);
            if (end == fps || *end != '\0' || v < 0 || v > 1000) {
                fprintf(stderr, "[vision] ignoring VISION_RAW_FPS=%s (want 0..1000; 0 = as fast "
                                "as possible); playing at %d frames per second\n",
                        fps, FRAME_RATE_HZ);
            } else {
                s_recording_fps = (int)v;
            }
        }
        s_source = (s_recording != NULL) ? open_source(false) : NULL;
        if (s_source == NULL) {
            fprintf(stderr, "[vision] init failed: can't play VISION_RAW_FILE=%s\n", recording);
            vision_cleanup();
            return -1;
        }
    } else {
        s_source = open_source(false);
        if (s_source == NULL) {
            /* Not an error: Vision publishes "no target" and keeps looking for
             * the camera every CAMERA_RETRY_MS (see vision_loop). */
            fprintf(stderr, "[vision] WARNING: no camera at %s; running WITHOUT vision "
                            "until it appears (Behaviour sees no target). On the board, run "
                            "beagle-camera-setup; on a PC, set VISION_RAW_FILE to a recording.\n",
                    CAMERA_DEVICE);
        }
    }
    s_detector = marker_create(MARKER_DECIMATE);
    s_gray = malloc(FRAME_BYTES);
    s_crops = crops_create();
    if (s_detector == NULL || s_gray == NULL || s_crops == NULL) {
        fprintf(stderr, "[vision] init failed\n");
        vision_cleanup();
        return -1;
    }
    return 0;
}

int vision_start(void)
{
    return module_thread_start(&s_thread, "vision", vision_loop, NULL, 0);
}

void vision_stop(void)
{
    module_thread_stop(&s_thread);
}

void vision_cleanup(void)
{
    frame_source_close(s_source);
    s_source = NULL;
    marker_destroy(s_detector);
    s_detector = NULL;
    free(s_gray);
    s_gray = NULL;
    crops_destroy(s_crops);
    s_crops = NULL;
    free(s_recording);
    s_recording = NULL;
    s_recording_fps = -1;
    clear_stream_frame();
    s_io = (vision_io_t){ 0 };
}

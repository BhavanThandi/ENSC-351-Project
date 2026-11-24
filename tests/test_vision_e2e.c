/*
 * End-to-end test of the Vision module on synthetic clips (src/vision/tools/test_clip.h).
 *
 * Each case writes a scripted clip to a temp folder, runs the real Vision
 * module on it (VISION_RAW_FILE, played at 50 frames a second), and checks every
 * frame's messages to Behaviour, Web and Re-ID against what the clip shows:
 *   approach - nothing seen while the tag is absent; then one stable ID, and
 *              the distance at 1.0, 2.0, 3.0 and 1.5 m within 5%
 *   sweep    - offset_x / offset_y follow the tag left/up and right/down;
 *              the ID survives the tag jumping further than its own width
 *   hide     - target kept (not detected) while hidden; same ID when it comes
 *              back, even after the tracker has forgotten it
 *   rotate   - a tag turned 45 degrees still reads the right distance
 *   two      - biggest tag picked first; a click switches the target; a Re-ID
 *              match gives a returning person the target's ID back; Re-ID crops
 *              show the person's shirt below the tag
 * (test_vision_pipeline.c covers start-up, the video-stream frame, an unknown
 * click and cleanup.)
 */
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "common/mailbox.h"
#include "interfaces/reid_to_vision.h"
#include "interfaces/vision_to_behaviour.h"
#include "interfaces/vision_to_reid.h"
#include "interfaces/vision_to_web.h"
#include "interfaces/web_to_vision.h"
#include "vision/frame_source.h"
#include "vision/tools/test_clip.h"
#include "vision/vision.h"

static int failures;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)
/* CHECK for a given clip frame, printing the frame number on failure. */
#define CHECK_AT(f, cond)                                                    \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: clip frame %d: %s\n", __FILE__, __LINE__, (f), #cond); \
            failures++;                                                      \
        }                                                                    \
    } while (0)

#define MAX_FRAMES 64
#define OFFSET_TOL 0.02f   /* offsets: 0.02 = 19 px across, 11 px up/down */
#define DISTANCE_TOL 0.05f /* 5% */

/* Everything Vision published for one clip, by clip frame. */
typedef struct {
    int frames;
    bool got[MAX_FRAMES];
    vision_to_behaviour_t beh[MAX_FRAMES];
    vision_to_web_t web[MAX_FRAMES];
    int reid_msgs; /* Re-ID messages whose crops were checked */
} run_t;

static mailbox_t s_click, s_reid_in, s_beh, s_web, s_reid_out;
static char s_dir[] = "/tmp/vision_e2e_XXXXXX";

static void sleep_ms(int ms)
{
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

/* Called for every new Web message (with the clip frame), so a case can click
 * or answer like Re-ID. May be NULL. */
typedef void (*on_frame_fn)(const vision_to_web_t *w, int clip_frame);
/* Called for every new Re-ID message while its crop pixels are valid. May be NULL. */
typedef void (*on_reid_fn)(const vision_to_reid_t *r, run_t *run);

/* Playback speed. Vision sleeps 1/PLAYBACK_FPS s after publishing each frame,
 * before reading the next, so the test always has that long to read the
 * messages (and click or answer like Re-ID) before the next frame is made,
 * even on a busy machine or under ASan. */
#define PLAYBACK_FPS "50"

static void destroy_mailboxes(void)
{
    mailbox_destroy(&s_click);
    mailbox_destroy(&s_reid_in);
    mailbox_destroy(&s_beh);
    mailbox_destroy(&s_web);
    mailbox_destroy(&s_reid_out);
}

/* Write the script's clip, run Vision over it once and record what it publishes. */
static void run_script(int script, run_t *run, on_frame_fn on_frame, on_reid_fn on_reid)
{
    memset(run, 0, sizeof *run);
    run->frames = clip_script_frames(script);
    if (run->frames <= 0 || run->frames > MAX_FRAMES) {
        CHECK(false);
        return;
    }
    char path[64];
    snprintf(path, sizeof path, "%s/%s.raw", s_dir, clip_script_name(script));
    CHECK(clip_write_script(path, script) == 0);
    setenv("VISION_RAW_FILE", path, 1);
    setenv("VISION_RAW_FPS", PLAYBACK_FPS, 1);

    mailbox_init(&s_click, sizeof(web_to_vision_t));
    mailbox_init(&s_reid_in, sizeof(reid_to_vision_t));
    mailbox_init(&s_beh, sizeof(vision_to_behaviour_t));
    mailbox_init(&s_web, sizeof(vision_to_web_t));
    mailbox_init(&s_reid_out, sizeof(vision_to_reid_t));
    vision_io_t io = {
        .click_in = &s_click, .reid_in = &s_reid_in, .behaviour_out = &s_beh,
        .web_out = &s_web, .reid_out = &s_reid_out,
    };
    if (vision_init(&io) != 0) {
        printf("FAIL %s:%d: vision_init failed for %s\n", __FILE__, __LINE__, path);
        failures++;
        destroy_mailboxes();
        unlink(path);
        return;
    }
    CHECK(vision_start() == 0);

    /* Vision frame N shows clip frame N-1. Poll every millisecond until the
     * last clip frame has been published (the clip then starts again).
     * Vision publishes Behaviour, Web, then Re-ID; read them the other way
     * round, so having read a frame's Web message means its Behaviour message
     * is already there. */
    uint32_t beh_seq = 0, web_seq = 0, reid_seq = 0;
    bool got_beh[MAX_FRAMES] = { false };
    uint32_t last_web = 0;
    for (int waited = 0; waited < 60000 && last_web < (uint32_t)run->frames; waited++) {
        /* Re-ID first: its crop pixels only live for a few frames. */
        vision_to_reid_t r;
        if (mailbox_read_latest(&s_reid_out, &r, &reid_seq, NULL) && r.frame >= 1 &&
            r.frame <= (uint32_t)run->frames && on_reid != NULL) {
            on_reid(&r, run);
            run->reid_msgs++;
        }
        vision_to_web_t w;
        bool new_web = mailbox_read_latest(&s_web, &w, &web_seq, NULL) && w.frame >= 1 &&
                       w.frame <= (uint32_t)run->frames;
        vision_to_behaviour_t b;
        if (mailbox_read_latest(&s_beh, &b, &beh_seq, NULL) && b.frame >= 1 &&
            b.frame <= (uint32_t)run->frames) {
            run->beh[b.frame - 1] = b;
            got_beh[b.frame - 1] = true;
        }
        if (new_web) {
            int f = (int)w.frame - 1;
            run->web[f] = w;
            run->got[f] = true;
            last_web = w.frame;
            if (on_frame != NULL) {
                on_frame(&w, f);
            }
        }
        sleep_ms(1);
    }
    CHECK(last_web >= (uint32_t)run->frames);
    int seen = 0;
    for (int f = 0; f < run->frames; f++) {
        run->got[f] = run->got[f] && got_beh[f];
        seen += run->got[f];
        /* Behaviour and Web agree about the target. */
        CHECK_AT(f, !run->got[f] || run->beh[f].target_id == run->web[f].target_id);
    }
    /* The test has 20 ms after every frame to read it: it should see (almost) all. */
    CHECK(seen >= run->frames - run->frames / 10);

    vision_stop();
    vision_cleanup();
    destroy_mailboxes();
    unlink(path);
}

static bool near(float a, float b, float tol)
{
    return fabsf(a - b) <= tol;
}

/* The tag box with this ID in a Web message, or NULL. */
static const person_box_t *web_box(const vision_to_web_t *w, int32_t id)
{
    for (uint32_t i = 0; i < w->count && i < MAX_PEOPLE; i++) {
        if (w->boxes[i].id == id) {
            return &w->boxes[i];
        }
    }
    return NULL;
}

/* Distance worked out from the tag box alone (no smoothing), for the report. */
static float box_distance(const vision_to_web_t *w, int32_t id)
{
    const person_box_t *b = web_box(w, id);
    return (b != NULL && b->h > 0.0f) ? FOCAL_PX * 0.127f / (b->h * FRAME_H) : 0.0f;
}

/* ---- approach -------------------------------------------------------------- */

static void test_approach(void)
{
    run_t run;
    run_script(CLIP_APPROACH, &run, NULL, NULL);
    for (int f = 0; f < run.frames; f++) {
        if (!run.got[f]) {
            continue;
        }
        clip_scene_t s;
        clip_script_scene(CLIP_APPROACH, f, &s);
        const vision_to_behaviour_t *b = &run.beh[f];
        if (s.count == 0) {
            /* Absent: nobody locked, nothing seen, no boxes. */
            CHECK_AT(f, !b->target_detected && b->target_id == PERSON_ID_NONE);
            CHECK_AT(f, run.web[f].count == 0);
        } else {
            CHECK_AT(f, b->target_detected && b->target_id == 1);
            CHECK_AT(f, run.web[f].count == 1 && run.web[f].boxes[0].id == 1);
            CHECK_AT(f, near(b->offset_x, 0.0f, OFFSET_TOL) && near(b->offset_y, 0.0f, OFFSET_TOL));
        }
    }
    /* Distance at the end of each still part (the published value is smoothed,
     * so it takes a few frames to settle after a move). */
    int checked = 0;
    for (int f = 1; f < run.frames; f++) {
        clip_scene_t prev, s, next;
        clip_script_scene(CLIP_APPROACH, f - 1, &prev);
        clip_script_scene(CLIP_APPROACH, f, &s);
        clip_script_scene(CLIP_APPROACH, f + 1, &next); /* empty past the end */
        if (s.count == 0 || prev.count == 0 || prev.tag[0].distance_m != s.tag[0].distance_m ||
            (next.count > 0 && next.tag[0].distance_m == s.tag[0].distance_m)) {
            continue; /* not the last frame of a still part */
        }
        checked++;
        float want = s.tag[0].distance_m;
        CHECK_AT(f, run.got[f]);
        float got = run.beh[f].distance_m;
        printf("approach: at %.1f m Vision says %.3f m (%+.1f%%), from the box alone %.3f m\n",
               (double)want, (double)got, (double)(100.0f * (got - want) / want),
               (double)box_distance(&run.web[f], 1));
        CHECK_AT(f, near(got, want, DISTANCE_TOL * want));
    }
    CHECK(checked == 4); /* 1.0, 2.0, 3.0 and 1.5 m */
}

/* ---- sweep ----------------------------------------------------------------- */

static void test_sweep(void)
{
    run_t run;
    run_script(CLIP_SWEEP, &run, NULL, NULL);
    float worst_x = 0.0f, worst_y = 0.0f;
    for (int f = 0; f < run.frames; f++) {
        if (!run.got[f]) {
            continue;
        }
        clip_scene_t s;
        clip_script_scene(CLIP_SWEEP, f, &s);
        const vision_to_behaviour_t *b = &run.beh[f];
        /* Same person all the way, including the fast jumps at the end. */
        CHECK_AT(f, b->target_detected && b->target_id == 1);
        CHECK_AT(f, run.web[f].count == 1 && run.web[f].boxes[0].id == 1);
        if (b->target_detected) {
            CHECK_AT(f, near(b->offset_x, s.tag[0].x, OFFSET_TOL));
            CHECK_AT(f, near(b->offset_y, s.tag[0].y, OFFSET_TOL));
            worst_x = fmaxf(worst_x, fabsf(b->offset_x - s.tag[0].x));
            worst_y = fmaxf(worst_y, fabsf(b->offset_y - s.tag[0].y));
        }
    }
    /* Left and up = negative x, positive y; right and down the other way.
     * Frames 7 and 20 are the ends of the slow sweep (test_clip.c). */
    CHECK(run.got[7] && run.beh[7].offset_x < -0.2f && run.beh[7].offset_y > 0.1f);
    CHECK(run.got[20] && run.beh[20].offset_x > 0.2f && run.beh[20].offset_y < -0.1f);
    printf("sweep: worst offset error x %.4f, y %.4f\n", (double)worst_x, (double)worst_y);
}

/* ---- hide ------------------------------------------------------------------ */

static void test_hide(void)
{
    run_t run;
    run_script(CLIP_HIDE, &run, NULL, NULL);
    for (int f = 0; f < run.frames; f++) {
        if (!run.got[f]) {
            continue;
        }
        clip_scene_t s;
        clip_script_scene(CLIP_HIDE, f, &s);
        const vision_to_behaviour_t *b = &run.beh[f];
        /* The target stays ID 1 the whole time (it is never gone 45 frames). */
        CHECK_AT(f, b->target_id == 1);
        if (s.count == 0) {
            CHECK_AT(f, !b->target_detected && run.web[f].count == 0);
        } else {
            /* Back after 4 frames (tracker still has it) and after 12 (it doesn't). */
            CHECK_AT(f, b->target_detected);
            CHECK_AT(f, run.web[f].count == 1 && run.web[f].boxes[0].id == 1);
            CHECK_AT(f, near(b->offset_x, s.tag[0].x, OFFSET_TOL));
        }
    }
    /* It came back closer (1.5 m instead of 2.0 m). The distance starts afresh
     * instead of easing down from the old 2.0 m. */
    int back = 23; /* first frame back after the long hide (test_clip.c) */
    CHECK_AT(back, run.got[back]);
    printf("hide: back at 1.5 m after 12 frames away: first distance %.3f m\n",
           (double)run.beh[back].distance_m);
    CHECK_AT(back, near(run.beh[back].distance_m, 1.5f, DISTANCE_TOL * 1.5f));
}

/* ---- rotate ---------------------------------------------------------------- */

static void test_rotate(void)
{
    run_t run;
    run_script(CLIP_ROTATE, &run, NULL, NULL);
    for (int f = 0; f < run.frames; f++) {
        if (run.got[f]) {
            CHECK_AT(f, run.beh[f].target_detected && run.beh[f].target_id == 1);
            CHECK_AT(f, near(run.beh[f].offset_x, -0.2f, OFFSET_TOL));
            CHECK_AT(f, near(run.beh[f].offset_y, 0.1f, OFFSET_TOL));
        }
    }
    int f = run.frames - 1; /* 8 frames at 45 degrees */
    CHECK_AT(f, run.got[f]);
    float got = run.beh[f].distance_m;
    printf("rotate: tag turned 45 degrees at 2.0 m: Vision says %.3f m (%+.1f%%); "
           "the upright box alone would say %.3f m\n",
           (double)got, (double)(100.0f * (got - 2.0f) / 2.0f), (double)box_distance(&run.web[f], 1));
    CHECK_AT(f, near(got, 2.0f, DISTANCE_TOL * 2.0f));
}

/* ---- two ------------------------------------------------------------------- */

/* State of the "two" case, shared with its callbacks. */
static struct {
    int32_t left_id, right_id, new_id;
    int click_frame;       /* clip frame the click was sent at, -1 = not yet */
    int reid_frame;        /* clip frame the Re-ID match was sent at, -1 = not yet */
    int crops_checked;
    int crop_w, crop_h;    /* size of the right person's last crop */
} s_two;

static void two_on_frame(const vision_to_web_t *w, int f)
{
    if (s_two.click_frame < 0 && w->count == 2 && w->target_id != PERSON_ID_NONE) {
        /* Both visible: remember who is who, then click the one not targeted. */
        const person_box_t *a = &w->boxes[0], *b = &w->boxes[1];
        const person_box_t *left = (a->x < b->x) ? a : b, *right = (a->x < b->x) ? b : a;
        s_two.left_id = left->id;
        s_two.right_id = right->id;
        web_to_vision_t click = { .frame = w->frame, .person_id = right->id };
        mailbox_publish(&s_click, &click);
        s_two.click_frame = f;
    }
    if (f >= 20) {
        /* The right person is back as a box with a new ID: answer like Re-ID
         * would, for every frame until the target has its ID back. */
        for (uint32_t i = 0; i < w->count; i++) {
            int32_t id = w->boxes[i].id;
            if (id != s_two.left_id && id != s_two.right_id) {
                s_two.new_id = id;
                reid_to_vision_t match = {
                    .frame = w->frame, .person_id = id, .target_id = s_two.right_id,
                    .confidence = 0.9f, .is_match = true,
                };
                mailbox_publish(&s_reid_in, &match);
                if (s_two.reid_frame < 0) {
                    s_two.reid_frame = f;
                }
            }
        }
    }
}

/* Mean colour of the bottom half of a crop. */
static void crop_mean_bottom(const image_crop_t *c, float rgb[3])
{
    double sum[3] = { 0, 0, 0 };
    int n = 0;
    for (int y = c->height / 2; y < c->height; y++) {
        for (int x = 0; x < c->width; x++) {
            const uint8_t *px = c->pixels + (size_t)y * c->stride + (size_t)x * 3;
            for (int k = 0; k < 3; k++) {
                sum[k] += px[k];
            }
            n++;
        }
    }
    for (int k = 0; k < 3; k++) {
        rgb[k] = n ? (float)(sum[k] / n) : 0.0f;
    }
}

static void two_on_reid(const vision_to_reid_t *r, run_t *run)
{
    (void)run;
    for (uint32_t i = 0; i < r->count && i < MAX_PEOPLE; i++) {
        const reid_person_t *p = &r->people[i];
        int f = (int)r->frame - 1;
        CHECK_AT(f, p->crop.pixels != NULL);
        if (p->crop.pixels == NULL) {
            continue;
        }
        /* Torso-sized: taller than wide, at most CROP_MAX_SIDE (128) a side. */
        CHECK_AT(f, p->crop.width >= 16 && p->crop.height >= 16);
        CHECK_AT(f, p->crop.width <= 128 && p->crop.height <= 128);
        CHECK_AT(f, p->crop.height > p->crop.width);
        CHECK_AT(f, p->crop.stride == (uint32_t)p->crop.width * 3);
        /* The box sent with it is still the tag's own box (about square). */
        float aspect = (p->box.w * FRAME_W) / (p->box.h * FRAME_H);
        CHECK_AT(f, aspect > 0.8f && aspect < 1.25f);
        /* The lower half of the crop is the shirt: red on the left, blue on the right. */
        float rgb[3];
        crop_mean_bottom(&p->crop, rgb);
        bool left = p->box.x + p->box.w / 2 < 0.5f;
        if (left) {
            CHECK_AT(f, rgb[0] > rgb[1] + 60.0f && rgb[0] > rgb[2] + 60.0f);
        } else {
            CHECK_AT(f, rgb[2] > rgb[0] + 60.0f && rgb[2] > rgb[1] + 60.0f);
            s_two.crop_w = p->crop.width;
            s_two.crop_h = p->crop.height;
        }
        s_two.crops_checked++;
    }
}

static void test_two(void)
{
    memset(&s_two, 0, sizeof s_two);
    s_two.left_id = s_two.right_id = s_two.new_id = PERSON_ID_NONE;
    s_two.click_frame = s_two.reid_frame = -1;

    run_t run;
    run_script(CLIP_TWO, &run, two_on_frame, two_on_reid);

    /* First frame: both seen, the bigger (closer, left) one is the target. */
    CHECK(run.got[0] && run.web[0].count == 2);
    CHECK(s_two.left_id >= 1 && s_two.right_id >= 1 && s_two.left_id != s_two.right_id);
    CHECK(run.beh[0].target_id == s_two.left_id && run.beh[0].offset_x < -0.3f);

    /* The click switched the target to the right person within two frames. */
    CHECK(s_two.click_frame >= 0 && s_two.click_frame <= 3);
    int switched = -1;
    for (int f = s_two.click_frame + 1; f < 8; f++) {
        if (run.got[f] && run.beh[f].target_id == s_two.right_id) {
            switched = f;
            break;
        }
    }
    CHECK(switched >= 0 && switched <= s_two.click_frame + 2);
    for (int f = (switched >= 0 ? switched : 8); f < 8; f++) {
        if (run.got[f]) {
            CHECK_AT(f, run.beh[f].target_id == s_two.right_id && run.beh[f].target_detected);
            CHECK_AT(f, near(run.beh[f].offset_x, 0.4f, OFFSET_TOL));
            CHECK_AT(f, near(run.beh[f].offset_y, 0.05f, OFFSET_TOL));
        }
    }
    if (switched >= 0 && run.got[7]) {
        printf("two: target switched by click (frame %d -> %d), distance %.3f m (drawn at 2.0 m)\n",
               s_two.click_frame, switched, (double)run.beh[7].distance_m);
        CHECK(near(run.beh[7].distance_m, 2.0f, DISTANCE_TOL * 2.0f));
    }

    /* Right person hidden (frames 8-19): still the target, not seen; the left
     * person keeps their ID. */
    for (int f = 8; f < 20; f++) {
        if (run.got[f]) {
            CHECK_AT(f, run.beh[f].target_id == s_two.right_id && !run.beh[f].target_detected);
            CHECK_AT(f, run.web[f].count == 1 && run.web[f].boxes[0].id == s_two.left_id);
        }
    }

    /* Back with another tag (frame 20): a new ID until Re-ID's match, then the
     * target's ID again. */
    CHECK(s_two.reid_frame >= 20 && s_two.reid_frame <= 22);
    CHECK(s_two.new_id != PERSON_ID_NONE);
    int restored = -1;
    for (int f = 20; f < run.frames; f++) {
        if (run.got[f] && run.beh[f].target_id == s_two.right_id && run.beh[f].target_detected) {
            restored = f;
            break;
        }
    }
    CHECK(restored >= 0 && restored <= s_two.reid_frame + 2);
    for (int f = (restored >= 0 ? restored : run.frames); f < run.frames; f++) {
        if (run.got[f]) {
            CHECK_AT(f, run.beh[f].target_id == s_two.right_id && run.beh[f].target_detected);
            CHECK_AT(f, near(run.beh[f].offset_x, 0.4f, OFFSET_TOL));
            CHECK_AT(f, web_box(&run.web[f], s_two.right_id) != NULL);
            CHECK_AT(f, web_box(&run.web[f], s_two.left_id) != NULL);
            CHECK_AT(f, web_box(&run.web[f], s_two.new_id) == NULL);
        }
    }
    printf("two: Re-ID match at frame %d restored the target at frame %d\n", s_two.reid_frame,
           restored);

    CHECK(run.reid_msgs >= run.frames / 2);
    CHECK(s_two.crops_checked >= run.frames / 2);
    printf("two: %d crops checked, right person's crop %d x %d px\n", s_two.crops_checked,
           s_two.crop_w, s_two.crop_h);
}

int main(void)
{
    if (mkdtemp(s_dir) == NULL) {
        printf("FAIL: cannot make a temp folder\n");
        return 1;
    }
    test_approach();
    test_sweep();
    test_hide();
    test_rotate();
    test_two();
    rmdir(s_dir);

    if (failures == 0) printf("vision e2e: all tests passed\n");
    return failures ? 1 : 0;
}

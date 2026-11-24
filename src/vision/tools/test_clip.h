/*
 * test_clip.h - make synthetic raw camera clips for testing Vision without a camera.
 *
 * Renders raw 8-bit RGGB 1920x1080 frames (the format frame_source plays, see
 * frame_source.h) of a grey textured wall with people wearing tag36h11 tags
 * on their chest. Each person is a coloured shirt with the printed tag (on a
 * white card) near its top. The tag's black square is
 *   FOCAL_PX * MARKER_TAG_SIZE_M / distance_m
 * pixels wide, so Vision should read back the distance it was drawn at.
 *
 * Used by tests/test_vision_e2e.c and by tools/make_test_clip.c.
 */
#ifndef VISION_TOOLS_TEST_CLIP_H
#define VISION_TOOLS_TEST_CLIP_H

#include <stdint.h>

#define CLIP_MAX_TAGS 4

typedef struct {
    int tag_id;       /* tag36h11 code number (0..586) */
    float distance_m; /* sets the tag's size in the image */
    float x, y;       /* tag centre, same scale as offset_x / offset_y:
                       * -1 left .. +1 right, -1 bottom .. +1 top */
    float angle_deg;  /* rotation in the image plane (0 = upright) */
    uint8_t shirt[3]; /* RGB of the shirt the tag is worn on */
} clip_tag_t;

typedef struct {
    int count; /* tags in this frame, 0..CLIP_MAX_TAGS */
    clip_tag_t tag[CLIP_MAX_TAGS];
} clip_scene_t;

/* Side of the tag's black square in pixels at this distance. */
float clip_tag_side_px(float distance_m);

/* Render one frame of `scene` into raw (FRAME_BYTES). `seed` changes the noise
 * (use the frame number). Returns 0, or -1 if a tag_id is not a valid code.
 * Not thread-safe (the first call draws the background once and keeps it). */
int clip_render(uint8_t *raw, const clip_scene_t *scene, uint32_t seed);

/* Scripted clips. */
typedef enum {
    CLIP_APPROACH, /* 3 frames empty, then a tag at the centre: 1.0 m, 2.0 m, 3.0 m (still
                    * at each), then back to 1.5 m */
    CLIP_SWEEP,    /* 1.5 m: moves left and up, then right and down, then jumps back fast */
    CLIP_HIDE,     /* hidden for 4 frames, then for 12 frames (coming back elsewhere, closer) */
    CLIP_ROTATE,   /* 2.0 m upright, then turned 45 degrees */
    CLIP_TWO,      /* two people; the right one hides, then comes back with another tag */
    CLIP_SCRIPT_COUNT
} clip_script_t;

/* Name of a script ("approach", "sweep", ...), or NULL if out of range. */
const char *clip_script_name(int script);
/* Script number for a name, or -1. */
int clip_script_find(const char *name);
/* Frames in a script. */
int clip_script_frames(int script);
/* What frame `frame` (0-based) of the script shows. */
void clip_script_scene(int script, int frame, clip_scene_t *scene);

/* Write all frames of a scene list to a raw file. scenes[i] is frame i.
 * Returns 0, or -1 on failure (message on stderr). */
int clip_write(const char *path, const clip_scene_t *scenes, int frames);
/* Write a whole script to a raw file. Returns 0 or -1. */
int clip_write_script(const char *path, int script);

#endif /* VISION_TOOLS_TEST_CLIP_H */

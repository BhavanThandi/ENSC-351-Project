/*
 * test_clip.c - synthetic raw clips for testing Vision (see test_clip.h).
 *
 * The scene is drawn in RGB and then sampled into the RGGB pattern bayer.c
 * expects: red at (even row, even column), green at (even, odd) and
 * (odd, even), blue at (odd, odd).
 *
 * The tag uses the AprilTag library's own picture of the code
 * (apriltag_to_image): for tag36h11 that is a 10 x 10 grid of cells, an
 * outer ring of white cells, a ring of black cells, and the 6 x 6 data bits
 * inside. The black square (8 cells) is the printed 12.7 cm. Around the
 * white ring we draw one more white cell of card.
 */
#include "vision/tools/test_clip.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "apriltag.h"
#include "common/image_u8.h"
#include "tag36h11.h"
#include "vision/frame_source.h"
#include "vision/marker.h"

#define PI_F 3.14159265f

/* Grey levels of the print under our lighting (a camera never sees 0 or 255). */
#define INK 28.0f
#define PAPER 205.0f
/* Samples per pixel side when drawing the tag (4 x 4 = smooth edges, like a lens). */
#define SUPERSAMPLE 4
/* Noise added to every raw pixel: -NOISE_AMP .. +NOISE_AMP. */
#define NOISE_AMP 4
/* The tag grid is 10 cells; the black square is 8 of them. */
#define TAG_CELLS 10
#define BLACK_CELLS 8.0f
#define CARD_MARGIN_CELLS 1.0f
/* Shirt around the tag, in tag sides. */
#define SHIRT_WIDTH 3.2f
#define SHIRT_ABOVE 0.9f
#define SHIRT_BELOW 4.5f

float clip_tag_side_px(float distance_m)
{
    return FOCAL_PX * MARKER_TAG_SIZE_M / distance_m;
}

static uint32_t hash3(uint32_t x, uint32_t y, uint32_t seed)
{
    uint32_t h = x * 73856093u ^ y * 19349663u ^ seed * 83492791u;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    return h;
}

static uint8_t to_u8(float v)
{
    return (uint8_t)(v < 0.0f ? 0.0f : (v > 255.0f ? 255.0f : v + 0.5f));
}

/* Which colour channel the sensor records at (x, y): 0 = R, 1 = G, 2 = B. */
static int bayer_channel(int x, int y)
{
    if ((y & 1) == 0) {
        return (x & 1) == 0 ? 0 : 1;
    }
    return (x & 1) == 0 ? 1 : 2;
}

/* Sensor noise for one pixel: -NOISE_AMP .. +NOISE_AMP. */
static float noise(int x, int y, uint32_t seed)
{
    return (float)((int)(hash3((uint32_t)x, (uint32_t)y, seed) % (2 * NOISE_AMP + 1)) - NOISE_AMP);
}

/* The background (a grey wall with soft texture, and a darker floor) never
 * changes, so it is drawn once, with BG_VARIANTS different noise patterns
 * that the frames take turns using. */
#define BG_VARIANTS 4
static uint8_t s_background[BG_VARIANTS][FRAME_BYTES];
static int s_background_ready;

static void make_backgrounds(void)
{
    static float col_tex[FRAME_W];
    static float row_tex[FRAME_H];
    for (int x = 0; x < FRAME_W; x++) {
        col_tex[x] = 12.0f * sinf((float)x * 0.031f) + 6.0f * sinf((float)x * 0.173f + 1.0f);
    }
    for (int y = 0; y < FRAME_H; y++) {
        row_tex[y] = 10.0f * cosf((float)y * 0.027f) + 5.0f * sinf((float)y * 0.119f);
    }
    const int floor_y = FRAME_H * 72 / 100;
    for (int k = 0; k < BG_VARIANTS; k++) {
        for (int y = 0; y < FRAME_H; y++) {
            for (int x = 0; x < FRAME_W; x++) {
                float v = (y < floor_y) ? 140.0f + col_tex[x] + row_tex[y]
                                        : 95.0f + 0.5f * col_tex[x] - 0.03f * (float)(y - floor_y);
                /* Slightly warm light: a little less blue. */
                if (bayer_channel(x, y) == 2) {
                    v *= 0.92f;
                }
                s_background[k][(size_t)y * FRAME_W + x] = to_u8(v + noise(x, y, (uint32_t)k + 1000u));
            }
        }
    }
    s_background_ready = 1;
}

typedef struct {
    float cx, cy; /* centre in pixels */
    float side;   /* black square side in pixels */
    float cos_a, sin_a;
} placed_tag_t;

static placed_tag_t place(const clip_tag_t *t)
{
    placed_tag_t p;
    p.cx = (t->x + 1.0f) * 0.5f * (float)FRAME_W;
    p.cy = (1.0f - t->y) * 0.5f * (float)FRAME_H;
    p.side = clip_tag_side_px(t->distance_m);
    float a = t->angle_deg * PI_F / 180.0f;
    p.cos_a = cosf(a);
    p.sin_a = sinf(a);
    return p;
}

static int clamp_i(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static void draw_shirt(uint8_t *raw, const clip_tag_t *t, uint32_t seed)
{
    placed_tag_t p = place(t);
    int x0 = clamp_i((int)(p.cx - 0.5f * SHIRT_WIDTH * p.side), 0, FRAME_W);
    int x1 = clamp_i((int)(p.cx + 0.5f * SHIRT_WIDTH * p.side), 0, FRAME_W);
    int y0 = clamp_i((int)(p.cy - SHIRT_ABOVE * p.side), 0, FRAME_H);
    int y1 = clamp_i((int)(p.cy + SHIRT_BELOW * p.side), 0, FRAME_H);
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            /* A gentle fold shading so the shirt is not perfectly flat. */
            float shade = 0.9f + 0.1f * sinf((float)x * 0.05f);
            raw[(size_t)y * FRAME_W + x] =
                to_u8((float)t->shirt[bayer_channel(x, y)] * shade + noise(x, y, seed));
        }
    }
}

/* The tag (and its card) in grey levels; grid is TAG_CELLS x TAG_CELLS from apriltag_to_image. */
static void draw_tag(uint8_t *raw, const clip_tag_t *t, const image_u8_t *grid, uint32_t seed)
{
    placed_tag_t p = place(t);
    float cell = p.side / BLACK_CELLS;
    float half = (0.5f * TAG_CELLS + CARD_MARGIN_CELLS) * cell; /* half the card's side */
    float reach = half * (fabsf(p.cos_a) + fabsf(p.sin_a));    /* half the rotated card's box */
    int x0 = clamp_i((int)floorf(p.cx - reach) - 1, 0, FRAME_W);
    int x1 = clamp_i((int)ceilf(p.cx + reach) + 1, 0, FRAME_W);
    int y0 = clamp_i((int)floorf(p.cy - reach) - 1, 0, FRAME_H);
    int y1 = clamp_i((int)ceilf(p.cy + reach) + 1, 0, FRAME_H);

    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            float sum = 0.0f;
            int on_card = 0;
            for (int sy = 0; sy < SUPERSAMPLE; sy++) {
                for (int sx = 0; sx < SUPERSAMPLE; sx++) {
                    float dx = (float)x + ((float)sx + 0.5f) / SUPERSAMPLE - p.cx;
                    float dy = (float)y + ((float)sy + 0.5f) / SUPERSAMPLE - p.cy;
                    /* Into the tag's own frame (cells, 0..TAG_CELLS across the grid). */
                    float u = (p.cos_a * dx + p.sin_a * dy) / cell + 0.5f * TAG_CELLS;
                    float v = (-p.sin_a * dx + p.cos_a * dy) / cell + 0.5f * TAG_CELLS;
                    if (u < -CARD_MARGIN_CELLS || v < -CARD_MARGIN_CELLS ||
                        u >= TAG_CELLS + CARD_MARGIN_CELLS || v >= TAG_CELLS + CARD_MARGIN_CELLS) {
                        continue; /* off the card: leave the shirt showing */
                    }
                    on_card++;
                    float level = PAPER;
                    if (u >= 0.0f && v >= 0.0f && u < TAG_CELLS && v < TAG_CELLS) {
                        uint8_t c = grid->buf[(int)v * grid->stride + (int)u];
                        level = (c < 128) ? INK : PAPER;
                    }
                    sum += level;
                }
            }
            if (on_card == 0) {
                continue;
            }
            uint8_t *px = &raw[(size_t)y * FRAME_W + x];
            /* Blend with what is underneath for samples off the card's edge. */
            float under = (float)*px * (float)(SUPERSAMPLE * SUPERSAMPLE - on_card);
            float n = noise(x, y, seed) * (float)on_card; /* the shirt part has its own */
            *px = to_u8((sum + under + n) / (SUPERSAMPLE * SUPERSAMPLE));
        }
    }
}


int clip_render(uint8_t *raw, const clip_scene_t *scene, uint32_t seed)
{
    if (!s_background_ready) {
        make_backgrounds();
    }
    memcpy(raw, s_background[seed % BG_VARIANTS], FRAME_BYTES);
    if (scene->count > 0) {
        apriltag_family_t *fam = tag36h11_create();
        if (fam == NULL) {
            return -1;
        }
        /* Shirts first, so a tag is never hidden by the other person's shirt. */
        for (int i = 0; i < scene->count && i < CLIP_MAX_TAGS; i++) {
            draw_shirt(raw, &scene->tag[i], seed);
        }
        for (int i = 0; i < scene->count && i < CLIP_MAX_TAGS; i++) {
            const clip_tag_t *t = &scene->tag[i];
            if (t->tag_id < 0 || (uint32_t)t->tag_id >= fam->ncodes || t->distance_m <= 0.0f) {
                tag36h11_destroy(fam);
                return -1;
            }
            image_u8_t *grid = apriltag_to_image(fam, (uint32_t)t->tag_id);
            draw_tag(raw, t, grid, seed);
            image_u8_destroy(grid);
        }
        tag36h11_destroy(fam);
    }
    return 0;
}

/* ---- Scripts --------------------------------------------------------------- */

static const char *const SCRIPT_NAMES[CLIP_SCRIPT_COUNT] = {
    "approach", "sweep", "hide", "rotate", "two",
};

/* Distances of the "approach" script, one per frame (0 = nobody there). */
static const float APPROACH_M[] = {
    0.0f, 0.0f, 0.0f,                                             /* nobody there */
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.25f, 1.5f, 1.75f,             /* 1.0 m, then away */
    2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.25f, 2.5f, 2.75f, /* 2.0 m, then away */
    3.0f, 3.0f, 3.0f, 3.0f, 3.0f, 3.0f, 3.0f,                     /* 3.0 m */
    2.5f, 2.0f,                                                   /* coming closer */
    1.5f, 1.5f, 1.5f, 1.5f, 1.5f, 1.5f, 1.5f, 1.5f, 1.5f,         /* 1.5 m */
};
#define APPROACH_FRAMES ((int)(sizeof APPROACH_M / sizeof APPROACH_M[0]))

#define SWEEP_FRAMES 25
#define HIDE_FRAMES 28
#define ROTATE_FRAMES 12
#define TWO_FRAMES 27

const char *clip_script_name(int script)
{
    return (script >= 0 && script < CLIP_SCRIPT_COUNT) ? SCRIPT_NAMES[script] : NULL;
}

int clip_script_find(const char *name)
{
    for (int i = 0; i < CLIP_SCRIPT_COUNT; i++) {
        if (strcmp(name, SCRIPT_NAMES[i]) == 0) {
            return i;
        }
    }
    return -1;
}

int clip_script_frames(int script)
{
    switch (script) {
    case CLIP_APPROACH: return APPROACH_FRAMES;
    case CLIP_SWEEP: return SWEEP_FRAMES;
    case CLIP_HIDE: return HIDE_FRAMES;
    case CLIP_ROTATE: return ROTATE_FRAMES;
    case CLIP_TWO: return TWO_FRAMES;
    default: return 0;
    }
}

static clip_tag_t person(int tag_id, float distance_m, float x, float y, uint8_t r, uint8_t g,
                         uint8_t b)
{
    clip_tag_t t = { .tag_id = tag_id, .distance_m = distance_m, .x = x, .y = y,
                     .angle_deg = 0.0f, .shirt = { r, g, b } };
    return t;
}

static float lerp(float a, float b, float t)
{
    return a + (b - a) * t;
}

void clip_script_scene(int script, int frame, clip_scene_t *scene)
{
    memset(scene, 0, sizeof *scene);
    clip_tag_t grey = person(0, 2.0f, 0.0f, 0.0f, 70, 90, 110); /* blue-grey shirt */

    switch (script) {
    case CLIP_APPROACH:
        if (frame >= 0 && frame < APPROACH_FRAMES && APPROACH_M[frame] > 0.0f) {
            grey.distance_m = APPROACH_M[frame];
            scene->tag[scene->count++] = grey;
        }
        break;

    case CLIP_SWEEP: {
        /* 1.5 m (tag 129 px). Frame 0 centred; 1-6 to the left and up; 7 still;
         * 8-19 to the right and down; 20 still; 21-23 fast jumps left (192 px a
         * frame, more than the tag's width); 24 still. */
        float x, y;
        if (frame <= 6) {
            x = lerp(0.0f, -0.25f, (float)frame / 6.0f);
            y = lerp(0.0f, 0.15f, (float)frame / 6.0f);
        } else if (frame == 7) {
            x = -0.25f;
            y = 0.15f;
        } else if (frame <= 19) {
            x = lerp(-0.25f, 0.25f, (float)(frame - 7) / 12.0f);
            y = lerp(0.15f, -0.15f, (float)(frame - 7) / 12.0f);
        } else {
            int jumps = (frame <= 20) ? 0 : (frame <= 23 ? frame - 20 : 3);
            x = 0.25f - 0.2f * (float)jumps;
            y = -0.15f;
        }
        grey.distance_m = 1.5f;
        grey.x = x;
        grey.y = y;
        scene->tag[scene->count++] = grey;
        break;
    }

    case CLIP_HIDE:
        /* 2.0 m: 0-3 seen; 4-7 hidden; 8-10 seen; 11-22 hidden (longer than the
         * tracker remembers); 23-27 seen somewhere else, closer (1.5 m). */
        if (frame <= 3 || (frame >= 8 && frame <= 10)) {
            scene->tag[scene->count++] = grey;
        } else if (frame >= 23) {
            grey.x = 0.3f;
            grey.y = 0.1f;
            grey.distance_m = 1.5f;
            scene->tag[scene->count++] = grey;
        }
        break;

    case CLIP_ROTATE:
        grey.x = -0.2f;
        grey.y = 0.1f;
        grey.angle_deg = (frame >= 4) ? 45.0f : 0.0f;
        scene->tag[scene->count++] = grey;
        break;

    case CLIP_TWO:
        /* Left: tag 0, red shirt, 1.5 m (the bigger one). Right: tag 1, blue shirt,
         * 2.0 m; hidden in frames 8-19, then back as tag 7 (as if the detector
         * could not tell who it is, so only Re-ID can). */
        scene->tag[scene->count++] = person(0, 1.5f, -0.4f, 0.0f, 190, 40, 40);
        if (frame < 8) {
            scene->tag[scene->count++] = person(1, 2.0f, 0.4f, 0.05f, 40, 60, 190);
        } else if (frame >= 20) {
            scene->tag[scene->count++] = person(7, 2.0f, 0.4f, 0.05f, 40, 60, 190);
        }
        break;

    default:
        break;
    }
}

int clip_write(const char *path, const clip_scene_t *scenes, int frames)
{
    FILE *f = fopen(path, "wb");
    uint8_t *raw = malloc(FRAME_BYTES);
    int rc = 0;
    if (f == NULL || raw == NULL) {
        fprintf(stderr, "clip: cannot write %s\n", path);
        rc = -1;
    }
    for (int i = 0; rc == 0 && i < frames; i++) {
        if (clip_render(raw, &scenes[i], (uint32_t)i + 1) != 0) {
            fprintf(stderr, "clip: bad tag in frame %d\n", i);
            rc = -1;
        } else if (fwrite(raw, 1, FRAME_BYTES, f) != FRAME_BYTES) {
            fprintf(stderr, "clip: write to %s failed\n", path);
            rc = -1;
        }
    }
    free(raw);
    if (f != NULL && fclose(f) != 0) {
        rc = -1;
    }
    return rc;
}

int clip_write_script(const char *path, int script)
{
    int frames = clip_script_frames(script);
    if (frames <= 0) {
        return -1;
    }
    clip_scene_t *scenes = malloc(sizeof(clip_scene_t) * (size_t)frames);
    if (scenes == NULL) {
        return -1;
    }
    for (int i = 0; i < frames; i++) {
        clip_script_scene(script, i, &scenes[i]);
    }
    int rc = clip_write(path, scenes, frames);
    free(scenes);
    return rc;
}

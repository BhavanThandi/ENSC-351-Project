/*
 * make_test_clip - write a synthetic raw camera clip (for VISION_RAW_FILE).
 *
 *   make_test_clip <script> <out.raw>
 *       script: approach, sweep, hide, rotate, two (see test_clip.h)
 *   make_test_clip still <out.raw> <distance_m> [x] [y] [angle_deg] [frames] [tag_id]
 *       one tag standing still; x, y are -1..1 like offset_x / offset_y
 *
 * Frames are raw 8-bit RGGB 1920x1080, 2 MB each, like a v4l2-ctl recording.
 * Play one with  VISION_RAW_FILE=out.raw ./vision_demo 10
 * or check it with  ./marker_check out.raw <distance_m> 4
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vision/tools/test_clip.h"

static int usage(const char *prog)
{
    fprintf(stderr,
            "usage: %s <script> <out.raw>\n"
            "       %s still <out.raw> <distance_m> [x] [y] [angle_deg] [frames] [tag_id]\n"
            "scripts:",
            prog, prog);
    for (int i = 0; i < CLIP_SCRIPT_COUNT; i++) {
        fprintf(stderr, " %s", clip_script_name(i));
    }
    fprintf(stderr, "\n");
    return 2;
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        return usage(argv[0]);
    }
    const char *out = argv[2];

    if (strcmp(argv[1], "still") == 0) {
        if (argc < 4) {
            return usage(argv[0]);
        }
        clip_tag_t t = {
            .tag_id = (argc > 8) ? atoi(argv[8]) : 0,
            .distance_m = (float)atof(argv[3]),
            .x = (argc > 4) ? (float)atof(argv[4]) : 0.0f,
            .y = (argc > 5) ? (float)atof(argv[5]) : 0.0f,
            .angle_deg = (argc > 6) ? (float)atof(argv[6]) : 0.0f,
            .shirt = { 70, 90, 110 },
        };
        int frames = (argc > 7) ? atoi(argv[7]) : 15;
        if (t.distance_m <= 0.0f || frames <= 0) {
            return usage(argv[0]);
        }
        clip_scene_t *scenes = calloc((size_t)frames, sizeof *scenes);
        if (scenes == NULL) {
            return 1;
        }
        for (int i = 0; i < frames; i++) {
            scenes[i].count = 1;
            scenes[i].tag[0] = t;
        }
        int rc = clip_write(out, scenes, frames);
        free(scenes);
        if (rc == 0) {
            printf("wrote %d frames to %s (tag %d at %.2f m, black square %.1f px)\n", frames, out,
                   t.tag_id, (double)t.distance_m, (double)clip_tag_side_px(t.distance_m));
        }
        return rc == 0 ? 0 : 1;
    }

    int script = clip_script_find(argv[1]);
    if (script < 0) {
        return usage(argv[0]);
    }
    if (clip_write_script(out, script) != 0) {
        return 1;
    }
    printf("wrote %d frames of \"%s\" to %s\n", clip_script_frames(script), argv[1], out);
    return 0;
}

/*
 * marker_check - run the AprilTag detector over a raw camera recording.
 *
 *   marker_check <file.raw> [known_distance_m] [quad_decimate]
 *
 * The file is raw 8-bit RGGB 1920x1080 frames, as recorded with v4l2-ctl.
 * For each frame it prints the tags found, the steering offsets and the
 * distance with the current FOCAL_PX (frame_source.h). If you give the real
 * distance the tag was at, it also works out the camera's focal length in
 * pixels (the calibration number).
 */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "vision/bayer.h"
#include "vision/frame_source.h"
#include "vision/geometry.h"
#include "vision/marker.h"

#define MAX_HITS 8

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s file.raw [known_distance_m] [quad_decimate]\n", argv[0]);
        return 2;
    }
    float known_m = (argc > 2) ? (float)atof(argv[2]) : 0.0f;
    float decimate = (argc > 3) ? (float)atof(argv[3]) : 2.0f;

    FILE *f = fopen(argv[1], "rb");
    if (f == NULL) {
        perror(argv[1]);
        return 1;
    }
    size_t n_px = (size_t)FRAME_W * FRAME_H;
    uint8_t *raw = malloc(n_px);
    uint8_t *gray = malloc(n_px);
    marker_detector_t *det = marker_create(decimate);
    if (raw == NULL || gray == NULL || det == NULL) {
        fprintf(stderr, "out of memory or detector failed\n");
        return 1;
    }

    int frames = 0, frames_with_tag = 0;
    double total_ms = 0.0, focal_sum = 0.0;
    int focal_n = 0;

    while (fread(raw, 1, n_px, f) == n_px) {
        double t0 = now_ms();
        bayer_rggb8_to_gray(raw, FRAME_W, FRAME_H, gray);
        marker_hit_t hits[MAX_HITS];
        int n = marker_detect(det, gray, FRAME_W, FRAME_H, hits, MAX_HITS);
        total_ms += now_ms() - t0;

        if (n > 0) {
            frames_with_tag++;
        }
        for (int i = 0; i < n; i++) {
            const person_box_t *b = &hits[i].box;
            float side = hits[i].side_px;
            float dist = geom_distance_m(FOCAL_PX, MARKER_TAG_SIZE_M, side / FRAME_H, FRAME_H);
            printf("frame %3d: tag %d  margin %5.1f  offset_x %+.2f  offset_y %+.2f  "
                   "side %.1f px  dist %.3f m\n",
                   frames, (int)hits[i].tag_id, hits[i].margin, geom_offset_x(b),
                   geom_offset_y(b), side, dist);
            if (known_m > 0.0f) {
                focal_sum += geom_focal_px(side / FRAME_H, FRAME_H, known_m, MARKER_TAG_SIZE_M);
                focal_n++;
            }
        }
        frames++;
    }

    printf("\n%d frames, tag seen in %d, average %.1f ms per frame\n", frames,
           frames_with_tag, frames ? total_ms / frames : 0.0);
    if (focal_n > 0) {
        printf("focal length estimate at %.2f m: %.0f px (average of %d detections)\n",
               known_m, focal_sum / focal_n, focal_n);
    }

    marker_destroy(det);
    free(raw);
    free(gray);
    fclose(f);
    return 0;
}

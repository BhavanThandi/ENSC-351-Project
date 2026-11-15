/*
 * Colour-histogram object tracker (ISO C11).
 *
 * This program reads width*height RGB24 frames from standard input, tracks a
 * first-frame rectangular target by comparing HSV colour histograms, draws an
 * overlay, and writes RGB24 frames to standard output. FFmpeg does the actual
 * MP4 decoding/encoding in run.sh.
 *
 * Example stand-alone pipeline (a launcher script is also included):
 *   ffmpeg -i clip.mp4 -f rawvideo -pix_fmt rgb24 - | \
 *     ./hist_tracker 640 360 100 100 60 60 | \
 *     ffmpeg -f rawvideo -pix_fmt rgb24 -s 640x360 -r 30 -i - output.mp4
 */

#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HUE_BINS 16
#define SAT_BINS 4
#define GRAY_BINS 4
#define BINS (HUE_BINS * SAT_BINS + GRAY_BINS)

typedef struct { int x, y, w, h; } Rect;
typedef struct { float v[BINS]; } Histogram;
typedef struct { Rect r; double similarity; double objective; } Match;

static int min_int(int a, int b) { return a < b ? a : b; }
static int max_int(int a, int b) { return a > b ? a : b; }

static int parse_int(const char *text, int *value) {
    char *end;
    long n;
    errno = 0;
    n = strtol(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' || n < -2147483647L || n > 2147483647L)
        return 0;
    *value = (int)n;
    return 1;
}

static int parse_double(const char *text, double *value) {
    char *end;
    errno = 0;
    *value = strtod(text, &end);
    return errno == 0 && end != text && *end == '\0' && isfinite(*value);
}

/* Convert one RGB pixel to a histogram bin. Colours are grouped by hue and
 * saturation. Very dark/grey pixels use brightness bins instead, so that
 * grayscale targets are supported too. This is fixed-point for speed. */
static int colour_bin(const unsigned char *rgb) {
    int r = rgb[0], g = rgb[1], b = rgb[2];
    int hi = max_int(r, max_int(g, b));
    int lo = min_int(r, min_int(g, b));
    int delta = hi - lo;
    int saturation = hi ? (255 * delta) / hi : 0;
    int hue;

    if (saturation < 30 || hi < 32)
        return HUE_BINS * SAT_BINS + min_int(3, hi / 64);

    /* Fixed-point hue in [0, 6*256): red=0, green=512, blue=1024. */
    if (hi == r)
        hue = (256 * (g - b)) / delta;
    else if (hi == g)
        hue = 512 + (256 * (b - r)) / delta;
    else
        hue = 1024 + (256 * (r - g)) / delta;

    if (hue < 0) hue += 1536;
    if (hue >= 1536) hue -= 1536;
    return ((hue * HUE_BINS) / 1536) * SAT_BINS + min_int(3, saturation / 64);
}

/* Sample pixels inside a rectangle to create a normalized colour histogram.
 * Using a small sampling step makes local matching fast on laptop CPUs. */
static void make_histogram(const unsigned char *frame, int width, Rect r,
                           int sample_step, Histogram *hist) {
    int x, y;
    double count = 0.0;
    memset(hist, 0, sizeof(*hist));

    for (y = r.y; y < r.y + r.h; y += sample_step) {
        for (x = r.x; x < r.x + r.w; x += sample_step) {
            const unsigned char *p = frame + 3 * ((size_t)y * (size_t)width + (size_t)x);
            hist->v[colour_bin(p)] += 1.0f;
            count += 1.0;
        }
    }
    if (count > 0.0) {
        int bin;
        for (bin = 0; bin < BINS; ++bin)
            hist->v[bin] = (float)(hist->v[bin] / count);
    }
}

/* Bhattacharyya coefficient in [0,1]. 1 means identical distributions. */
static double histogram_similarity(const Histogram *a, const Histogram *b) {
    int i;
    double score = 0.0;
    for (i = 0; i < BINS; ++i)
        score += sqrt((double)a->v[i] * (double)b->v[i]);
    return score;
}

/* Evaluate a candidate at x,y. A small motion penalty prefers plausible
 * nearby matches when two objects have similar colours. */
static void consider(const unsigned char *frame, int width, Rect base, int x, int y,
                     const Histogram *target, int sample_step,
                     int previous_x, int previous_y, int motion_radius,
                     Match *best) {
    Histogram candidate;
    double dx = (double)x - previous_x;
    double dy = (double)y - previous_y;
    double distance = sqrt(dx * dx + dy * dy);
    double score, objective;
    Rect r = {x, y, base.w, base.h};

    make_histogram(frame, width, r, sample_step, &candidate);
    score = histogram_similarity(target, &candidate);
    objective = score - 0.035 * (distance / (double)max_int(1, motion_radius));
    if (objective > best->objective) {
        best->objective = objective;
        best->similarity = score;
        best->r = r;
    }
}

/* Local coarse-to-fine search around the previous result. On prolonged loss,
 * search the whole frame for recovery. The rectangle size stays fixed. */
static Match find_target(const unsigned char *frame, int width, int height,
                         Rect prev, const Histogram *target,
                         int radius, int lost_frames) {
    int global_search = lost_frames >= 4;
    int xlo = global_search ? 0 : max_int(0, prev.x - radius);
    int ylo = global_search ? 0 : max_int(0, prev.y - radius);
    int xhi = global_search ? width - prev.w : min_int(width - prev.w, prev.x + radius);
    int yhi = global_search ? height - prev.h : min_int(height - prev.h, prev.y + radius);
    int stride = global_search ? 16 : 8;
    int sample_step = max_int(1, min_int(prev.w, prev.h) / 30);
    int x, y;
    Match best = {prev, 0.0, -1.0};

    /* Search a grid and include the final boundary even if stride skips it. */
    for (y = ylo; y <= yhi; y += stride) {
        for (x = xlo; x <= xhi; x += stride)
            consider(frame, width, prev, x, y, target, sample_step,
                     prev.x, prev.y, radius, &best);
        if ((xhi - xlo) % stride != 0)
            consider(frame, width, prev, xhi, y, target, sample_step,
                     prev.x, prev.y, radius, &best);
    }
    if ((yhi - ylo) % stride != 0) {
        for (x = xlo; x <= xhi; x += stride)
            consider(frame, width, prev, x, yhi, target, sample_step,
                     prev.x, prev.y, radius, &best);
        consider(frame, width, prev, xhi, yhi, target, sample_step,
                 prev.x, prev.y, radius, &best);
    }

    /* Always try exact previous location; reduces jitter for static objects. */
    consider(frame, width, prev, prev.x, prev.y, target, sample_step,
             prev.x, prev.y, radius, &best);

    /* Pixel-accurate local refinement after coarse search. */
    {
        Rect coarse = best.r;
        int bxlo = max_int(0, coarse.x - stride);
        int bxhi = min_int(width - prev.w, coarse.x + stride);
        int bylo = max_int(0, coarse.y - stride);
        int byhi = min_int(height - prev.h, coarse.y + stride);
        for (y = bylo; y <= byhi; y += 2) {
            for (x = bxlo; x <= bxhi; x += 2)
                consider(frame, width, prev, x, y, target, sample_step,
                         prev.x, prev.y, radius, &best);
        }
    }
    return best;
}

static void put_pixel(unsigned char *frame, int width, int height,
                      int x, int y, unsigned char r, unsigned char g, unsigned char b) {
    if (x >= 0 && x < width && y >= 0 && y < height) {
        unsigned char *p = frame + 3 * ((size_t)y * (size_t)width + (size_t)x);
        p[0] = r; p[1] = g; p[2] = b;
    }
}

/* Green indicates a confident match; red shows the last position on loss. */
static void draw_overlay(unsigned char *frame, int width, int height,
                         Rect r, int matched) {
    int x, y, t;
    unsigned char red = matched ? 0 : 255;
    unsigned char green = matched ? 255 : 40;
    unsigned char blue = matched ? 50 : 40;
    int cx = r.x + r.w / 2, cy = r.y + r.h / 2;

    for (t = 0; t < 3; ++t) {
        for (x = r.x; x < r.x + r.w; ++x) {
            put_pixel(frame, width, height, x, r.y + t, red, green, blue);
            put_pixel(frame, width, height, x, r.y + r.h - 1 - t, red, green, blue);
        }
        for (y = r.y; y < r.y + r.h; ++y) {
            put_pixel(frame, width, height, r.x + t, y, red, green, blue);
            put_pixel(frame, width, height, r.x + r.w - 1 - t, y, red, green, blue);
        }
    }
    for (x = cx - 5; x <= cx + 5; ++x)
        put_pixel(frame, width, height, x, cy, red, green, blue);
    for (y = cy - 5; y <= cy + 5; ++y)
        put_pixel(frame, width, height, cx, y, red, green, blue);
}

static void usage(const char *program) {
    fprintf(stderr,
        "Usage: %s width height x y box_width box_height [search_radius] [min_score]\n"
        "Example: %s 640 360 120 90 65 65 120 0.72\n"
        "Reads RGB24 video frames on stdin; writes RGB24 video frames on stdout.\n",
        program, program);
}

int main(int argc, char **argv) {
    int width, height, radius = 120, frame_idx = 0, lost = 0;
    int ok;
    double threshold = 0.72;
    size_t bytes;
    unsigned char *frame;
    Rect box;
    Histogram target;
    int sample_step;

    if ((argc != 7 && argc != 8 && argc != 9) ||
        !parse_int(argv[1], &width) || !parse_int(argv[2], &height) ||
        !parse_int(argv[3], &box.x) || !parse_int(argv[4], &box.y) ||
        !parse_int(argv[5], &box.w) || !parse_int(argv[6], &box.h)) {
        usage(argv[0]);
        return 2;
    }
    if (argc >= 8 && !parse_int(argv[7], &radius)) { usage(argv[0]); return 2; }
    if (argc >= 9 && !parse_double(argv[8], &threshold)) { usage(argv[0]); return 2; }

    if (width < 16 || height < 16 || width > 7680 || height > 4320 ||
        box.w < 8 || box.h < 8 || box.x < 0 || box.y < 0 ||
        box.x > width - box.w || box.y > height - box.h ||
        radius < 1 || radius > max_int(width, height) ||
        threshold < 0.0 || threshold > 1.0) {
        fprintf(stderr, "Invalid video size, selection rectangle, search radius, or min_score.\n");
        return 2;
    }

    bytes = (size_t)width * (size_t)height * 3;
    frame = malloc(bytes);
    if (!frame) { perror("malloc"); return 1; }
    sample_step = max_int(1, min_int(box.w, box.h) / 30);

    while ((ok = fread(frame, 1, bytes, stdin) == bytes)) {
        if (frame_idx == 0) {
            /* Learn the reference histogram BEFORE drawing the first box. */
            make_histogram(frame, width, box, sample_step, &target);
            fprintf(stderr, "Reference target: x=%d y=%d w=%d h=%d; threshold %.2f\n",
                    box.x, box.y, box.w, box.h, threshold);
        } else {
            Match match = find_target(frame, width, height, box, &target, radius, lost);
            if (match.similarity >= threshold) {
                box = match.r;
                lost = 0;
            } else {
                lost++;
            }
            if (frame_idx % 20 == 0 || lost == 1)
                fprintf(stderr, "frame=%d match=%.3f x=%d y=%d %s\n",
                        frame_idx, match.similarity, box.x, box.y,
                        lost ? "LOST" : "OK");
        }
        draw_overlay(frame, width, height, box, lost == 0);
        if (fwrite(frame, 1, bytes, stdout) != bytes) {
            fprintf(stderr, "Error writing output frames.\n");
            free(frame);
            return 1;
        }
        frame_idx++;
    }

    if (ferror(stdin)) {
        fprintf(stderr, "Error reading input frames.\n");
        free(frame);
        return 1;
    }
    if (!feof(stdin)) {
        fprintf(stderr, "Warning: incomplete final frame ignored.\n");
    }
    fprintf(stderr, "Finished: %d video frames processed.\n", frame_idx);
    free(frame);
    return frame_idx > 0 ? 0 : 1;
}

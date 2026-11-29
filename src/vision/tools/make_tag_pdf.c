/*
 * make_tag_pdf - printable tag36h11 AprilTags, one per US Letter page, at the size
 * Vision expects (MARKER_TAG_SIZE_M: the black square is 12.7 cm = 5 in).
 *
 *   make_tag_pdf tags.pdf 0 1 2 3
 *
 * The page is drawn as vector squares, so it prints sharp at any printer resolution.
 * Print at 100 % ("Actual size", not "Fit to page") and measure the black square.
 * Around the tag's own white border there is one more cell (1.6 cm) of white, as
 * src/vision/README.md asks; the dashed line is where to cut.
 *
 * Every tag is checked first: its pattern comes from the AprilTag library itself
 * and is run through the detector, which must read back the same ID.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "apriltag.h"
#include "tag36h11.h"
#include "vision/marker.h"

#define PT_PER_M (72.0 / 0.0254)
#define PAGE_W 612.0 /* US Letter, points */
#define PAGE_H 792.0
#define MAX_TAGS 64

/* Detect the tag in a clean rendering of `grid` (n x n cells plus one white cell
 * around); returns 0 if exactly that ID comes back with no bit errors. */
static int self_check(apriltag_family_t *tf, const image_u8_t *grid, int id)
{
    const int px = 20, n = grid->width + 2;
    image_u8_t *im = image_u8_create(n * px, n * px);
    for (int y = 0; y < im->height; y++) {
        for (int x = 0; x < im->width; x++) {
            int cx = x / px - 1, cy = y / px - 1;
            int inside = cx >= 0 && cy >= 0 && cx < grid->width && cy < grid->height;
            im->buf[y * im->stride + x] = inside ? grid->buf[cy * grid->stride + cx] : 255;
        }
    }
    apriltag_detector_t *td = apriltag_detector_create();
    apriltag_detector_add_family(td, tf);
    td->quad_decimate = 1.0f;
    td->nthreads = 1;
    zarray_t *dets = apriltag_detector_detect(td, im);
    int ok = 0;
    if (zarray_size(dets) == 1) {
        apriltag_detection_t *det;
        zarray_get(dets, 0, &det);
        ok = det->id == id && det->hamming == 0;
    }
    apriltag_detections_destroy(dets);
    apriltag_detector_destroy(td);
    image_u8_destroy(im);
    return ok ? 0 : -1;
}

/* Growable text buffer for one page's drawing commands. */
typedef struct {
    char *s;
    size_t len, cap;
} buf_t;

__attribute__((format(printf, 2, 3)))
static void bprintf(buf_t *b, const char *fmt, ...)
{
    for (;;) {
        va_list ap;
        va_start(ap, fmt);
        int n = vsnprintf(b->s + b->len, b->cap - b->len, fmt, ap);
        va_end(ap);
        if (n >= 0 && (size_t)n < b->cap - b->len) {
            b->len += (size_t)n;
            return;
        }
        b->cap = b->cap ? b->cap * 2 : 4096;
        b->s = realloc(b->s, b->cap);
        if (b->s == NULL) {
            fprintf(stderr, "out of memory\n");
            exit(1);
        }
    }
}

/* Page content: the tag (black cells, merged into runs per row), the cut line, labels. */
static void draw_page(buf_t *b, const image_u8_t *grid, int id)
{
    /* The black square is the tag's grid minus its white border: width_at_border cells. */
    const int black_cells = 8; /* tag36h11: 10 x 10 grid, 1-cell white border */
    const double cell = MARKER_TAG_SIZE_M * PT_PER_M / black_cells;
    const int total = grid->width + 2; /* + the extra white cell all round */
    const double side = total * cell;
    const double x0 = (PAGE_W - side) / 2.0;
    const double y_top = PAGE_H - 120.0;

    bprintf(b, "0 g\n");
    for (int r = 0; r < grid->height; r++) {
        for (int c = 0; c < grid->width;) {
            if (grid->buf[r * grid->stride + c] != 0) {
                c++;
                continue;
            }
            int c1 = c;
            while (c1 < grid->width && grid->buf[r * grid->stride + c1] == 0) {
                c1++;
            }
            double x = x0 + (c + 1) * cell;
            double y = y_top - (r + 2) * cell; /* PDF y grows upwards */
            /* overlap rows by a hair so no white seams show between them */
            bprintf(b, "%.3f %.3f %.3f %.3f re f\n", x, y - 0.01, (c1 - c) * cell, cell + 0.02);
            c = c1;
        }
    }
    /* cut line */
    bprintf(b, "0.6 G 0.5 w [4 4] 0 d %.3f %.3f %.3f %.3f re S [] 0 d\n", x0, y_top - side, side, side);
    /* labels */
    bprintf(b, "BT /F1 20 Tf %.1f %.1f Td (tag36h11   ID %d) Tj ET\n", x0, y_top + 30.0, id);
    bprintf(b, "BT /F1 10 Tf %.1f %.1f Td (Print at 100%% / Actual size. The BLACK square must measure %.1f cm (%.1f in).) Tj ET\n",
            x0, y_top - side - 24.0, MARKER_TAG_SIZE_M * 100.0, MARKER_TAG_SIZE_M / 0.0254);
    bprintf(b, "BT /F1 10 Tf %.1f %.1f Td (Cut on the dashed line, keeping all the white. Mount flat on stiff card. One ID per person.) Tj ET\n",
            x0, y_top - side - 38.0);
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: %s out.pdf id [id ...]   (tag36h11, ids 0..586)\n", argv[0]);
        return 1;
    }
    int nids = argc - 2;
    if (nids > MAX_TAGS) {
        fprintf(stderr, "at most %d tags per file\n", MAX_TAGS);
        return 1;
    }
    apriltag_family_t *tf = tag36h11_create();
    buf_t pages[MAX_TAGS];
    int ids[MAX_TAGS];
    memset(pages, 0, sizeof(pages));
    for (int i = 0; i < nids; i++) {
        char *end;
        long id = strtol(argv[i + 2], &end, 10);
        if (*end != '\0' || id < 0 || id >= (long)tf->ncodes) {
            fprintf(stderr, "bad tag id '%s' (0..%u)\n", argv[i + 2], tf->ncodes - 1);
            return 1;
        }
        ids[i] = (int)id;
        image_u8_t *grid = apriltag_to_image(tf, (uint32_t)id);
        if (grid->width != 10 || self_check(tf, grid, ids[i]) != 0) {
            fprintf(stderr, "tag %d failed the detector self-check; not writing\n", ids[i]);
            return 1;
        }
        draw_page(&pages[i], grid, ids[i]);
        image_u8_destroy(grid);
    }

    FILE *f = fopen(argv[1], "wb");
    if (f == NULL) {
        perror(argv[1]);
        return 1;
    }
    /* objects: 1 catalog, 2 pages, 3 font, then per page: page, contents */
    long *off = calloc((size_t)(4 + 2 * nids), sizeof(long));
    int nobj = 3 + 2 * nids;
    fprintf(f, "%%PDF-1.4\n");
    off[1] = ftell(f);
    fprintf(f, "1 0 obj << /Type /Catalog /Pages 2 0 R >> endobj\n");
    off[2] = ftell(f);
    fprintf(f, "2 0 obj << /Type /Pages /Count %d /Kids [", nids);
    for (int i = 0; i < nids; i++) {
        fprintf(f, " %d 0 R", 4 + 2 * i);
    }
    fprintf(f, " ] >> endobj\n");
    off[3] = ftell(f);
    fprintf(f, "3 0 obj << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> endobj\n");
    for (int i = 0; i < nids; i++) {
        int p = 4 + 2 * i;
        off[p] = ftell(f);
        fprintf(f, "%d 0 obj << /Type /Page /Parent 2 0 R /MediaBox [0 0 %.0f %.0f] "
                   "/Resources << /Font << /F1 3 0 R >> >> /Contents %d 0 R >> endobj\n",
                p, PAGE_W, PAGE_H, p + 1);
        off[p + 1] = ftell(f);
        fprintf(f, "%d 0 obj << /Length %zu >> stream\n", p + 1, pages[i].len);
        fwrite(pages[i].s, 1, pages[i].len, f);
        fprintf(f, "\nendstream endobj\n");
        free(pages[i].s);
    }
    long xref = ftell(f);
    fprintf(f, "xref\n0 %d\n0000000000 65535 f \n", nobj + 1);
    for (int i = 1; i <= nobj; i++) {
        fprintf(f, "%010ld 00000 n \n", off[i]);
    }
    fprintf(f, "trailer << /Size %d /Root 1 0 R >>\nstartxref\n%ld\n%%%%EOF\n", nobj + 1, xref);
    fclose(f);
    free(off);
    tag36h11_destroy(tf);

    printf("wrote %s:", argv[1]);
    for (int i = 0; i < nids; i++) {
        printf(" %d", ids[i]);
    }
    printf(" (each passed the detector self-check)\n");
    return 0;
}

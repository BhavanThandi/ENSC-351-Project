/*
 * mjpeg_parser.c - see mjpeg_parser.h.
 */
#include "web/mjpeg_parser.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define HEADER_MAX 512 /* longest header block we are willing to wait for */

void mjpeg_parser_init(mjpeg_parser_t *p)
{
    *p = (mjpeg_parser_t){ 0 };
}

void mjpeg_parser_free(mjpeg_parser_t *p)
{
    free(p->buf);
    *p = (mjpeg_parser_t){ 0 };
}

void mjpeg_parser_reset(mjpeg_parser_t *p)
{
    p->len = 0;
}

static void consume(mjpeg_parser_t *p, size_t n)
{
    memmove(p->buf, p->buf + n, p->len - n);
    p->len -= n;
}

/* Drop bytes up to the next "--" boundary marker (or everything if none). */
static void resync(mjpeg_parser_t *p)
{
    p->resyncs++;
    for (size_t i = 1; i + 1 < p->len; i++) {
        if (p->buf[i] == '-' && p->buf[i + 1] == '-') {
            consume(p, i);
            return;
        }
    }
    /* keep a trailing '-' in case the marker is split across reads */
    size_t keep = (p->len > 0 && p->buf[p->len - 1] == '-') ? 1 : 0;
    consume(p, p->len - keep);
}

/* Find "\r\n\r\n" in the first n bytes; returns the offset just past it, or 0. */
static size_t find_header_end(const uint8_t *b, size_t n)
{
    for (size_t i = 0; i + 3 < n; i++) {
        if (b[i] == '\r' && b[i + 1] == '\n' && b[i + 2] == '\r' && b[i + 3] == '\n') {
            return i + 4;
        }
    }
    return 0;
}

/* Reads "Content-Length: N" out of the header text. Returns -1 if absent or silly. */
static long parse_content_length(mjpeg_parser_t *p, const char *hdr, size_t n)
{
    static const char key[] = "content-length:";
    for (size_t i = 0; i + sizeof(key) < n; i++) {
        if ((i == 0 || hdr[i - 1] == '\n') && strncasecmp(hdr + i, key, sizeof(key) - 1) == 0) {
            const char *num = hdr + i + sizeof(key) - 1;
            char *end = NULL;
            long v = strtol(num, &end, 10);
            if (v > MJPEG_MAX_FRAME_BYTES) {
                p->too_big++;
            }
            if (end == num || v <= 0 || v > MJPEG_MAX_FRAME_BYTES) {
                return -1;
            }
            return v;
        }
    }
    return -1;
}

int mjpeg_parser_feed(mjpeg_parser_t *p, const uint8_t *data, size_t len, mjpeg_frame_fn on_frame,
                      void *ctx)
{
    if (p->len + len > p->cap) {
        size_t cap = p->cap ? p->cap : 4096;
        while (cap < p->len + len) {
            cap *= 2;
        }
        uint8_t *nb = realloc(p->buf, cap);
        if (nb == NULL) {
            return -1;
        }
        p->buf = nb;
        p->cap = cap;
    }
    memcpy(p->buf + p->len, data, len);
    p->len += len;

    int frames = 0;
    for (;;) {
        /* multipart framing puts a CRLF after each part's body, before the next boundary */
        while (p->len >= 2 && p->buf[0] == '\r' && p->buf[1] == '\n') {
            consume(p, 2);
        }
        if (p->len < 2) {
            break; /* (a lone '\r' or '-' waits for its second byte) */
        }
        if (p->buf[0] != '-' || p->buf[1] != '-') {
            resync(p); /* not at a boundary marker: skip ahead */
            if (p->len < 2 || p->buf[0] != '-') {
                break;
            }
            continue;
        }
        size_t hdr_end = find_header_end(p->buf, p->len);
        if (hdr_end == 0) {
            if (p->len > HEADER_MAX) {
                resync(p); /* header never ended: corrupt */
                continue;
            }
            break; /* wait for more bytes */
        }
        long clen = parse_content_length(p, (const char *)p->buf, hdr_end);
        if (clen < 0) {
            resync(p);
            continue;
        }
        if (p->len < hdr_end + (size_t)clen) {
            break; /* frame not complete yet */
        }
        const uint8_t *jpeg = p->buf + hdr_end;
        if (clen >= 2 && jpeg[0] == 0xFF && jpeg[1] == 0xD8) { /* JPEG start-of-image marker */
            on_frame(jpeg, (size_t)clen, ctx);
            frames++;
        } else {
            p->resyncs++; /* body isn't a JPEG: drop it */
        }
        consume(p, hdr_end + (size_t)clen);
    }
    return frames;
}

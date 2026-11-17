/*
 * test_mjpeg_parser.c - the multipart/JPEG stream parser: whole frames, frames
 * split across arbitrary chunks, corrupt data, and recovery.
 */
#include <stdio.h>
#include <string.h>

#include "web/mjpeg_parser.h"
#include "test_util.h"

typedef struct {
    int frames;
    size_t last_len;
    unsigned char last_first, last_last;
} seen_t;

static void on_frame(const uint8_t *jpeg, size_t len, void *ctx)
{
    seen_t *s = ctx;
    s->frames++;
    s->last_len = len;
    s->last_first = jpeg[2];
    s->last_last = jpeg[len - 1];
}

/* Build one multipart part as GStreamer's multipartmux writes it, including the CRLF it puts
 * after the body; returns its size. */
static size_t make_part(unsigned char *out, size_t body_len, unsigned char fill)
{
    int h = sprintf((char *)out,
                    "--ThisRandomString\r\nContent-Type: image/jpeg\r\nContent-Length: %zu\r\n\r\n",
                    body_len);
    out[h] = 0xFF;
    out[h + 1] = 0xD8;
    memset(out + h + 2, fill, body_len - 2);
    out[h + body_len] = '\r';
    out[h + body_len + 1] = '\n';
    return (size_t)h + body_len + 2;
}

static void test_whole_frames(void)
{
    mjpeg_parser_t p;
    mjpeg_parser_init(&p);
    seen_t seen = { 0 };
    unsigned char buf[4096];
    size_t n = make_part(buf, 300, 0x11);
    n += make_part(buf + n, 500, 0x22);

    CHECK(mjpeg_parser_feed(&p, buf, n, on_frame, &seen) == 2);
    CHECK(seen.frames == 2);
    CHECK(seen.last_len == 500);
    CHECK(seen.last_first == 0x22);
    CHECK(p.resyncs == 0); /* a clean stream never needs to skip anything */
    mjpeg_parser_free(&p);
}

static void test_split_anywhere(void)
{
    unsigned char buf[4096];
    size_t n = make_part(buf, 777, 0x33);
    n += make_part(buf + n, 100, 0x44);

    /* every chunk size from 1 byte up must give the same two frames */
    for (size_t chunk = 1; chunk < 120; chunk += 7) {
        mjpeg_parser_t p;
        mjpeg_parser_init(&p);
        seen_t seen = { 0 };
        for (size_t off = 0; off < n; off += chunk) {
            size_t c = n - off < chunk ? n - off : chunk;
            CHECK(mjpeg_parser_feed(&p, buf + off, c, on_frame, &seen) >= 0);
        }
        CHECK(seen.frames == 2);
        CHECK(seen.last_len == 100);
        CHECK(seen.last_first == 0x44);
        CHECK(p.resyncs == 0); /* however the bytes were split, including inside the CRLF */
        mjpeg_parser_free(&p);
    }
}

static void test_corrupt_data(void)
{
    mjpeg_parser_t p;
    mjpeg_parser_init(&p);
    seen_t seen = { 0 };
    unsigned char buf[4096];

    /* garbage before the first boundary is skipped */
    const char junk[] = "garbage that is not a boundary";
    memcpy(buf, junk, sizeof(junk) - 1);
    size_t n = sizeof(junk) - 1;
    n += make_part(buf + n, 200, 0x55);
    CHECK(mjpeg_parser_feed(&p, buf, n, on_frame, &seen) == 1);
    CHECK(p.resyncs >= 1);

    /* a body that isn't a JPEG is dropped, the next good frame still arrives */
    const char bad[] = "--B\r\nContent-Length: 10\r\n\r\n0123456789";
    memcpy(buf, bad, sizeof(bad) - 1);
    n = sizeof(bad) - 1;
    n += make_part(buf + n, 64, 0x66);
    CHECK(mjpeg_parser_feed(&p, buf, n, on_frame, &seen) == 1);
    CHECK(seen.frames == 2);
    CHECK(seen.last_first == 0x66);

    /* absurd or missing Content-Length: skipped, not buffered forever */
    const char huge[] = "--B\r\nContent-Length: 999999999\r\n\r\n";
    memcpy(buf, huge, sizeof(huge) - 1);
    n = sizeof(huge) - 1;
    n += make_part(buf + n, 64, 0x77);
    CHECK(mjpeg_parser_feed(&p, buf, n, on_frame, &seen) == 1);
    CHECK(seen.last_first == 0x77);

    const char nolen[] = "--B\r\nContent-Type: image/jpeg\r\n\r\n";
    memcpy(buf, nolen, sizeof(nolen) - 1);
    n = sizeof(nolen) - 1;
    n += make_part(buf + n, 64, 0x88);
    CHECK(mjpeg_parser_feed(&p, buf, n, on_frame, &seen) == 1);
    CHECK(seen.last_first == 0x88);
    CHECK(p.len < 16); /* nothing piles up */

    /* a header that never ends can't grow the buffer without limit */
    unsigned char big[2000];
    memset(big, 'x', sizeof(big));
    big[0] = '-';
    big[1] = '-';
    CHECK(mjpeg_parser_feed(&p, big, sizeof(big), on_frame, &seen) >= 0);
    CHECK(p.len < 600);

    mjpeg_parser_free(&p);
}

static void test_size_limit(void)
{
    /* the limit is shared with Web's video buffer: exactly the limit passes, one byte more is dropped */
    static unsigned char big[MJPEG_MAX_FRAME_BYTES + 512];
    mjpeg_parser_t p;
    mjpeg_parser_init(&p);
    seen_t seen = { 0 };

    size_t n = make_part(big, MJPEG_MAX_FRAME_BYTES, 0x5A);
    CHECK(mjpeg_parser_feed(&p, big, n, on_frame, &seen) == 1);
    CHECK(seen.last_len == MJPEG_MAX_FRAME_BYTES);

    unsigned resyncs_before = p.resyncs;
    n = make_part(big, MJPEG_MAX_FRAME_BYTES + 1, 0x5B);
    CHECK(mjpeg_parser_feed(&p, big, n, on_frame, &seen) == 0); /* refused... */
    CHECK(p.resyncs > resyncs_before);                           /* ...and counted */
    CHECK(p.too_big == 1);                                       /* ...as too big, not as corruption */
    CHECK(p.len < 1024);                                         /* ...without buffering it all */

    n = make_part(big, 64, 0x5C); /* and the stream recovers */
    CHECK(mjpeg_parser_feed(&p, big, n, on_frame, &seen) == 1);
    CHECK(seen.last_first == 0x5C);
    mjpeg_parser_free(&p);
}

static void test_reset(void)
{
    mjpeg_parser_t p;
    mjpeg_parser_init(&p);
    seen_t seen = { 0 };
    unsigned char buf[1024];
    size_t n = make_part(buf, 300, 0x99);

    /* half a frame, then the connection drops and a new one starts from a boundary */
    CHECK(mjpeg_parser_feed(&p, buf, n / 2, on_frame, &seen) == 0);
    mjpeg_parser_reset(&p);
    CHECK(mjpeg_parser_feed(&p, buf, n, on_frame, &seen) == 1);
    CHECK(seen.frames == 1);
    mjpeg_parser_free(&p);
}

int main(void)
{
    test_whole_frames();
    test_split_anywhere();
    test_corrupt_data();
    test_size_limit();
    test_reset();
    printf("test_mjpeg_parser: all checks passed\n");
    return 0;
}

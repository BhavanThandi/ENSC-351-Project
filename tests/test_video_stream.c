/*
 * test_video_stream.c - the camera-stream reader against a small local TCP
 * server that speaks the GStreamer multipart format: frames arrive, a dropped
 * connection is re-established, and "not live" is reported when frames stop.
 *
 * The frames are synthetic (a JPEG start marker plus filler); this tests the
 * transport and reconnect logic, not the camera.
 */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "common/time_util.h"
#include "web/video_stream.h"
#include "test_util.h"

static int send_frame(int fd, size_t body_len, unsigned char fill)
{
    unsigned char buf[2048];
    int h = sprintf((char *)buf,
                    "--ThisRandomString\r\nContent-Type: image/jpeg\r\nContent-Length: %zu\r\n\r\n",
                    body_len);
    buf[h] = 0xFF;
    buf[h + 1] = 0xD8;
    memset(buf + h + 2, fill, body_len - 2);
    buf[h + body_len] = '\r'; /* GStreamer's multipartmux puts a CRLF after every body */
    buf[h + body_len + 1] = '\n';
    size_t total = (size_t)h + body_len + 2, off = 0;
    while (off < total) { /* in awkward chunks, like a real socket */
        size_t c = total - off < 37 ? total - off : 37;
        if (send(fd, buf + off, c, MSG_NOSIGNAL) < 0) {
            return -1;
        }
        off += c;
    }
    return 0;
}

static int wait_for_frame(uint32_t *seq, unsigned char *dst, size_t cap, int timeout_ms, size_t *len)
{
    for (int waited = 0; waited < timeout_ms; waited += 10) {
        *len = video_stream_get_latest(dst, cap, seq);
        if (*len > 0) {
            return 1;
        }
        time_sleep_ms(10);
    }
    return 0;
}

int main(void)
{
    int srv = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(srv >= 0);
    int one = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in addr = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    CHECK(bind(srv, (struct sockaddr *)&addr, sizeof(addr)) == 0);
    CHECK(listen(srv, 2) == 0);
    socklen_t alen = sizeof(addr);
    CHECK(getsockname(srv, (struct sockaddr *)&addr, &alen) == 0);
    int port = ntohs(addr.sin_port);

    unsigned char frame[4096];
    uint32_t seq = 0;
    size_t len = 0;

    /* nothing is serving yet: no frames, not live, but starting must not fail or hang */
    CHECK(!video_stream_is_live());
    CHECK(video_stream_start("127.0.0.1", port) == 0);

    /* connection 1 */
    int c1 = accept(srv, NULL, NULL);
    CHECK(c1 >= 0);
    CHECK(send_frame(c1, 300, 0xA1) == 0);
    CHECK(wait_for_frame(&seq, frame, sizeof(frame), 2000, &len));
    CHECK(len == 300 && frame[0] == 0xFF && frame[1] == 0xD8 && frame[2] == 0xA1);
    CHECK(video_stream_is_live());

    /* nothing new until another frame is sent */
    CHECK(video_stream_get_latest(frame, sizeof(frame), &seq) == 0);
    CHECK(video_stream_get_latest(frame, 10, &(uint32_t){ 0 }) == 0); /* too small: refused */
    CHECK(send_frame(c1, 500, 0xA2) == 0);
    CHECK(wait_for_frame(&seq, frame, sizeof(frame), 2000, &len));
    CHECK(len == 500 && frame[2] == 0xA2);
    CHECK(video_stream_connect_count() == 1);

    /* the pipeline dies: the reader reconnects by itself and picks up new frames */
    close(c1);
    int c2 = accept(srv, NULL, NULL);
    CHECK(c2 >= 0);
    CHECK(send_frame(c2, 200, 0xB1) == 0);
    CHECK(wait_for_frame(&seq, frame, sizeof(frame), 3000, &len));
    CHECK(len == 200 && frame[2] == 0xB1);
    CHECK(video_stream_connect_count() == 2);

    /* frames stop arriving on a still-open connection: no longer "live" */
    time_sleep_ms(1800);
    CHECK(!video_stream_is_live());

    close(c2);
    video_stream_stop();
    video_stream_stop(); /* twice is fine */
    close(srv);
    printf("test_video_stream: all checks passed\n");
    return 0;
}

/*
 * video_stream.c - see video_stream.h.
 */
#include "web/video_stream.h"

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "common/module_thread.h"
#include "common/time_util.h"
#include "web/mjpeg_parser.h"

#define CONNECT_TIMEOUT_MS 1000
#define RETRY_DELAY_MS 1000
#define RECV_POLL_MS 250
#define LIVE_TIMEOUT_NS 1500000000ull /* no frame for this long = not live */

static module_thread_t s_thread;
static char s_host[128];
static int s_port;

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static uint8_t *s_frame = NULL; /* newest JPEG, guarded by s_lock */
static size_t s_frame_len = 0;
static size_t s_frame_cap = 0;
static uint32_t s_frame_seq = 0;
static uint64_t s_frame_time_ns = 0;
static unsigned s_connects = 0;

static void store_frame(const uint8_t *jpeg, size_t len, void *ctx)
{
    (void)ctx;
    pthread_mutex_lock(&s_lock);
    if (len > s_frame_cap) {
        uint8_t *nb = realloc(s_frame, len);
        if (nb == NULL) {
            pthread_mutex_unlock(&s_lock);
            return;
        }
        s_frame = nb;
        s_frame_cap = len;
    }
    memcpy(s_frame, jpeg, len);
    s_frame_len = len;
    s_frame_seq++;
    s_frame_time_ns = time_now_ns();
    pthread_mutex_unlock(&s_lock);
}

/* Non-blocking connect with a timeout so stopping never waits long. Returns an fd or -1. */
static int connect_to(const char *host, int port)
{
    char service[16];
    snprintf(service, sizeof(service), "%d", port);

    struct addrinfo hints = { 0 };
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo *res = NULL;
    if (getaddrinfo(host, service, &hints, &res) != 0 || res == NULL) {
        return -1;
    }

    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) {
        freeaddrinfo(res);
        return -1;
    }
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd);
        freeaddrinfo(res);
        return -1;
    }
    int rc = connect(fd, res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);
    if (rc < 0 && errno == EINPROGRESS) {
        struct pollfd pfd = { .fd = fd, .events = POLLOUT };
        int pr = poll(&pfd, 1, CONNECT_TIMEOUT_MS);
        int err = 0;
        socklen_t elen = sizeof(err);
        if (pr <= 0 || getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) != 0 || err != 0) {
            close(fd);
            return -1;
        }
    } else if (rc < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void *stream_loop(void *arg)
{
    (void)arg;
    mjpeg_parser_t parser;
    mjpeg_parser_init(&parser);
    uint8_t chunk[16384];
    bool warned = false;

    while (module_thread_should_run(&s_thread)) {
        int fd = connect_to(s_host, s_port);
        if (fd < 0) {
            if (!warned) {
                fprintf(stderr, "[web] video: cannot reach %s:%d, retrying every %d ms\n", s_host,
                        s_port, RETRY_DELAY_MS);
                warned = true;
            }
            for (int waited = 0; waited < RETRY_DELAY_MS && module_thread_should_run(&s_thread);
                 waited += 100) {
                time_sleep_ms(100);
            }
            continue;
        }

        warned = false;
        mjpeg_parser_reset(&parser);
        parser.resyncs = 0;
        parser.too_big = 0;
        bool seen_frame = false;
        bool reported_too_big = false;
        bool reported_bad_data = false;
        pthread_mutex_lock(&s_lock);
        s_connects++;
        pthread_mutex_unlock(&s_lock);
        printf("[web] video: connected to %s:%d\n", s_host, s_port);

        while (module_thread_should_run(&s_thread)) {
            struct pollfd pfd = { .fd = fd, .events = POLLIN };
            int pr = poll(&pfd, 1, RECV_POLL_MS);
            if (pr < 0 && errno != EINTR) {
                break;
            }
            if (pr <= 0) {
                continue;
            }
            ssize_t n = recv(fd, chunk, sizeof(chunk), 0);
            if (n <= 0) {
                break; /* closed by the pipeline, or error */
            }
            int delivered = mjpeg_parser_feed(&parser, chunk, (size_t)n, store_frame, NULL);
            if (delivered < 0) {
                break;
            }
            if (delivered > 0 && !seen_frame) {
                seen_frame = true;
                parser.resyncs = 0; /* skipping ahead to the first frame boundary is normal, not corruption */
            }
            /* each problem is reported once per connection, not once per bad frame */
            if (parser.too_big > 0 && !reported_too_big) {
                reported_too_big = true;
                fprintf(stderr, "[web] video: a JPEG larger than %d bytes was dropped (the camera frames "
                        "are too big for the page; lower the resolution or quality)\n",
                        MJPEG_MAX_FRAME_BYTES);
            }
            if (seen_frame && parser.resyncs > 0 && !reported_bad_data) {
                reported_bad_data = true;
                fprintf(stderr, "[web] video: skipped corrupt data in the camera stream\n");
            }
        }
        close(fd);
        if (module_thread_should_run(&s_thread)) {
            printf("[web] video: connection lost, reconnecting\n");
        }
    }
    mjpeg_parser_free(&parser);
    return NULL;
}

int video_stream_start(const char *host, int port)
{
    const char *env_host = getenv("WEB_STREAM_HOST");
    const char *env_port = getenv("WEB_STREAM_PORT");

    snprintf(s_host, sizeof(s_host), "%s",
             env_host ? env_host : (host ? host : VIDEO_STREAM_DEFAULT_HOST));
    s_port = env_port ? atoi(env_port) : (port > 0 ? port : VIDEO_STREAM_DEFAULT_PORT);
    if (s_port <= 0 || s_port > 65535) {
        fprintf(stderr, "[web] video: bad port\n");
        return -1;
    }

    pthread_mutex_lock(&s_lock);
    s_frame_len = 0;
    s_frame_seq = 0;
    s_frame_time_ns = 0;
    s_connects = 0;
    pthread_mutex_unlock(&s_lock);
    return module_thread_start(&s_thread, "web-video", stream_loop, NULL, 0);
}

void video_stream_stop(void)
{
    module_thread_stop(&s_thread);
    pthread_mutex_lock(&s_lock);
    free(s_frame);
    s_frame = NULL;
    s_frame_len = s_frame_cap = 0;
    pthread_mutex_unlock(&s_lock);
}

size_t video_stream_get_latest(uint8_t *dst, size_t cap, uint32_t *seq)
{
    size_t n = 0;
    pthread_mutex_lock(&s_lock);
    if (s_frame_seq != *seq && s_frame_len > 0 && s_frame_len <= cap) {
        memcpy(dst, s_frame, s_frame_len);
        n = s_frame_len;
        *seq = s_frame_seq;
    }
    pthread_mutex_unlock(&s_lock);
    return n;
}

bool video_stream_is_live(void)
{
    pthread_mutex_lock(&s_lock);
    bool live = s_frame_time_ns != 0 && time_now_ns() - s_frame_time_ns < LIVE_TIMEOUT_NS;
    pthread_mutex_unlock(&s_lock);
    return live;
}

unsigned video_stream_connect_count(void)
{
    pthread_mutex_lock(&s_lock);
    unsigned c = s_connects;
    pthread_mutex_unlock(&s_lock);
    return c;
}

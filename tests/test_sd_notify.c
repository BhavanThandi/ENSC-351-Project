/*
 * test_sd_notify.c - sd_notify_send() delivers the message to the socket in
 * $NOTIFY_SOCKET (both a path and an abstract "@name"), and does nothing
 * without it.
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#include "common/sd_notify.h"
#include "test_util.h"

/* Bind a datagram socket at `name` (a path, or "@abstract"). */
static int listen_at(const char *name)
{
    int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    CHECK(fd >= 0);
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    size_t len = strlen(name);
    CHECK(len < sizeof(addr.sun_path));
    memcpy(addr.sun_path, name, len);
    if (name[0] == '@') {
        addr.sun_path[0] = '\0';
    } else {
        unlink(name);
    }
    CHECK(bind(fd, (struct sockaddr *)&addr, (socklen_t)(offsetof(struct sockaddr_un, sun_path) + len)) == 0);
    struct timeval tv = { .tv_sec = 1, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    return fd;
}

static void expect_message(int fd, const char *want)
{
    char buf[64] = { 0 };
    ssize_t n = recv(fd, buf, sizeof(buf) - 1, 0);
    CHECK(n == (ssize_t)strlen(want));
    CHECK(strcmp(buf, want) == 0);
}

int main(void)
{
    unsetenv("NOTIFY_SOCKET");
    CHECK(!sd_notify_available());
    CHECK(sd_notify_send("READY=1") == 0); /* not under systemd: quietly nothing */

    char path[64];
    snprintf(path, sizeof(path), "/tmp/test_sd_notify_%d", (int)getpid());
    int fd = listen_at(path);
    setenv("NOTIFY_SOCKET", path, 1);
    CHECK(sd_notify_available());
    CHECK(sd_notify_send("READY=1") == 0);
    expect_message(fd, "READY=1");
    CHECK(sd_notify_send("WATCHDOG=1") == 0);
    expect_message(fd, "WATCHDOG=1");
    close(fd);
    unlink(path);

    char abstract[64];
    snprintf(abstract, sizeof(abstract), "@test_sd_notify_%d", (int)getpid());
    fd = listen_at(abstract);
    setenv("NOTIFY_SOCKET", abstract, 1);
    CHECK(sd_notify_send("WATCHDOG=1") == 0);
    expect_message(fd, "WATCHDOG=1");
    close(fd);

    setenv("NOTIFY_SOCKET", "/tmp/nobody-listens-here", 1);
    CHECK(sd_notify_send("WATCHDOG=1") == -1); /* a send error is reported, not fatal */

    printf("test_sd_notify: all passed\n");
    return 0;
}

/*
 * sd_notify.c - the systemd notify protocol: one datagram on the unix socket
 * named by $NOTIFY_SOCKET ("@name" means the abstract namespace).
 */
#include "common/sd_notify.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

bool sd_notify_available(void)
{
    const char *path = getenv("NOTIFY_SOCKET");
    return path != NULL && (path[0] == '/' || path[0] == '@');
}

int sd_notify_send(const char *message)
{
    if (!sd_notify_available()) {
        return 0;
    }
    const char *path = getenv("NOTIFY_SOCKET");
    size_t path_len = strlen(path);

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (path_len >= sizeof(addr.sun_path)) {
        return -1;
    }
    memcpy(addr.sun_path, path, path_len);
    if (addr.sun_path[0] == '@') {
        addr.sun_path[0] = '\0'; /* abstract socket */
    }
    socklen_t addr_len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + path_len);

    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return -1;
    }
    ssize_t n = sendto(fd, message, strlen(message), MSG_NOSIGNAL, (struct sockaddr *)&addr, addr_len);
    close(fd);
    return n == (ssize_t)strlen(message) ? 0 : -1;
}

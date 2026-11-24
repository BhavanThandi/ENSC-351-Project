/*
 * controller_evdev.c - gamepad device discovery and the read loop
 */
#include "behaviour/controller_evdev.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define INPUT_DIR "/dev/input"
#define MAX_EVENT_DEVICES 256

void controller_reader_init(controller_reader_t *r, int fd, bool log_keys)
{
    r->fd = fd;
    r->buf_len = 0;
    r->log_keys = log_keys;
}

int controller_evdev_open(const char *path, controller_map_t *m, int swap_override,
                          bool require_gamepad, char *name, size_t name_len)
{
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        return -1;
    }

    unsigned long ev_bits[CONTROLLER_BIT_LONGS(EV_CNT)] = { 0 };
    unsigned long abs_bits[CONTROLLER_BIT_LONGS(ABS_CNT)] = { 0 };
    unsigned long key_bits[CONTROLLER_BIT_LONGS(KEY_CNT)] = { 0 };
    if (ioctl(fd, EVIOCGBIT(0, sizeof(ev_bits)), ev_bits) < 0 ||
        ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(abs_bits)), abs_bits) < 0 ||
        ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(key_bits)), key_bits) < 0) {
        close(fd);
        errno = ENOTTY; /* not an input device */
        return -1;
    }
    if (require_gamepad && !controller_map_is_gamepad(ev_bits, abs_bits, key_bits)) {
        close(fd);
        errno = ENOTTY;
        return -1;
    }

    if (name != NULL && name_len > 0) {
        int len = ioctl(fd, EVIOCGNAME(name_len - 1), name);
        if (len < 0) {
            snprintf(name, name_len, "unknown");
        } else {
            name[(size_t)len < name_len ? (size_t)len : name_len - 1] = '\0';
        }
    }

    struct input_id id = { 0 };
    if (ioctl(fd, EVIOCGID, &id) < 0) {
        id.vendor = 0; /* unknown: no automatic swap */
    }
    controller_map_init(m, controller_map_swap_for(id.vendor, swap_override));
    for (unsigned int code = 0; code < ABS_CNT; code++) {
        struct input_absinfo info;
        if (controller_map_test_bit(abs_bits, code) && ioctl(fd, EVIOCGABS(code), &info) == 0) {
            controller_map_set_axis(m, code, info.minimum, info.maximum, info.value);
        }
    }
    if (controller_evdev_resync(fd, m) != 0) {
        close(fd);
        errno = ENOTTY;
        return -1;
    }
    return fd;
}

static int compare_int(const void *a, const void *b)
{
    int x = *(const int *)a;
    int y = *(const int *)b;
    return (x > y) - (x < y);
}

int controller_evdev_find(controller_map_t *m, int swap_override, char *path, size_t path_len,
                          char *name, size_t name_len, int *denied)
{
    if (denied != NULL) {
        *denied = 0;
    }
    DIR *dir = opendir(INPUT_DIR);
    if (dir == NULL) {
        return -1;
    }

    /* event numbers, sorted so "first" means event0, event1, ... not readdir order */
    int numbers[MAX_EVENT_DEVICES];
    size_t count = 0;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL && count < MAX_EVENT_DEVICES) {
        char *end;
        if (strncmp(entry->d_name, "event", 5) != 0) {
            continue;
        }
        long n = strtol(entry->d_name + 5, &end, 10);
        if (end != entry->d_name + 5 && *end == '\0' && n >= 0 && n < 100000) {
            numbers[count++] = (int)n;
        }
    }
    closedir(dir);
    qsort(numbers, count, sizeof(numbers[0]), compare_int);

    for (size_t i = 0; i < count; i++) {
        snprintf(path, path_len, INPUT_DIR "/event%d", numbers[i]);
        int fd = controller_evdev_open(path, m, swap_override, true, name, name_len);
        if (fd >= 0) {
            return fd;
        }
        if ((errno == EACCES || errno == EPERM) && denied != NULL) {
            (*denied)++;
        }
    }
    return -1;
}

int controller_evdev_resync(int fd, controller_map_t *m)
{
    unsigned long key_bits[CONTROLLER_BIT_LONGS(KEY_CNT)] = { 0 };
    int32_t abs_values[ABS_CNT] = { 0 };

    if (ioctl(fd, EVIOCGKEY(sizeof(key_bits)), key_bits) < 0) {
        return -1;
    }
    for (unsigned int code = 0; code < ABS_CNT; code++) {
        struct input_absinfo info;
        if (!m->axis[code].present) {
            continue;
        }
        if (ioctl(fd, EVIOCGABS(code), &info) < 0) {
            return -1;
        }
        abs_values[code] = info.value;
    }
    controller_map_resync(m, key_bits, abs_values);
    return 0;
}

/* Returns 0, or -1 if the state couldn't be re-read after SYN_DROPPED. */
static int apply_event(controller_reader_t *r, controller_map_t *m, const struct input_event *ev)
{
    if (r->log_keys && ev->type == EV_KEY && ev->value != 2) {
        printf("[controller] key 0x%03x %s -> bits 0x%03x\n", (unsigned int)ev->code,
               ev->value ? "down" : "up",
               (unsigned int)controller_map_button_bit(ev->code, m->swap_north_west));
        fflush(stdout);
    }
    if (controller_map_apply(m, ev) == CONTROLLER_MAP_RESYNC) {
        /* the pre-drop state is stale; without a resync, don't trust the device */
        return controller_evdev_resync(r->fd, m);
    }
    return 0;
}

int controller_evdev_read(controller_reader_t *r, controller_map_t *m)
{
    const size_t ev_size = sizeof(struct input_event);

    for (;;) {
        ssize_t n = read(r->fd, r->buf + r->buf_len, sizeof(r->buf) - r->buf_len);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return 0; /* nothing more for now */
            }
            return -1; /* ENODEV: unplugged / Bluetooth dropped */
        }
        if (n == 0) {
            return -1; /* end of file */
        }

        r->buf_len += (size_t)n;
        size_t whole = r->buf_len / ev_size * ev_size;
        for (size_t off = 0; off < whole; off += ev_size) {
            struct input_event ev;
            memcpy(&ev, r->buf + off, ev_size);
            if (apply_event(r, m, &ev) != 0) {
                r->buf_len = 0;
                return -1;
            }
        }
        /* keep a partial event for next time */
        memmove(r->buf, r->buf + whole, r->buf_len - whole);
        r->buf_len -= whole;
    }
}

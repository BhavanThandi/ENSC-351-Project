#include "balance/hw/encoder.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/gpio.h>
#include <poll.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "common/module_thread.h"

#define ENCODER_RT_PRIORITY 85 /* above the balance loop: short bursts, must not fall behind */
#define EVENT_BATCH 64

typedef struct {
    int fd;            /* line request fd from the kernel */
    unsigned line_a, line_b;
    uint8_t state;     /* (A << 1) | B */
    atomic_int count;
} wheel_t;

static wheel_t s_wheels[2] = { { .fd = -1 }, { .fd = -1 } };
static atomic_uint s_errors;
static module_thread_t s_thread;

/*
 * Quadrature decoding table, indexed by (previous state << 2) | new state.
 * One direction steps 00 -> 01 -> 11 -> 10 -> 00 (+1 each); the other is -1.
 * E: both lines changed at once, so an edge was missed and direction is unknown.
 */
#define E 2
static const int8_t QDEC[16] = {
    0, +1, -1, E,
    -1, 0, E, +1,
    +1, E, 0, -1,
    E, -1, +1, 0,
};

static int request_lines(wheel_t *w, const encoder_pins_t *pins, const char *name)
{
    int chip = open(pins->chip_path, O_RDONLY);
    if (chip < 0) {
        fprintf(stderr, "[encoder] can't open %s: %s\n", pins->chip_path, strerror(errno));
        return -1;
    }

    struct gpio_v2_line_request req;
    memset(&req, 0, sizeof(req));
    req.offsets[0] = pins->line_a;
    req.offsets[1] = pins->line_b;
    req.num_lines = 2;
    snprintf(req.consumer, sizeof(req.consumer), "%s", name);
    // TODO(Bhavan): add GPIO_V2_LINE_FLAG_BIAS_PULL_UP if the encoder outputs are open-collector
    //               without pull-ups on the motor board.
    req.config.flags = GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_EDGE_RISING |
                       GPIO_V2_LINE_FLAG_EDGE_FALLING;
    req.event_buffer_size = 1024; /* the kernel's maximum: ~70 ms of edges at full speed */

    int rc = ioctl(chip, GPIO_V2_GET_LINE_IOCTL, &req);
    close(chip);
    if (rc < 0) {
        fprintf(stderr, "[encoder] can't request lines %u,%u on %s: %s\n", pins->line_a,
                pins->line_b, pins->chip_path, strerror(errno));
        return -1;
    }
    w->fd = req.fd;
    w->line_a = pins->line_a;
    w->line_b = pins->line_b;

    /* starting levels */
    struct gpio_v2_line_values values;
    memset(&values, 0, sizeof(values));
    values.mask = 0x3;
    if (ioctl(w->fd, GPIO_V2_LINE_GET_VALUES_IOCTL, &values) < 0) {
        fprintf(stderr, "[encoder] can't read %s levels: %s\n", name, strerror(errno));
        close(w->fd);
        w->fd = -1;
        return -1;
    }
    w->state = (uint8_t)(((values.bits & 1u) << 1) | ((values.bits >> 1) & 1u));
    atomic_store(&w->count, 0);
    return 0;
}

static void handle_events(wheel_t *w)
{
    struct gpio_v2_line_event events[EVENT_BATCH];
    ssize_t bytes = read(w->fd, events, sizeof(events));
    if (bytes <= 0) {
        return;
    }
    size_t n = (size_t)bytes / sizeof(events[0]);
    int delta = 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t level = (events[i].id == GPIO_V2_LINE_EVENT_RISING_EDGE) ? 1 : 0;
        uint8_t next = w->state;
        if (events[i].offset == w->line_a) {
            next = (uint8_t)((next & 0x1) | (level << 1));
        } else {
            next = (uint8_t)((next & 0x2) | level);
        }
        int8_t step = QDEC[(w->state << 2) | next];
        if (step == E) {
            atomic_fetch_add(&s_errors, 1u);
        } else {
            delta += step;
        }
        w->state = next;
    }
    atomic_fetch_add(&w->count, delta);
}

static void *encoder_loop(void *arg)
{
    (void)arg;
    struct pollfd fds[2] = {
        { .fd = s_wheels[0].fd, .events = POLLIN },
        { .fd = s_wheels[1].fd, .events = POLLIN },
    };
    while (module_thread_should_run(&s_thread)) {
        /* wake at least every 100 ms to notice a stop request */
        if (poll(fds, 2, 100) <= 0) {
            continue;
        }
        for (int i = 0; i < 2; i++) {
            if (fds[i].revents & POLLIN) {
                handle_events(&s_wheels[i]);
            }
        }
    }
    return NULL;
}

int encoders_open(const encoder_pins_t *left, const encoder_pins_t *right)
{
    s_wheels[0].fd = s_wheels[1].fd = -1;
    atomic_store(&s_errors, 0u);
    if (request_lines(&s_wheels[0], left, "balance-enc-left") != 0 ||
        request_lines(&s_wheels[1], right, "balance-enc-right") != 0) {
        encoders_close();
        return -1;
    }
    if (module_thread_start(&s_thread, "encoders", encoder_loop, NULL, ENCODER_RT_PRIORITY) != 0) {
        encoders_close();
        return -1;
    }
    return 0;
}

void encoders_read(int32_t *left, int32_t *right)
{
    *left = (int32_t)atomic_load(&s_wheels[0].count);
    *right = (int32_t)atomic_load(&s_wheels[1].count);
}

uint32_t encoders_errors(void)
{
    return atomic_load(&s_errors);
}

void encoders_close(void)
{
    module_thread_stop(&s_thread);
    for (int i = 0; i < 2; i++) {
        if (s_wheels[i].fd >= 0) {
            close(s_wheels[i].fd);
            s_wheels[i].fd = -1;
        }
    }
}

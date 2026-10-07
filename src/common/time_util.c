#include "common/time_util.h"

#include <errno.h>
#include <time.h>

static struct timespec ns_to_timespec(uint64_t ns)
{
    struct timespec ts;
    ts.tv_sec = (time_t)(ns / NS_PER_SEC);
    ts.tv_nsec = (long)(ns % NS_PER_SEC);
    return ts;
}

uint64_t time_now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * NS_PER_SEC + (uint64_t)ts.tv_nsec;
}

uint64_t time_now_ms(void)
{
    return time_now_ns() / NS_PER_MS;
}

void time_sleep_ms(uint32_t ms)
{
    struct timespec req = ns_to_timespec((uint64_t)ms * NS_PER_MS);
    struct timespec rem;
    /* nanosleep stops early if a signal (e.g. Ctrl+C) arrives; finish the remaining time */
    while (nanosleep(&req, &rem) == -1 && errno == EINTR) {
        req = rem;
    }
}

void periodic_timer_init(periodic_timer_t *timer, uint32_t rate_hz)
{
    if (rate_hz == 0) {
        rate_hz = 1;
    }
    timer->period_ns = NS_PER_SEC / rate_hz;
    timer->next_ns = time_now_ns();
}

bool periodic_timer_wait(periodic_timer_t *timer)
{
    timer->next_ns += timer->period_ns;

    uint64_t now = time_now_ns();
    if (timer->next_ns <= now) {
        timer->next_ns = now;
        return true;
    }

    struct timespec deadline = ns_to_timespec(timer->next_ns);
    /* clock_nanosleep returns the error code directly; retry if a signal woke us */
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &deadline, NULL) == EINTR) {
    }
    return false;
}

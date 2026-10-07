/*
 * time_util.h - monotonic time and fixed-rate loop helpers.
 *
 * All times come from CLOCK_MONOTONIC, which never jumps when the wall clock
 * is changed (e.g. by NTP on the board).
 *
 * Fixed-rate loop:
 *     periodic_timer_t timer;
 *     periodic_timer_init(&timer, 100);      // 100 Hz
 *     while (running) {
 *         do_work();
 *         periodic_timer_wait(&timer);       // sleeps until the next 10 ms tick
 *     }
 */
#ifndef COMMON_TIME_UTIL_H
#define COMMON_TIME_UTIL_H

#include <stdbool.h>
#include <stdint.h>

#define NS_PER_MS 1000000ULL
#define NS_PER_SEC 1000000000ULL

/* Nanoseconds since an arbitrary fixed point (boot). Only differences are meaningful. */
uint64_t time_now_ns(void);

/* Same clock in milliseconds. */
uint64_t time_now_ms(void);

/* Sleep for at least ms milliseconds. */
void time_sleep_ms(uint32_t ms);

typedef struct {
    uint64_t period_ns;
    uint64_t next_ns; /* absolute time of the next tick */
} periodic_timer_t;

/* Start a timer that ticks rate_hz times per second, starting now. */
void periodic_timer_init(periodic_timer_t *timer, uint32_t rate_hz);

/*
 * Sleep until the next tick. Sleeping to an absolute time means the loop rate
 * doesn't drift with how long the work took.
 * Returns true if the deadline was already missed (the loop body took longer
 * than one period); the timer then re-syncs to now instead of trying to catch up.
 */
bool periodic_timer_wait(periodic_timer_t *timer);

#endif /* COMMON_TIME_UTIL_H */

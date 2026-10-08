/*
 * encoder.h - quadrature wheel encoders read through the Linux GPIO character
 * device (/dev/gpiochipN, GPIO v2 API, no extra libraries).
 *
 * A background thread waits for edge events on both A and B lines of each
 * wheel and decodes them (x4: every edge of A and B counts), so direction is
 * always known. Counts are read lock-free from the balance loop.
 *
 * At full speed one wheel produces ~7000 edges/s; the kernel queues events
 * with timestamps and they're read in batches, so a userspace thread keeps up.
 * If it ever doesn't (missed counts), the AM67A's eQEP hardware counters are
 * the upgrade path.
 */
#ifndef BALANCE_HW_ENCODER_H
#define BALANCE_HW_ENCODER_H

#include <stdint.h>

typedef struct {
    const char *chip_path; /* e.g. "/dev/gpiochip0" */
    unsigned line_a;
    unsigned line_b;
} encoder_pins_t;

/* Request the lines and start the decoding thread. Returns 0 on success, -1 on failure. */
int encoders_open(const encoder_pins_t *left, const encoder_pins_t *right);

/* Raw cumulative counts (no direction sign applied). */
void encoders_read(int32_t *left, int32_t *right);

/* Total count errors (both lines changed at once = an edge was missed). */
uint32_t encoders_errors(void);

void encoders_close(void);

#endif /* BALANCE_HW_ENCODER_H */

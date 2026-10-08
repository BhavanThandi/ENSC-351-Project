/*
 * pwm.h - one PWM output through Linux sysfs (/sys/class/pwm/pwmchipN/pwmM).
 *
 * The header pins must already be muxed to PWM by a device-tree overlay.
 * Needs root (or a udev rule) to write to sysfs.
 */
#ifndef BALANCE_HW_PWM_H
#define BALANCE_HW_PWM_H

#include <stdint.h>

typedef struct {
    int duty_fd;        /* kept open: written every control tick */
    uint32_t period_ns;
    int chip, channel;
} pwm_t;

/* Export the channel, set the frequency, duty 0, enable. Returns 0 on success, -1 on failure. */
int pwm_open(pwm_t *pwm, int chip, int channel, uint32_t freq_hz);

/* Duty as a fraction 0..1 of the period. */
int pwm_set_duty(pwm_t *pwm, float fraction);

/* High time in nanoseconds (for servos). */
int pwm_set_pulse_ns(pwm_t *pwm, uint32_t high_ns);

/* Duty 0, disable, close. */
void pwm_close(pwm_t *pwm);

#endif /* BALANCE_HW_PWM_H */

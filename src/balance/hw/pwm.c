#include "balance/hw/pwm.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "common/time_util.h"

#define PWM_ROOT "/sys/class/pwm"

static int write_file(const char *path, const char *value)
{
    int fd = open(path, O_WRONLY);
    if (fd < 0) {
        return -1;
    }
    ssize_t len = (ssize_t)strlen(value);
    int ok = write(fd, value, (size_t)len) == len;
    close(fd);
    return ok ? 0 : -1;
}

static int write_attr(const pwm_t *pwm, const char *attr, uint32_t value)
{
    char path[128], text[16];
    snprintf(path, sizeof(path), PWM_ROOT "/pwmchip%d/pwm%d/%s", pwm->chip, pwm->channel, attr);
    snprintf(text, sizeof(text), "%u", (unsigned)value);
    return write_file(path, text);
}

int pwm_open(pwm_t *pwm, int chip, int channel, uint32_t freq_hz)
{
    pwm->chip = chip;
    pwm->channel = channel;
    pwm->duty_fd = -1;
    pwm->period_ns = 1000000000u / freq_hz;

    char path[128], text[16];
    snprintf(path, sizeof(path), PWM_ROOT "/pwmchip%d/pwm%d/period", chip, channel);
    if (access(path, F_OK) != 0) {
        /* not exported yet */
        char export_path[64];
        snprintf(export_path, sizeof(export_path), PWM_ROOT "/pwmchip%d/export", chip);
        snprintf(text, sizeof(text), "%d", channel);
        if (write_file(export_path, text) != 0) {
            fprintf(stderr, "[pwm] can't export pwmchip%d/pwm%d: %s\n", chip, channel, strerror(errno));
            return -1;
        }
        /* the sysfs files appear (and get permissions) a moment later */
        for (int i = 0; i < 50 && access(path, W_OK) != 0; i++) {
            time_sleep_ms(10);
        }
    }

    /* duty must be <= period at all times, so zero the duty before changing the period */
    write_attr(pwm, "duty_cycle", 0);
    if (write_attr(pwm, "period", pwm->period_ns) != 0 || write_attr(pwm, "duty_cycle", 0) != 0 ||
        write_attr(pwm, "enable", 1) != 0) {
        fprintf(stderr, "[pwm] can't configure pwmchip%d/pwm%d: %s\n", chip, channel, strerror(errno));
        return -1;
    }

    snprintf(path, sizeof(path), PWM_ROOT "/pwmchip%d/pwm%d/duty_cycle", chip, channel);
    pwm->duty_fd = open(path, O_WRONLY);
    if (pwm->duty_fd < 0) {
        fprintf(stderr, "[pwm] can't open %s: %s\n", path, strerror(errno));
        return -1;
    }
    return 0;
}

int pwm_set_pulse_ns(pwm_t *pwm, uint32_t high_ns)
{
    if (pwm->duty_fd < 0) {
        return -1;
    }
    if (high_ns > pwm->period_ns) {
        high_ns = pwm->period_ns;
    }
    char text[16];
    int len = snprintf(text, sizeof(text), "%u", (unsigned)high_ns);
    return pwrite(pwm->duty_fd, text, (size_t)len, 0) == len ? 0 : -1;
}

int pwm_set_duty(pwm_t *pwm, float fraction)
{
    if (fraction < 0.0f) {
        fraction = 0.0f;
    } else if (fraction > 1.0f) {
        fraction = 1.0f;
    }
    return pwm_set_pulse_ns(pwm, (uint32_t)(fraction * (float)pwm->period_ns));
}

void pwm_close(pwm_t *pwm)
{
    if (pwm->duty_fd >= 0) {
        pwm_set_pulse_ns(pwm, 0);
        close(pwm->duty_fd);
        pwm->duty_fd = -1;
        write_attr(pwm, "enable", 0);
    }
}
